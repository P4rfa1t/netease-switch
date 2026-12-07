#include "bg_queue.hpp"
#include "mp3_verify.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <dirent.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <windows.h>
#endif

namespace ntv::bg {
namespace {

char asciiLower(char ch) {
    return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch + ('a' - 'A')) : ch;
}

bool isMp3(std::string_view name) {
    return name.size() > 4 && name[name.size() - 4] == '.' &&
           asciiLower(name[name.size() - 3]) == 'm' &&
           asciiLower(name[name.size() - 2]) == 'p' && name.back() == '3';
}

bool isRegularFile(const char* path) {
    struct stat entry{};
#ifdef __SWITCH__
    return stat(path, &entry) == 0 && S_ISREG(entry.st_mode);
#elif defined(_WIN32)
    const DWORD attributes = GetFileAttributesA(path);
    return attributes != INVALID_FILE_ATTRIBUTES &&
           !(attributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_REPARSE_POINT)) &&
           stat(path, &entry) == 0 && S_ISREG(entry.st_mode);
#else
    return lstat(path, &entry) == 0 && S_ISREG(entry.st_mode);
#endif
}

bool makePath(const char* directory, const char* filename, char (&out)[kPathCapacity]) {
    const int length = std::snprintf(out, sizeof(out), "%s/%s", directory, filename);
    return length > 0 && static_cast<std::size_t>(length) < sizeof(out);
}

bool verifyHandoffMp3(const char* path) {
    if (!isRegularFile(path)) return false;
    auto* stream = std::fopen(path, "rb");
    if (!stream) return false;
    // Read enough for the MP3 frame probe without loading a song or its ID3 artwork.
    std::array<unsigned char, 8192> buffer;
    auto size = std::fread(buffer.data(), 1, buffer.size(), stream);
    bool valid = !std::ferror(stream) && isVerifiedMp3(buffer.data(), size);
    if (!valid && size == buffer.size() && std::memcmp(buffer.data(), "ID3", 3) == 0 &&
        buffer[3] >= 2 && buffer[3] <= 4 && buffer[4] != 0xFF && !(buffer[5] & (0xFFu >> buffer[3]))) {
        long tag_size = 0;
        for (unsigned i = 6; i < 10; ++i) {
            if (buffer[i] & 0x80) { tag_size = -1; break; }
            tag_size = (tag_size << 7) | buffer[i];
        }
        if (tag_size >= 0 && std::fseek(stream, 10 + tag_size, SEEK_SET) == 0) {
            bool footer_ok = true;
            if (buffer[3] == 4 && (buffer[5] & 0x10)) {
                unsigned char footer[10];
                footer_ok = std::fread(footer, 1, sizeof(footer), stream) == sizeof(footer) &&
                    std::memcmp(footer, "3DI", 3) == 0 && std::memcmp(footer + 3, buffer.data() + 3, 7) == 0;
            }
            if (footer_ok) {
                size = std::fread(buffer.data(), 1, buffer.size(), stream);
                valid = !std::ferror(stream) && isVerifiedMp3(buffer.data(), size);
            }
        }
    }
    return std::fclose(stream) == 0 && valid;
}

uint32_t nextRandom(uint32_t& state) {
    if (state == 0) state = 0x6D2B79F5;
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

} // namespace

BgQueue::ScanResult BgQueue::scan(const char* directory, const std::atomic<bool>* cancelled) {
    count_ = 0;
    handoff_ = false;
    source_playlist_id_ = 0;
    DIR* dir = opendir(directory);
    if (!dir) return errno == ENOENT ? ScanResult::Missing : ScanResult::ReadError;

    ScanResult rc = ScanResult::Ok;
    while (count_ < kMaxTracks) {
        if (cancelled && cancelled->load(std::memory_order_relaxed)) {
            rc = ScanResult::Cancelled;
            break;
        }
        errno = 0;
        const dirent* entry = readdir(dir);
        if (!entry) {
            if (errno) rc = ScanResult::ReadError;
            break;
        }
        const std::string_view name(entry->d_name);
        char full_path[kPathCapacity];
        if (!isMp3(name) || name.front() == '.' || name.size() >= kFilenameCapacity ||
            !makePath(directory, entry->d_name, full_path) || !isRegularFile(full_path)) continue;

        auto& track = entries_[count_++];
        track = {};
        std::memcpy(track.filename, entry->d_name, name.size() + 1);
    }
    if (closedir(dir) != 0 && rc == ScanResult::Ok) rc = ScanResult::ReadError;
    if (rc != ScanResult::Ok) count_ = 0;
    std::sort(entries_.begin(), entries_.begin() + count_, [](const Entry& a, const Entry& b) {
        return std::strcmp(a.filename, b.filename) < 0;
    });
    return rc;
}

bool BgQueue::info(uint32_t index, uint32_t revision, BgTrackInfo& out) const {
    if (index >= count_) return false;
    out = {};
    out.index = index;
    out.queue_revision = revision;
    const auto& entry = entries_[index];
    std::string_view stem(entry.filename);
    if (stem.size() > 4) stem.remove_suffix(4);
    if (entry.online_only && !entry.title[0]) {
        copyUtf8(out.title, std::to_string(entry.song_id));
    } else {
        copyUtf8(out.title, entry.title[0] ? std::string_view(entry.title) : stem);
    }
    copyUtf8(out.artist, entry.artist);
    return true;
}

BgQueue::ScanResult BgQueue::loadHandoff(const char* directory, const char* manifest_path, HandoffHeader& out_header,
                                         const std::atomic<bool>* cancelled) {
    count_ = 0;
    handoff_ = false;
    source_playlist_id_ = 0;
    uint32_t elapsed_ms = 0;
    uint32_t nearest_after = kNoTrack;
    uint32_t nearest_before = kNoTrack;
    const auto stopped = [&] { return cancelled && cancelled->load(std::memory_order_relaxed); };
    HandoffHeader manifest{};
    const auto read_entry = [&](const HandoffHeader& header, uint32_t index, const HandoffEntry& entry) {
        if (stopped()) return false;
        char path[kPathCapacity];
        const bool local = entry.flags == LocalMp3 && makePath(directory, entry.filename, path) && verifyHandoffMp3(path);
        if (!local && !entry.song_id) return true;
        const uint32_t current = count_++;
        auto& track = entries_[current];
        track = {};
        if (local) std::memcpy(track.filename, entry.filename, sizeof(entry.filename));
        std::memcpy(track.title, entry.title, sizeof(entry.title));
        std::memcpy(track.artist, entry.artist, sizeof(entry.artist));
        track.song_id = entry.song_id;
        track.online_only = !local;
        track.duration_ms = entry.duration_ms;
        if (index >= header.selected_index) {
            if (nearest_after == kNoTrack) nearest_after = current;
        } else {
            nearest_before = current;
        }
        if (index == header.selected_index) elapsed_ms = header.elapsed_ms;
        return true;
    };
    if (!readHandoffManifest(manifest_path, manifest, read_entry) || stopped()) {
        count_ = 0;
        return stopped() ? ScanResult::Cancelled : ScanResult::ReadError;
    }
    if (!count_) return ScanResult::Missing;
    manifest.count = count_;
    manifest.selected_index = nearest_after != kNoTrack ? nearest_after : nearest_before;
    manifest.elapsed_ms = elapsed_ms;
    out_header = manifest;
    handoff_ = true;
    source_playlist_id_ = manifest.source_playlist_id;
    return ScanResult::Ok;
}

void BgQueue::pruneOrphanHandoffFiles(const char* directory) const {
    if (!handoff_) return;
    DIR* dir = opendir(directory);
    if (!dir) return;
    while (const auto* entry = readdir(dir)) {
        const std::string_view name(entry->d_name);
        const bool partial = name.size() > 5 && name.substr(name.size() - 5) == ".part";
        if (!partial && !isMp3(name)) continue;
        const auto end = entries_.begin() + count_;
        if (std::find_if(entries_.begin(), end, [&](const Entry& track) {
            // FAT filenames are case insensitive.
            const std::string_view active(track.filename);
            return active.size() == name.size() && std::equal(active.begin(), active.end(), name.begin(),
                [](char a, char b) { return asciiLower(a) == asciiLower(b); });
        }) != end) continue;
        char path[kPathCapacity];
        if (makePath(directory, entry->d_name, path) && isRegularFile(path)) std::remove(path);
    }
    closedir(dir);
}

bool BgQueue::path(uint32_t index, char (&out)[kPathCapacity]) const {
    return path(index, handoff_ ? kHandoffDirectory : kMusicDirectory, out);
}

bool BgQueue::path(uint32_t index, const char* directory, char (&out)[kPathCapacity]) const {
    return index < count_ && !entries_[index].online_only && makePath(directory, entries_[index].filename, out);
}

void BgQueue::appendOnlineTrack(const HeartbeatTrack& candidate) {
    auto& track = entries_[count_++];
    track = {};
    track.song_id = candidate.song_id;
    track.duration_ms = candidate.duration_ms;
    track.online_only = true;
    copyUtf8(track.title, candidate.title);
    copyUtf8(track.artist, candidate.artist);
}

uint32_t BgQueue::appendOnlineTracks(const std::vector<HeartbeatTrack>& tracks) {
    const auto previous = count_;
    for (const auto& candidate : tracks) {
        if (count_ == kMaxTracks) break;
        if (!candidate.song_id || std::any_of(entries_.begin(), entries_.begin() + count_, [&](const auto& track) {
            return track.song_id == candidate.song_id;
        })) continue;
        appendOnlineTrack(candidate);
    }
    return count_ - previous;
}

uint32_t BgQueue::appendHeartbeatTracks(const std::vector<HeartbeatTrack>& tracks, uint32_t& current_index,
                                         std::array<bool, kMaxTracks>& bad_tracks) {
    if (current_index >= count_) return 0;
    std::array<const HeartbeatTrack*, kMaxTracks> unique{};
    const auto end = entries_.begin() + count_;
    const auto available = kMaxTracks - count_ + current_index;
    std::size_t count = 0;
    for (const auto& candidate : tracks) {
        if (count == available) break;
        if (!candidate.song_id || std::any_of(entries_.begin(), end, [&](const auto& track) {
            return track.song_id == candidate.song_id;
        }) || std::any_of(unique.begin(), unique.begin() + count, [&](const auto* track) {
            return track->song_id == candidate.song_id;
        })) continue;
        unique[count++] = &candidate;
    }
    const auto free_slots = kMaxTracks - count_;
    if (count > free_slots) {
        const auto dropped = static_cast<uint32_t>(count - free_slots);
        std::move(entries_.begin() + dropped, end, entries_.begin());
        std::move(bad_tracks.begin() + dropped, bad_tracks.begin() + count_, bad_tracks.begin());
        count_ -= dropped;
        current_index -= dropped;
        std::fill(bad_tracks.begin() + count_, bad_tracks.end(), false);
    }
    for (std::size_t i = 0; i < count; ++i) {
        const auto& candidate = *unique[i];
        bad_tracks[count_] = false;
        appendOnlineTrack(candidate);
    }
    return static_cast<uint32_t>(count);
}

uint32_t BgQueue::advance(uint32_t index, PlayMode mode, Advance reason, uint32_t& rng,
                          const std::array<bool, kMaxTracks>* skipped) const {
    if (count_ == 0) return kNoTrack;
    if (index >= count_) index = reason == Advance::Previous ? 0 : count_ - 1;
    const auto allowed = [skipped](uint32_t i) { return !skipped || !(*skipped)[i]; };

    if (reason == Advance::EndOfTrack && mode == PlayMode::RepeatOne && allowed(index)) return index;
    if (mode == PlayMode::Shuffle) {
        uint32_t selected = kNoTrack;
        uint32_t seen = 0;
        for (uint32_t i = 0; i < count_; ++i) {
            if (i != index && allowed(i) && nextRandom(rng) % ++seen == 0) selected = i;
        }
        return selected != kNoTrack || !allowed(index) ? selected : index;
    }

    if (mode == PlayMode::Heartbeat && handoff_ && reason != Advance::Previous) {
        for (uint32_t next = index + 1; next < count_; ++next) {
            if (allowed(next)) return next;
        }
        return kNoTrack;
    }
    const uint32_t step = reason == Advance::Previous ? count_ - 1 : 1;
    for (uint32_t i = 0; i < count_; ++i) {
        index = (index + step) % count_;
        if (allowed(index)) return index;
    }
    return kNoTrack;
}

} // namespace ntv::bg
