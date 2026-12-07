#include "audio_cache.hpp"
#include "atomic_file.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <dirent.h>
#include <memory>
#include <string_view>
#include <sys/stat.h>
#include <utime.h>
#ifdef _WIN32
#include <direct.h>
#endif

namespace ntv {
namespace {

constexpr size_t io_chunk_size = 256 * 1024;

struct DirCloser {
    void operator()(DIR *dir) const noexcept { ::closedir(dir); }
};

struct FileCloser {
    void operator()(FILE *file) const noexcept { std::fclose(file); }
};

uint64_t songFileId(std::string_view name, std::string_view suffix) {
    if (name.size() <= suffix.size() || name.substr(name.size() - suffix.size()) != suffix)
        return 0;
    const auto stem = name.substr(0, name.size() - suffix.size());
    uint64_t id = 0;
    const auto result = std::from_chars(stem.data(), stem.data() + stem.size(), id);
    return result.ec == std::errc{} && result.ptr == stem.data() + stem.size() ? id : 0;
}

uint64_t fileSize(const std::string &path) {
    struct stat info{};
    return stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode) && info.st_size > 0
        ? static_cast<uint64_t>(info.st_size) : 0;
}

void touch(const std::string &path, unsigned char last) {
    if (utime(path.c_str(), nullptr) == 0) return;
    // libnx filesystems may expose modification times without supporting utime.
    if (auto *file = fopen(path.c_str(), "r+b")) {
        if (fseek(file, -1, SEEK_END) == 0) fputc(last, file);
        fclose(file);
    }
}

} // namespace

AudioCache::AudioCache(std::string directory, uint64_t maximum_bytes, size_t maximum_songs)
    : directory_(std::move(directory)), maximum_bytes_(maximum_bytes), maximum_songs_(maximum_songs) {}

std::string AudioCache::path(uint64_t id) const {
    return directory_ + "/" + std::to_string(id) + ".bin";
}

std::vector<AudioCache::Entry> AudioCache::scan(bool clean_artifacts, bool recover_backups) const {
    std::vector<Entry> entries;
    std::unique_ptr<DIR, DirCloser> dir(opendir(directory_.c_str()));
    if (!dir) return entries;
    while (const auto *item = readdir(dir.get())) {
        const std::string_view name(item->d_name);
        const auto id = songFileId(name, ".bin");
        const bool partial = songFileId(name, ".bin.part") != 0;
        const bool backup = songFileId(name, ".bin.prev") != 0;
        if (!id && !partial && !backup) continue;
        auto file = directory_ + "/" + item->d_name;
        struct stat info{};
        if (stat(file.c_str(), &info) != 0 || !S_ISREG(info.st_mode)) continue;
        if (backup) {
            if (clean_artifacts) {
                const auto primary = file.substr(0, file.size() - 5);
                if (!recover_backups || fileSize(primary) >= minimum_bytes) ::remove(file.c_str());
                else ntv::file::recoverPrevious(primary, file);
            }
        } else if (partial || info.st_size < static_cast<decltype(info.st_size)>(minimum_bytes)) {
            if (clean_artifacts) ::remove(file.c_str());
        } else {
            entries.push_back({id, std::move(file), static_cast<uint64_t>(info.st_size), info.st_mtime});
        }
    }
    return entries;
}

void AudioCache::setStats(Stats state) {
    std::lock_guard<std::mutex> lock(stats_mutex_);
    stats_ = state;
}

AudioCache::Stats AudioCache::stats() const {
    std::lock_guard<std::mutex> lock(stats_mutex_);
    return stats_;
}

std::vector<AudioCache::CachedSong> AudioCache::listEntries() const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto entries = scan(false);
    const auto lastUsed = [&](uint64_t id) {
        const auto found = last_use_.find(id);
        return found == last_use_.end() ? uint64_t{0} : found->second;
    };
    std::sort(entries.begin(), entries.end(), [&](const Entry &a, const Entry &b) {
        const auto first = lastUsed(a.id);
        const auto second = lastUsed(b.id);
        if (first != second) return first > second;
        if (a.mtime != b.mtime) return a.mtime > b.mtime;
        return a.id < b.id;
    });
    std::vector<CachedSong> result;
    result.reserve(entries.size());
    for (const auto &entry : entries) result.push_back({entry.id, entry.bytes});
    return result;
}

void AudioCache::prune(const std::string &newest) {
    auto entries = scan(false);
    Stats state{entries.size(), 0};
    for (const auto &entry : entries) state.bytes += entry.bytes;
    if (state.bytes > maximum_bytes_ || state.songs > maximum_songs_) {
        std::sort(entries.begin(), entries.end(), [&](const Entry &a, const Entry &b) {
            if (a.path == newest || b.path == newest) return b.path == newest && a.path != newest;
            if (a.mtime == b.mtime) return a.path < b.path;
            return a.mtime < b.mtime;
        });
        for (const auto &entry : entries) {
            if (state.bytes <= maximum_bytes_ && state.songs <= maximum_songs_) break;
            if (::remove(entry.path.c_str()) == 0) {
                --state.songs;
                state.bytes -= entry.bytes;
                last_use_.erase(entry.id);
            }
        }
    }
    setStats(state);
}

void AudioCache::init() {
    std::lock_guard<std::mutex> lock(mutex_);
#ifdef _WIN32
    _mkdir(directory_.c_str());
#else
    mkdir(directory_.c_str(), 0777);
#endif
    scan(true, true);
    prune();
}

bool AudioCache::contains(uint64_t id) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto size = id ? fileSize(path(id)) : 0;
    return size >= minimum_bytes && size <= maximum_bytes_;
}

bool AudioCache::read(uint64_t id, std::vector<unsigned char> &out, const std::atomic<bool> &cancel) {
    std::lock_guard<std::mutex> lock(mutex_);
    out.clear();
    if (!id || cancel) return false;
    const auto name = path(id);
    const auto bytes = fileSize(name);
    if (bytes < minimum_bytes || bytes > maximum_bytes_ || bytes > out.max_size()) return false;
    std::unique_ptr<FILE, FileCloser> file(fopen(name.c_str(), "rb"));
    if (!file) return false;
    out.resize(static_cast<size_t>(bytes));
    for (size_t offset = 0; offset < out.size();) {
        const size_t wanted = std::min(io_chunk_size, out.size() - offset);
        if (cancel || fread(out.data() + offset, 1, wanted, file.get()) != wanted) {
            out.clear();
            return false;
        }
        offset += wanted;
    }
    file.reset();
    touch(name, out.back());
    last_use_[id] = ++use_sequence_;
    return true;
}

bool AudioCache::commit(uint64_t id, const std::vector<unsigned char> &data, uint64_t generation,
                        const std::atomic<bool> &cancel, bool overwrite) {
    if (!id || data.size() < minimum_bytes || data.size() > maximum_bytes_ || !maximum_songs_) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    if (cancel || generation != generation_) return false;
    const auto name = path(id);
    if (!overwrite && fileSize(name) >= minimum_bytes) return true;
    const auto part = name + ".part";
    auto *file = fopen(part.c_str(), "wb");
    if (!file) return false;
    size_t offset = 0;
    while (!cancel && offset < data.size()) {
        const size_t count = std::min(io_chunk_size, data.size() - offset);
        if (fwrite(data.data() + offset, 1, count, file) != count) break;
        offset += count;
    }
    const bool closed = fclose(file) == 0;
    if (!closed || cancel || generation != generation_ || offset != data.size() ||
        !ntv::file::replaceWithBackup(part, name)) {
        ::remove(part.c_str());
        return false;
    }
    last_use_[id] = ++use_sequence_;
    prune(name);
    return true;
}

void AudioCache::remove(uint64_t id, uint64_t generation) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!id || generation != generation_) return;
    const auto name = path(id);
    ::remove(name.c_str());
    ::remove((name + ".prev").c_str());
    if (!fileSize(name)) last_use_.erase(id);
    prune();
}

bool AudioCache::eraseEntry(uint64_t id) {
    if (!id) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    ++generation_;
    const auto name = path(id);
    const auto backup = name + ".prev";
    if (fileSize(backup) && ::remove(backup.c_str()) != 0) return false;
    const bool removed = !fileSize(name) || ::remove(name.c_str()) == 0;
    if (removed) last_use_.erase(id);
    prune();
    return removed;
}

AudioCache::Stats AudioCache::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    ++generation_;
    // A download that recorded the previous generation cannot repopulate the directory.
    scan(true);
    Stats removed;
    for (const auto &entry : scan(false)) {
        if (::remove(entry.path.c_str()) == 0) {
            ++removed.songs;
            removed.bytes += entry.bytes;
            last_use_.erase(entry.id);
        }
    }
    prune();
    return removed;
}

} // namespace ntv
