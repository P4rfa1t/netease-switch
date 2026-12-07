#pragma once

#include "handoff_format.hpp"
#include "json_lite.hpp"

#include <array>
#include <atomic>

namespace ntv::bg {

// FS_MAX_PATH is 0x301, including the terminator.
inline constexpr std::size_t kPathCapacity = 0x301;
inline constexpr std::size_t kFilenameCapacity = 256;

class BgQueue {
public:
    enum class ScanResult { Ok, Missing, ReadError, Cancelled };
    enum class Advance { Previous, Next, EndOfTrack, BadTrack };

    ScanResult scan(const char* directory, const std::atomic<bool>* cancelled = nullptr);
    ScanResult loadHandoff(const char* directory, const char* manifest_path, HandoffHeader& out_header,
                           const std::atomic<bool>* cancelled = nullptr);
    // Caller has released the old track and holds the handoff publication lock.
    void pruneOrphanHandoffFiles(const char* directory) const;
    uint32_t size() const { return count_; }
    uint32_t duration(uint32_t index) const { return index < count_ ? entries_[index].duration_ms : 0; }
    uint64_t songId(uint32_t index) const { return index < count_ ? entries_[index].song_id : 0; }
    uint64_t sourcePlaylistId() const { return source_playlist_id_; }
    bool online(uint32_t index) const { return index < count_ && entries_[index].online_only; }
    uint32_t appendOnlineTracks(const std::vector<HeartbeatTrack>& tracks);
    uint32_t appendHeartbeatTracks(const std::vector<HeartbeatTrack>& tracks, uint32_t& current_index,
                                   std::array<bool, kMaxTracks>& bad_tracks);
    bool info(uint32_t index, uint32_t revision, BgTrackInfo& out) const;
    bool path(uint32_t index, char (&out)[kPathCapacity]) const;
    bool path(uint32_t index, const char* directory, char (&out)[kPathCapacity]) const;
    uint32_t advance(uint32_t index, PlayMode mode, Advance reason, uint32_t& rng,
                     const std::array<bool, kMaxTracks>* skipped = nullptr) const;

private:
    struct Entry {
        char filename[kFilenameCapacity];
        char title[128];
        char artist[80];
        uint64_t song_id;
        uint32_t duration_ms;
        bool online_only;
    };
    static_assert(sizeof(Entry) == 480);
    void appendOnlineTrack(const HeartbeatTrack& candidate);
    std::array<Entry, kMaxTracks> entries_;
    uint32_t count_;
    bool handoff_;
    uint64_t source_playlist_id_;
};

} // namespace ntv::bg
