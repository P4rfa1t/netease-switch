#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <string>
#include <vector>

namespace ntv {

class AudioCache {
public:
    static constexpr size_t minimum_bytes = 16 * 1024;
    struct Stats {
        size_t songs = 0;
        uint64_t bytes = 0;
    };

    struct CachedSong {
        uint64_t id;
        uint64_t bytes;
    };

    explicit AudioCache(std::string directory, uint64_t maximum_bytes = 512ull * 1024 * 1024,
                        size_t maximum_songs = 400);
    void init();
    bool contains(uint64_t id);
    bool read(uint64_t id, std::vector<unsigned char> &out, const std::atomic<bool> &cancel);
    bool commit(uint64_t id, const std::vector<unsigned char> &data, uint64_t generation,
                const std::atomic<bool> &cancel, bool overwrite = false);
    void remove(uint64_t id, uint64_t generation);
    bool eraseEntry(uint64_t id);
    Stats clear();
    Stats stats() const;
    std::vector<CachedSong> listEntries() const;
    uint64_t generation() const { return generation_.load(); }

private:
    struct Entry {
        uint64_t id;
        std::string path;
        uint64_t bytes;
        int64_t mtime;
    };
    std::string path(uint64_t id) const;
    std::vector<Entry> scan(bool clean_artifacts, bool recover_backups = false) const;
    void prune(const std::string &newest = {});
    void setStats(Stats state);

    const std::string directory_;
    const uint64_t maximum_bytes_;
    const size_t maximum_songs_;
    std::atomic<uint64_t> generation_{0};
    mutable std::mutex mutex_;
    std::unordered_map<uint64_t, uint64_t> last_use_;
    uint64_t use_sequence_ = 0;
    mutable std::mutex stats_mutex_;
    Stats stats_;
};

} // namespace ntv
