#include "audio_cache.hpp"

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

bool songFile(std::string_view name, std::string_view suffix) {
    if (name.size() <= suffix.size() || name.substr(name.size() - suffix.size()) != suffix)
        return false;
    const auto stem = name.substr(0, name.size() - suffix.size());
    uint64_t id = 0;
    const auto result = std::from_chars(stem.data(), stem.data() + stem.size(), id);
    return result.ec == std::errc{} && result.ptr == stem.data() + stem.size() && id > 0;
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

std::vector<AudioCache::Entry> AudioCache::scan(bool startup) const {
    std::vector<Entry> entries;
    std::unique_ptr<DIR, decltype(&closedir)> dir(opendir(directory_.c_str()), closedir);
    if (!dir) return entries;
    while (const auto *item = readdir(dir.get())) {
        const std::string_view name(item->d_name);
        const bool partial = songFile(name, ".bin.part");
        if (!partial && !songFile(name, ".bin")) continue;
        auto file = directory_ + "/" + item->d_name;
        struct stat info{};
        if (stat(file.c_str(), &info) != 0 || !S_ISREG(info.st_mode)) continue;
        if (partial || info.st_size < static_cast<decltype(info.st_size)>(minimum_bytes)) {
            if (startup) ::remove(file.c_str());
        } else {
            entries.push_back({std::move(file), static_cast<uint64_t>(info.st_size), info.st_mtime});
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
    scan(true);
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
    std::unique_ptr<FILE, decltype(&fclose)> file(fopen(name.c_str(), "rb"), fclose);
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
    return true;
}

bool AudioCache::commit(uint64_t id, const std::vector<unsigned char> &data, uint64_t generation,
                        const std::atomic<bool> &cancel) {
    if (!id || data.size() < minimum_bytes || data.size() > maximum_bytes_ || !maximum_songs_) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    if (cancel || generation != generation_) return false;
    const auto name = path(id);
    if (fileSize(name) >= minimum_bytes) return true;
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
    if (!closed || cancel || offset != data.size() || ::rename(part.c_str(), name.c_str()) != 0) {
        ::remove(part.c_str());
        return false;
    }
    prune(name);
    return true;
}

AudioCache::Stats AudioCache::clear() {
    ++generation_;
    std::lock_guard<std::mutex> lock(mutex_);
    // A download that recorded the previous generation cannot repopulate the directory.
    scan(true);
    Stats removed;
    for (const auto &entry : scan(false)) {
        if (::remove(entry.path.c_str()) == 0) {
            ++removed.songs;
            removed.bytes += entry.bytes;
        }
    }
    prune();
    return removed;
}

} // namespace ntv
