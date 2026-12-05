#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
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

    explicit AudioCache(std::string directory, uint64_t maximum_bytes = 512ull * 1024 * 1024,
                        size_t maximum_songs = 400);
    void init();
    bool contains(uint64_t id);
    bool read(uint64_t id, std::vector<unsigned char> &out, const std::atomic<bool> &cancel);
    bool commit(uint64_t id, const std::vector<unsigned char> &data, uint64_t generation,
                const std::atomic<bool> &cancel);
    Stats clear();
    Stats stats() const;
    uint64_t generation() const { return generation_.load(); }

private:
    struct Entry {
        std::string path;
        uint64_t bytes;
        int64_t mtime;
    };
    std::string path(uint64_t id) const;
    std::vector<Entry> scan(bool startup) const;
    void prune(const std::string &newest = {});
    void setStats(Stats state);

    const std::string directory_;
    const uint64_t maximum_bytes_;
    const size_t maximum_songs_;
    std::atomic<uint64_t> generation_{0};
    std::mutex mutex_;
    mutable std::mutex stats_mutex_;
    Stats stats_;
};

} // namespace ntv
