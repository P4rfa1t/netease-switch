#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ntv {

class AudioCache;
struct Song;

struct BackgroundHandoffResult {
    std::size_t exported_local = 0;
    std::size_t exported_online = 0;
    bool service_notified = false;
    bool ca_ready = false;
    std::string error;
};

bool syncBackgroundCaCert();
void notifyBackgroundSessionDirty();

BackgroundHandoffResult exportQueueToBackground(AudioCache& cache, const std::vector<Song>& queue,
    int playing_index, int elapsed_ms, int play_mode, int volume_pct, uint64_t source_playlist_id,
    const std::atomic<bool>& cancel);

} // namespace ntv
