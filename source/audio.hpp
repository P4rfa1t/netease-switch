#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include <switch.h>

#include "audio_cache.hpp"

namespace ntv {

class Player {
public:
    enum class State { Idle, Loading, Playing, Paused, Finished, Error };

    Player() = default;
    ~Player();

    Player(const Player &) = delete;
    Player &operator=(const Player &) = delete;

    bool init();
    void shutdown();

    void play(uint64_t id, const std::string &url, const std::string &title, const std::string &artist,
              double initial_position = 0.0, bool start_paused = false, bool prefer_cache = true,
              bool overwrite_cache = false);
    void setEffects(int eq, int reverb);
    AudioCache &cache() { return cache_; }
    void togglePause();
    void pause();
    void stop();
    void seek(double seconds);

    void adjustVolume(float delta);
    float volume() const { return volume_.load(); }
    bool cached() const { return cached_.load(); }

    State state() const { return state_.load(); }
    uint32_t meter() const { return meter_.load(std::memory_order_relaxed); }
    bool finished() const { return state_.load() == State::Finished; }
    double position() const;
    double playedSeconds() const;
    double duration() const;

    std::string title() const;
    std::string artist() const;
    std::string error() const;

private:
    void threadMain();
    void fail(const std::string &message);
    void clearAudioLevels();
    void audioCallback(uint8_t *stream, int len);
    static void sdlCallback(void *userdata, uint8_t *stream, int len);
    static void threadEntry(void *arg);

    size_t ringFree() const;
    void appendStereo(const int16_t *interleaved, size_t frames);

    Thread thread_{};
    bool thread_running_ = false;
    std::atomic<bool> stop_{false};

    mutable std::mutex mutex_;
    std::vector<int16_t> ring_;
    size_t read_pos_ = 0;
    size_t write_pos_ = 0;
    size_t count_ = 0;

    std::atomic<State> state_{State::Idle};
    static_assert(std::atomic<uint32_t>::is_always_lock_free);
    std::atomic<uint32_t> meter_{0};
    std::atomic<float> volume_{0.7f};
    std::atomic<int> effects_{0};
    std::atomic<bool> cached_{false};
    AudioCache cache_{"sdmc:/switch/netease-switch/cache"};
    bool pause_requested_ = false;

    double sample_rate_ = 44100.0;
    uint64_t total_frames_ = 0;
    uint64_t played_frames_ = 0;
    uint64_t audible_frames_ = 0;
    uint64_t seek_offset_frames_ = 0;
    int64_t seek_request_ = -1;

    std::string title_;
    std::string artist_;
    std::string error_;
    std::string pending_url_;
    uint64_t pending_id_ = 0;
    bool prefer_cache_ = true;
    bool overwrite_cache_ = false;
    double initial_position_ = 0.0;
};

} // namespace ntv
