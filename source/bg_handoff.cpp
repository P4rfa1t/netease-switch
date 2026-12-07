#include "bg_handoff.hpp"

#include "ams_service.hpp"
#include "api.hpp"
#include "audio_cache.hpp"
#include "mp3_verify.hpp"

#include <array>
#include <memory>
#include <switch.h>
#include <sys/stat.h>

namespace ntv {
namespace {

bool directoryExists(const char* path) {
    struct stat info{};
    return mkdir(path, 0777) == 0 || (stat(path, &info) == 0 && S_ISDIR(info.st_mode));
}

bool copyMp3(const std::string& path, const std::vector<unsigned char>& bytes, const std::atomic<bool>& cancel) {
    const auto temporary = path + ".part";
    auto* file = std::fopen(temporary.c_str(), "wb");
    if (!file) return false;
    std::size_t offset = 0;
    while (offset < bytes.size() && !cancel) {
        const auto chunk = std::min<std::size_t>(256 * 1024, bytes.size() - offset);
        if (std::fwrite(bytes.data() + offset, 1, chunk, file) != chunk) break;
        offset += chunk;
    }
    const bool closed = std::fclose(file) == 0;
    if (closed && !cancel && offset == bytes.size() && std::rename(temporary.c_str(), path.c_str()) == 0) return true;
    std::remove(temporary.c_str());
    return false;
}

bool exportMp3(const Song& song, const std::vector<unsigned char>& bytes, const std::atomic<bool>& cancel,
               bg::HandoffEntry& entry) {
    const auto stem = std::to_string(song.id);
    std::string name = stem + ".mp3";
    std::string path = std::string(bg::kHandoffDirectory) + "/" + name;
    struct stat info{};
    if (stat(path.c_str(), &info) == 0) {
        if (!S_ISREG(info.st_mode)) return false;
        if (static_cast<uint64_t>(info.st_size) != bytes.size()) {
            // A previous queue may still have this song open. Publish changed sizes under a fresh basename.
            name = stem + "-" + std::to_string(bytes.size()) + ".mp3";
            path = std::string(bg::kHandoffDirectory) + "/" + name;
        }
    }
    if (stat(path.c_str(), &info) == 0) {
        if (!S_ISREG(info.st_mode) || static_cast<uint64_t>(info.st_size) != bytes.size()) return false;
    } else if (errno != ENOENT || !copyMp3(path, bytes, cancel)) {
        return false;
    }
    bg::copyUtf8(entry.filename, name);
    return true;
}

Result sendBackgroundCommand(bg::Command command, u32 value) {
    Service service{};
    Result rc = smGetService(&service, bg::kServiceName);
    if (R_SUCCEEDED(rc)) {
        const bg::Request request{bg::kProtocolVersion, value, 0};
        rc = serviceDispatchIn(&service, static_cast<u32>(command), request);
        svcCloseHandle(service.session);
    }
    return rc;
}

void notifyBackground(BackgroundHandoffResult& outcome, const std::atomic<bool>& cancel) {
    if (cancel || R_FAILED(smInitialize())) return;
    // Busy covers first-load and concurrent overlay requests. Recheck presence before retrying.
    for (unsigned attempt = 0; attempt < 20 && !cancel; ++attempt) {
        const auto probe = bg::probeAtmosphereService(bg::kServiceName);
        if (R_FAILED(probe.rc)) {
            outcome.error = "交接包已保存，后台服务探测失败";
            break;
        }
        if (!probe.present) break;
        const auto rc = sendBackgroundCommand(bg::Command::ReloadHandoff, 1);
        if (R_SUCCEEDED(rc)) {
            outcome.service_notified = true;
            break;
        }
        if (rc != bg::result(bg::Error::Busy) || attempt == 19) {
            outcome.error = "交接包已保存，后台接收失败";
            break;
        }
        svcSleepThread(25'000'000);
    }
    smExit();
}

} // namespace

bool syncBackgroundCaCert() {
    constexpr auto source = "romfs:/cacert.pem";
    struct stat expected{};
    if (stat(source, &expected) != 0 || expected.st_size <= 0 || !directoryExists(bg::kBgDirectory)) return false;

    struct stat current{};
    if (stat(bg::kCaCertPath, &current) != 0 && errno == ENOENT) {
        // A previous replacement may have stopped after saving the old bundle.
        std::rename(bg::kCaCertPreviousPath, bg::kCaCertPath);
    }
    if (stat(bg::kCaCertPath, &current) == 0 && S_ISREG(current.st_mode) && current.st_size == expected.st_size) {
        return true;
    }

    const auto part = std::string(bg::kCaCertPath) + ".part";
    auto* input = std::fopen(source, "rb");
    if (!input) return false;
    auto* output = std::fopen(part.c_str(), "wb");
    if (!output) {
        std::fclose(input);
        return false;
    }
    std::array<unsigned char, 4096> buffer{};
    off_t written = 0;
    while (const auto count = std::fread(buffer.data(), 1, buffer.size(), input)) {
        if (std::fwrite(buffer.data(), 1, count, output) != count) break;
        written += count;
    }
    const bool complete = std::feof(input) && !std::ferror(input) && written == expected.st_size;
    std::fclose(input);
    const bool closed = std::fclose(output) == 0;
    if (complete && closed && bg::replaceFileRecoverable(part.c_str(), bg::kCaCertPath)) return true;
    std::remove(part.c_str());
    return false;
}

void notifyBackgroundSessionDirty() {
    if (R_FAILED(smInitialize())) return;
    const auto probe = bg::probeAtmosphereService(bg::kServiceName);
    if (R_SUCCEEDED(probe.rc) && probe.present) sendBackgroundCommand(bg::Command::SetSessionDirty, 0);
    smExit();
}

BackgroundHandoffResult exportQueueToBackground(AudioCache& cache, const std::vector<Song>& queue,
    int playing_index, int elapsed_ms, int play_mode, int volume_pct, uint64_t source_playlist_id,
    const std::atomic<bool>& cancel) {
    BackgroundHandoffResult outcome;
    if (queue.empty() || cancel) return outcome;
    outcome.ca_ready = syncBackgroundCaCert();
    if (cancel) return outcome;
    if (!directoryExists(bg::kBgDirectory) || !directoryExists(bg::kHandoffDirectory)) {
        outcome.error = "无法创建后台交接目录，请重试";
        return outcome;
    }
    std::unique_ptr<FILE, decltype(&std::fclose)> publication(nullptr, std::fclose);
    for (unsigned attempt = 0; attempt < 20 && !cancel && !publication; ++attempt) {
        publication.reset(std::fopen(bg::kHandoffLock, "ab"));
        if (!publication) svcSleepThread(25'000'000);
    }
    if (cancel) return outcome;
    if (!publication) {
        outcome.error = "无法打开后台交接目录，请重试";
        return outcome;
    }
    std::size_t start, count, selected;
    bg::handoffWindow(queue.size(), static_cast<std::size_t>(std::max(0, playing_index)), bg::kMaxTracks,
                      start, count, selected);
    bg::HandoffHeader header{bg::kHandoffMagic, bg::kHandoffVersion, 0, 0, 0,
        play_mode >= 0 && play_mode <= 3 ? static_cast<bg::PlayMode>(play_mode) : bg::PlayMode::Sequential,
        static_cast<uint32_t>(std::clamp(volume_pct, 0, 100)), 0, source_playlist_id};
    std::vector<unsigned char> bytes;
    std::vector<bg::HandoffEntry> entries;
    entries.reserve(count);
    std::size_t local_count = 0;
    bool found_selected = false;
    for (std::size_t i = 0; i < count && !cancel; ++i) {
        const auto& song = queue[start + i];
        const bool local = cache.read(song.id, bytes, cancel) && bg::isVerifiedMp3(bytes.data(), bytes.size());
        if (cancel) return outcome;
        if (!local && !song.id) continue;
        bg::HandoffEntry entry{};
        entry.song_id = song.id;
        entry.duration_ms = static_cast<uint32_t>(std::max(0, song.duration_ms));
        entry.flags = local ? bg::HandoffEntryFlag::LocalMp3 : bg::HandoffEntryFlag::OnlineOnly;
        bg::copyUtf8(entry.title, song.name);
        bg::copyUtf8(entry.artist, song.artist);
        if (local) {
            if (!exportMp3(song, bytes, cancel, entry)) {
                outcome.error = "写入后台 MP3 失败";
                return outcome;
            }
            ++local_count;
        }
        if (!found_selected) {
            header.selected_index = static_cast<uint32_t>(entries.size());
            found_selected = i >= selected;
            if (i == selected) header.elapsed_ms = static_cast<uint32_t>(std::max(0, elapsed_ms));
        }
        entries.push_back(entry);
    }
    if (entries.empty() || cancel) return outcome;
    header.count = static_cast<uint32_t>(entries.size());
    if (!bg::writeHandoffManifestAtomic(bg::kHandoffManifest, header, entries.data(), bg::replaceFileRecoverable)) {
        outcome.error = "写入后台交接队列失败";
        return outcome;
    }
    outcome.exported_local = local_count;
    outcome.exported_online = entries.size() - local_count;
    publication.reset();
    notifyBackground(outcome, cancel);
    return outcome;
}

} // namespace ntv
