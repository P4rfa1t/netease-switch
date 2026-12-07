#pragma once

#include <switch.h>

#include "bg_queue.hpp"
#include "bg_net.hpp"

namespace ntv::bg {

class BgPlayer {
public:
    Result start();
    void shutdown();
    void suspend(bool sleeping);
    BgStatus status();
    Result trackInfo(const Request& request, BgTrackInfo& out);
    Result control(Command command, const Request& request);

private:
    static void threadEntry(void* context);
    void run();
    static void networkEntry(void* context);
    void runNetwork();
    void cancelNetwork();
    void joinNetwork();
    bool startNetwork(uint64_t serial, bool media);
    bool shouldRefillHeartbeat(uint64_t serial) const; // Called with mutex_ held.
    void collectHeartbeat(uint64_t serial, std::array<bool, kMaxTracks>& bad_tracks);

    void resetTrack(uint32_t index, State state); // Called with mutex_ held.
    bool shouldPlay(uint64_t serial);
    void finishLoad(Result rc); // Called with mutex_ held.

    enum class QueueLoad { None, Startup, Local, Handoff, HandoffAndPlay };

    Thread thread_;
    Event wake_;
    Mutex mutex_;
    CondVar load_done_;
    CondVar audio_released_;
    Thread network_thread_;
    BgNet net_;
    MediaRing media_ring_;
    std::atomic<bool> network_cancel_{false};
    std::atomic<bool> heartbeat_done_{false};
    Result heartbeat_result_ = 0;
    std::atomic<bool> media_done_{false};
    std::atomic<uint32_t> online_duration_{0};
    std::atomic<Result> media_result_{0};
    std::atomic<bool> media_retryable_{false};
    std::vector<uint64_t> exclude_ids_;
    std::vector<HeartbeatTrack> recommendations_;
    uint64_t network_song_ = 0;
    uint64_t heartbeat_seed_ = 0;
    uint64_t playlist_ = 0;
    uint64_t heartbeat_serial_ = UINT64_MAX;
    bool heartbeat_pending_ = false;
    bool network_started_ = false;
    bool network_quality_ = false;
    bool heartbeat_next_ = false;
    bool audio_releasing_ = false;
    Result load_result_;
    std::atomic<bool> closing_;
    std::array<BgQueue, 2> queues_;
    unsigned active_queue_;
    QueueLoad load_;
    uint64_t track_serial_;
    uint32_t pending_seek_ms_ = 0;
    uint64_t user_revision_;
    uint32_t rng_;
    BgStatus status_;
};

} // namespace ntv::bg
