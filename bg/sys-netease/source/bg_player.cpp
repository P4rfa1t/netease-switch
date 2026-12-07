#include "bg_player.hpp"

#define DR_MP3_IMPLEMENTATION
#include "mp3_stream.hpp"
#include "mp3_resampler.hpp"
#include "mp3_verify.hpp"

#include <algorithm>
#include <cerrno>
#include <mutex>
#include <memory>
#include <switch.h>

namespace ntv::bg {
namespace {

constexpr std::size_t kPageSize = 0x1000;
constexpr std::size_t kBufferFrames = 2048;
constexpr std::size_t kBufferBytes = kBufferFrames * sizeof(StereoFrame);
constexpr std::size_t kDecodeFrames = 512;
constexpr uint64_t kAudioWaitNs = 20'000'000;
constexpr uint64_t kAudioStallNs = 750'000'000;
constexpr std::size_t kWorkerStack = 0xC000;
constexpr std::size_t kNetworkStack = 0x8000;
constexpr std::size_t kPrebuffer = 32 * 1024;

struct alignas(kPageSize) PcmBuffer { StereoFrame pcm[kBufferFrames]; };
static_assert(alignof(PcmBuffer) == kPageSize && sizeof(PcmBuffer) == kBufferBytes &&
              kBufferBytes % kPageSize == 0);

class Lock {
public:
    explicit Lock(Mutex& mutex) : mutex_(mutex) {}
    void lock() { mutexLock(&mutex_); }
    void unlock() { mutexUnlock(&mutex_); }
private:
    Mutex& mutex_;
};

bool wantsPlayback(State state) {
    return state == State::Starting || state == State::Playing;
}

class Playback {
public:
    Playback(const std::atomic<bool>& closing, const std::atomic<bool>& cancel) : mp3_(&closing), online_mp3_cancel_(cancel) {}

    bool openTrack(const char* path, uint32_t initial_ms) {
        return mp3_.open(path) && mp3_.restorePosition(path, initial_ms, initial_frame_);
    }
    bool openStream(StreamSource& source) { return mp3_.openStream(source, online_mp3_cancel_); }

    void resetTrack() {
        mp3_.close();
        ring_.clear();
        rate_ = 0;
        played_ = 0;
        initial_frame_ = 0;
        decoded_count_ = decoded_offset_ = 0;
        input_ended_ = output_ended_ = false;
    }

    bool startAudio() {
        if (R_FAILED(audoutInitialize())) return false;
        const uint32_t rate = audoutGetSampleRate();
        if (rate < 8000 || rate > 192000 || audoutGetChannelCount() != 2 ||
            audoutGetPcmFormat() != PcmFormat_Int16 || R_FAILED(audoutStartAudioOut())) {
            audoutExit();
            return false;
        }
        device_rate_ = rate;
        return true;
    }

    void closeAudio() {
        if (device_rate_ == 0) return;
        audoutStopAudioOut();
        audoutExit();
        device_rate_ = 0;
        submitted_ = 0;
        next_submit_ = next_release_ = 0;
        slots_ = {};
    }

    bool rateChanged() const { return rate_ != 0 && rate_ != device_rate_; }
    bool audioOpen() const { return device_rate_ != 0; }
    bool drained() const { return output_ended_ && ring_.size() == 0; }
    bool playedAnything() const { return played_ != 0; }
    bool decodeFailed() const { return mp3_.failed(); }

    void fill() {
        if (rate_ == 0) {
            rate_ = device_rate_;
            resampler_.reset(mp3_.sampleRate(), rate_, mp3_.channels());
        }
        const auto emit = [this](StereoFrame frame) { ring_.push(frame); };
        const std::size_t max_output = resampler_.maxOutputPerInput();
        while (!output_ended_ && ring_.free() >= max_output) {
            if (decoded_offset_ == decoded_count_ && !input_ended_) {
                decoded_count_ = mp3_.decode(decoded_, kDecodeFrames);
                decoded_offset_ = 0;
                input_ended_ = decoded_count_ < kDecodeFrames;
            }
            if (decoded_offset_ == decoded_count_) {
                resampler_.finish(emit);
                output_ended_ = true;
                break;
            }
            const std::size_t frames = std::min(decoded_count_ - decoded_offset_, ring_.free() / max_output);
            resampler_.push(decoded_ + decoded_offset_ * mp3_.channels(), frames, emit);
            decoded_offset_ += frames;
        }
    }

    bool submit(uint32_t volume) {
        while (slots_[next_submit_].data_size == 0 && ring_.size() > submitted_) {
            const std::size_t frames = std::min(kBufferFrames, ring_.size() - submitted_);
            if (frames < kBufferFrames && !output_ended_) break;
            auto& pcm = buffers_[next_submit_].pcm;
            for (std::size_t i = 0; i < frames; ++i) {
                StereoFrame raw{};
                ring_.peek(submitted_ + i, raw);
                pcm[i].left = scale(raw.left, volume);
                pcm[i].right = scale(raw.right, volume);
            }
            auto& slot = slots_[next_submit_];
            slot = {nullptr, pcm, kBufferBytes, frames * sizeof(StereoFrame), 0};
            if (R_FAILED(audoutAppendAudioOutBuffer(&slot))) return false;
            if (submitted_ == 0) last_release_tick_ = armGetSystemTick();
            submitted_ += frames;
            next_submit_ ^= 1;
        }
        return true;
    }

    bool waitForBuffer() {
        if (submitted_ == 0) return true;
        AudioOutBuffer* released = nullptr;
        u32 count = 0;
        const Result rc = audoutWaitPlayFinish(&released, &count, kAudioWaitNs);
        if (R_FAILED(rc) && R_VALUE(rc) != KERNELRESULT(TimedOut)) return false;
        if (R_SUCCEEDED(rc) && count != 0) {
            auto& slot = slots_[next_release_];
            if (count != 1 || released != &slot || slot.data_size == 0) return false;
            const std::size_t frames = slot.data_size / sizeof(StereoFrame);
            ring_.discard(frames);
            played_ += frames;
            submitted_ -= frames;
            slot.data_size = 0;
            next_release_ ^= 1;
            last_release_tick_ = armGetSystemTick();
        }
        return armTicksToNs(armGetSystemTick() - last_release_tick_) < kAudioStallNs;
    }

    uint32_t elapsedMs() const {
        const uint64_t initial_ms = initial_frame_ ? initial_frame_ * 1000 / mp3_.sampleRate() : 0;
        const uint64_t played_ms = rate_ ? played_ * 1000 / rate_ : 0;
        return static_cast<uint32_t>(std::min<uint64_t>(UINT32_MAX, initial_ms + played_ms));
    }

    uint32_t durationMs() const { return std::max(elapsedMs(), mp3_.durationMs()); }

private:
    static int16_t scale(int16_t sample, uint32_t volume) {
        return static_cast<int16_t>(static_cast<int32_t>(sample) * static_cast<int32_t>(volume) / 100);
    }

    std::array<PcmBuffer, 2> buffers_{};
    std::array<AudioOutBuffer, 2> slots_{};
    StereoRing<2 * kBufferFrames> ring_{};
    Mp3Stream mp3_;
    const std::atomic<bool>& online_mp3_cancel_;
    Mp3Resampler resampler_{};
    int16_t decoded_[kDecodeFrames * 2]{};
    uint64_t last_release_tick_ = 0;
    uint64_t played_ = 0;
    uint64_t initial_frame_ = 0;
    std::size_t submitted_ = 0;
    std::size_t decoded_count_ = 0;
    std::size_t decoded_offset_ = 0;
    unsigned next_submit_ = 0;
    unsigned next_release_ = 0;
    uint32_t rate_ = 0;
    uint32_t device_rate_ = 0;
    bool input_ended_ = false;
    bool output_ended_ = false;
};

} // namespace

Result BgPlayer::start() {
    closing_.store(false, std::memory_order_relaxed);
    condvarInit(&load_done_);
    condvarInit(&audio_released_);
    load_ = QueueLoad::Startup;
    status_ = {kProtocolVersion, State::Stopped, PlayMode::Sequential, 100,
               kNoTrack, 0, 0, 0, 0, Scanning, {}};
    rng_ = static_cast<uint32_t>(armGetSystemTick());
    Result rc = eventCreate(&wake_, false);
    if (R_FAILED(rc)) return rc;
    rc = threadCreate(&thread_, threadEntry, this, nullptr, kWorkerStack, 46, 3);
    if (R_FAILED(rc)) {
        eventClose(&wake_);
        return rc;
    }
    rc = threadStart(&thread_);
    if (R_FAILED(rc)) {
        threadClose(&thread_);
        eventClose(&wake_);
    }
    return rc;
}

void BgPlayer::shutdown() {
    closing_.store(true, std::memory_order_relaxed);
    cancelNetwork();
    eventFire(&wake_);
    threadWaitForExit(&thread_);
    threadClose(&thread_);
    eventClose(&wake_);
}

void BgPlayer::suspend(bool sleeping) {
    Lock mutex(mutex_);
    const std::lock_guard guard(mutex);
    if (sleeping) {
        status_.flags |= Suspended;
        if (wantsPlayback(status_.state)) status_.state = State::Paused;
        if (status_.flags & OnlineTrack) {
            ++track_serial_;
            status_.elapsed_ms = 0;
        }
        status_.flags &= ~Buffering;
        heartbeat_next_ = false;
        cancelNetwork();
        eventFire(&wake_);
        while (audio_releasing_) condvarWait(&audio_released_, &mutex_);
    } else {
        status_.flags &= ~Suspended;
        eventFire(&wake_);
    }
}

BgStatus BgPlayer::status() {
    Lock mutex(mutex_);
    const std::lock_guard guard(mutex);
    return status_;
}

Result BgPlayer::trackInfo(const Request& request, BgTrackInfo& out) {
    Lock mutex(mutex_);
    const std::lock_guard guard(mutex);
    if (request.queue_revision != status_.queue_revision) return result(Error::StaleQueue);
    return queues_[active_queue_].info(request.value, status_.queue_revision, out) ?
        0 : result(Error::OutOfRange);
}

void BgPlayer::resetTrack(uint32_t index, State state) {
    pending_seek_ms_ = 0;
    cancelNetwork();
    ++track_serial_;
    heartbeat_next_ = false;
    status_.flags &= ~(OnlineTrack | Buffering);
    if (queues_[active_queue_].online(index)) status_.flags |= OnlineTrack;
    status_.queue_index = index;
    status_.state = state;
    status_.elapsed_ms = 0;
    status_.duration_ms = queues_[active_queue_].duration(index);
    copyUtf8(status_.error, {});
}

void BgPlayer::finishLoad(Result rc) {
    load_result_ = rc;
    load_ = QueueLoad::None;
    status_.flags &= ~Scanning;
    condvarWakeAll(&load_done_);
}

Result BgPlayer::control(Command command, const Request& request) {
    Lock mutex(mutex_);
    const std::lock_guard guard(mutex);
    const bool playing = wantsPlayback(status_.state);
    if (command == Command::PlayPause || command == Command::Next || command == Command::Previous ||
        command == Command::SelectTrack) {
        if (status_.flags & Suspended) return result(Error::Asleep);
        if (status_.flags & Scanning) return result(Error::Busy);
        if (!status_.queue_count) return result(Error::EmptyQueue);
    }

    switch (command) {
        case Command::PlayPause:
            status_.state = playing ? State::Paused : State::Starting;
            if (playing) {
                if (status_.flags & OnlineTrack) {
                    ++track_serial_;
                    status_.elapsed_ms = 0;
                }
                status_.flags &= ~Buffering;
                heartbeat_next_ = false;
                cancelNetwork();
            } else {
                heartbeat_serial_ = UINT64_MAX;
                ++user_revision_;
                copyUtf8(status_.error, {});
            }
            break;
        case Command::Previous:
        case Command::Next: {
            const auto reason = command == Command::Previous ? BgQueue::Advance::Previous : BgQueue::Advance::Next;
            const auto index = queues_[active_queue_].advance(status_.queue_index, status_.play_mode, reason, rng_);
            ++user_revision_;
            if (index == kNoTrack) {
                pending_seek_ms_ = 0;
                if (!playing) heartbeat_serial_ = UINT64_MAX;
                heartbeat_next_ = true;
                status_.state = State::Starting;
                break;
            }
            resetTrack(index, playing ? State::Starting : status_.state);
            break;
        }
        case Command::SelectTrack:
            if (request.queue_revision != status_.queue_revision) return result(Error::StaleQueue);
            if (request.value >= status_.queue_count) return result(Error::OutOfRange);
            ++user_revision_;
            resetTrack(request.value, State::Starting);
            break;
        case Command::SetMode:
            if (request.value > static_cast<uint32_t>(PlayMode::Heartbeat)) return result(Error::OutOfRange);
            if (status_.play_mode != static_cast<PlayMode>(request.value)) {
                status_.play_mode = static_cast<PlayMode>(request.value);
                heartbeat_serial_ = UINT64_MAX;
                if (status_.play_mode != PlayMode::Heartbeat) heartbeat_next_ = false;
            }
            break;
        case Command::SetSessionDirty:
            net_.markSessionDirty();
            break;
        case Command::SetOnlineQuality:
            if (request.value > 1) return result(Error::OutOfRange);
            status_.flags &= ~OnlineQualityHigh;
            if (request.value) status_.flags |= OnlineQualityHigh;
            break;
        case Command::SetVolume:
            if (request.value > 100) return result(Error::OutOfRange);
            status_.volume_pct = request.value;
            break;
        case Command::Rescan:
        case Command::ReloadHandoff:
        case Command::SwitchSource:
            if (command != Command::Rescan && request.value > 1) return result(Error::OutOfRange);
            if (status_.flags & Scanning) return result(Error::Busy);
            if ((status_.flags & Suspended) && (command == Command::Rescan ||
                (command == Command::SwitchSource && request.value == 0))) return result(Error::Asleep);
            if (command == Command::ReloadHandoff) {
                load_ = request.value ? QueueLoad::HandoffAndPlay : QueueLoad::Handoff;
            } else if (command == Command::SwitchSource && request.value == 1) {
                load_ = QueueLoad::Handoff;
            } else {
                load_ = QueueLoad::Local;
            }
            status_.flags |= Scanning;
            resetTrack(status_.queue_index, State::Stopped);
            if (command != Command::Rescan) {
                eventFire(&wake_);
                while (status_.flags & Scanning) condvarWait(&load_done_, &mutex_);
                return load_result_;
            }
            break;
        case Command::StopAndRelease:
            if (load_ == QueueLoad::HandoffAndPlay) load_ = QueueLoad::Handoff;
            resetTrack(status_.queue_index, State::Stopped);
            break;
        default:
            return result(Error::Unsupported);
    }
    eventFire(&wake_);
    return 0;
}

bool BgPlayer::shouldPlay(uint64_t serial) {
    Lock mutex(mutex_);
    const std::lock_guard guard(mutex);
    return !closing_.load(std::memory_order_relaxed) && serial == track_serial_ &&
           wantsPlayback(status_.state);
}

void BgPlayer::threadEntry(void* context) { static_cast<BgPlayer*>(context)->run(); }

void BgPlayer::networkEntry(void* context) { static_cast<BgPlayer*>(context)->runNetwork(); }

void BgPlayer::cancelNetwork() {
    network_cancel_.store(true);
    media_ring_.wake();
}

void BgPlayer::joinNetwork() {
    if (!network_started_) return;
    // Repeat the DNS interrupt until the worker exits to cover cancellation just
    // before the resolver enters its blocking IPC call.
    while (R_FAILED(waitSingleHandle(network_thread_.handle, 20'000'000))) {
        if (network_cancel_.load()) net_.interruptDns();
    }
    threadWaitForExit(&network_thread_);
    threadClose(&network_thread_);
    network_started_ = false;
}

bool BgPlayer::shouldRefillHeartbeat(uint64_t serial) const {
    const auto index = status_.queue_index;
    return serial == track_serial_ && wantsPlayback(status_.state) &&
        status_.play_mode == PlayMode::Heartbeat && (status_.flags & SourceHandoff) &&
        index < status_.queue_count && (status_.queue_count < kMaxTracks || index > 0) &&
        (heartbeat_next_ || status_.queue_count - index <= 3) && heartbeat_serial_ != serial;
}

bool BgPlayer::startNetwork(uint64_t serial, bool media) {
    Lock mutex(mutex_);
    const std::lock_guard guard(mutex);
    const auto index = status_.queue_index;
    if (closing_.load() || serial != track_serial_ || !wantsPlayback(status_.state) || index >= status_.queue_count)
        return false;
    const auto& queue = queues_[active_queue_];
    heartbeat_seed_ = 0;
    exclude_ids_.clear();
    playlist_ = 0;
    heartbeat_pending_ = false;
    if (shouldRefillHeartbeat(serial)) {

        heartbeat_serial_ = serial;
        heartbeat_pending_ = true;
        heartbeat_seed_ = queue.songId(index);
        if (!heartbeat_seed_) {
            for (uint32_t i = index; i > 0 && !heartbeat_seed_; --i) heartbeat_seed_ = queue.songId(i - 1);
        }
        playlist_ = queue.sourcePlaylistId();
        for (uint32_t i = 0; i < queue.size(); ++i) {
            if (const auto id = queue.songId(i)) exclude_ids_.push_back(id);
        }
    } else if (!media) return false;
    recommendations_.clear();
    heartbeat_result_ = 0;
    heartbeat_done_.store(false);
    media_done_.store(false);
    media_result_.store(0);
    media_retryable_.store(false);
    online_duration_.store(0);
    media_ring_.reset();
    network_song_ = media ? queue.songId(index) : 0;
    network_quality_ = status_.flags & OnlineQualityHigh;
    network_cancel_.store(false);
    if (media) status_.flags |= Buffering;
    auto rc = threadCreate(&network_thread_, networkEntry, this, nullptr, kNetworkStack, 46, 3);
    if (R_SUCCEEDED(rc)) {
        rc = threadStart(&network_thread_);
        if (R_FAILED(rc)) threadClose(&network_thread_);
    }
    network_started_ = R_SUCCEEDED(rc);
    if (!network_started_) {
        heartbeat_pending_ = false;
        media_result_.store(result(Error::Busy));
    }
    return network_started_;
}

void BgPlayer::runNetwork() {
    if (heartbeat_pending_) {
        heartbeat_result_ = net_.fetchHeartbeat(heartbeat_seed_, playlist_, exclude_ids_, recommendations_, network_cancel_);
    }
    heartbeat_done_.store(true);
    eventFire(&wake_);
    if (network_song_) {
        std::string url;
        uint32_t duration = 0;
        uint64_t size = 0;
        Result rc = 0;
        if (net_.resolveMp3Url(network_song_, network_quality_, url, duration, size, rc, network_cancel_)) {
            online_duration_.store(duration);
            int status = 0;
            rc = net_.streamHttpToRing(url, media_ring_, network_cancel_, status, size);
            media_retryable_.store(status == 403 || status == 404 || status == 410 || rc == result(Error::NetworkIo));
        }
        media_result_.store(rc);
        media_done_.store(true);
        media_ring_.finish(R_FAILED(rc));
    }
    eventFire(&wake_);
}

void BgPlayer::collectHeartbeat(uint64_t serial, std::array<bool, kMaxTracks>& bad_tracks) {
    if (!heartbeat_done_.exchange(false)) return;
    heartbeat_pending_ = false;
    Lock mutex(mutex_);
    const std::lock_guard guard(mutex);
    if (serial != track_serial_ || network_cancel_.load() || status_.play_mode != PlayMode::Heartbeat) return;
    if (R_FAILED(heartbeat_result_) && heartbeat_result_ != result(Error::SongUnavailable))
        copyUtf8(status_.error, networkErrorText(heartbeat_result_));
    if (queues_[active_queue_].appendHeartbeatTracks(recommendations_, status_.queue_index, bad_tracks)) {
        status_.queue_count = queues_[active_queue_].size();
        ++status_.queue_revision;
    }
}

void BgPlayer::run() {
    static Playback playback(closing_, network_cancel_);
    static_assert(sizeof(Playback) <= 120 * 1024);
    Lock mutex(mutex_);
    uint64_t open_serial = UINT64_MAX;
    uint64_t user_revision = UINT64_MAX;
    std::array<bool, kMaxTracks> bad_tracks{};
    bool track_open = false;
    unsigned refreshes = 0;

    const auto closeAudio = [&] {
        playback.closeAudio();
        const std::lock_guard guard(mutex);
        status_.flags &= ~AudioOpen;
        audio_releasing_ = false;
        condvarWakeAll(&audio_released_);
    };
    const auto advance = [&](uint64_t serial, bool bad, Result error = 0) {
        const std::lock_guard guard(mutex);
        if (serial != track_serial_ || !wantsPlayback(status_.state)) return;
        const auto index = status_.queue_index;
        if (bad) bad_tracks[index] = true;

        const auto reason = bad ? BgQueue::Advance::BadTrack : BgQueue::Advance::EndOfTrack;
        const uint32_t next = queues_[active_queue_].advance(index, status_.play_mode, reason, rng_, &bad_tracks);
        if (!bad && next == kNoTrack && status_.play_mode == PlayMode::Heartbeat) {
            const std::string error_text(status_.error);
            resetTrack(index, State::Stopped);
            copyUtf8(status_.error, error_text);
            return;
        }
        resetTrack(next == kNoTrack ? index : next, next == kNoTrack ? State::Stopped : State::Starting);
        if (bad) copyUtf8(status_.error, error ? networkErrorText(error) :
                          next == kNoTrack ? "没有可播放的 MP3" : "已跳过无法读取的 MP3");
    };
    const auto audioFailure = [&](uint64_t serial) {
        closeAudio();
        const std::lock_guard guard(mutex);
        if (serial == track_serial_ && wantsPlayback(status_.state)) {
            status_.state = State::Paused;
            if (status_.flags & OnlineTrack) ++track_serial_;
            status_.flags &= ~Buffering;
            cancelNetwork();
            copyUtf8(status_.error, "音频会话中断，按播放重试");
        }
    };

    while (!closing_.load(std::memory_order_relaxed)) {
        eventClear(&wake_);
        uint64_t serial;
        QueueLoad load;
        BgStatus snapshot;
        {
            const std::lock_guard guard(mutex);
            snapshot = status_;
            serial = track_serial_;
            load = load_;
            if ((snapshot.flags & Suspended) && (load == QueueLoad::Startup || load == QueueLoad::Local)) {
                load = QueueLoad::None;
            }
            if (user_revision != user_revision_) {
                user_revision = user_revision_;
                bad_tracks.fill(false);
            }
        }

        if (serial != open_serial) {
            closeAudio();
            cancelNetwork();
            joinNetwork();
            playback.resetTrack();
            open_serial = serial;
            track_open = false;
            refreshes = 0;
        }
        if (load != QueueLoad::None) {
            using ScanResult = BgQueue::ScanResult;
            const unsigned slot = active_queue_ ^ 1;
            auto& pending = queues_[slot];
            HandoffHeader header{};
            // The exporter holds this handle across every media copy and manifest commit.
            std::unique_ptr<FILE, decltype(&std::fclose)> publication(std::fopen(kHandoffLock, "ab"), std::fclose);
            const int lock_error = errno;
            const bool local_fallback = load == QueueLoad::Startup || load == QueueLoad::Local;
            if (!publication && !local_fallback) {
                const std::lock_guard guard(mutex);
                if (lock_error == ENOENT) {
                    status_.flags &= ~HandoffAvailable;
                    copyUtf8(status_.error, "没有有效的交接队列，请从主程序发送");
                    finishLoad(result(Error::NoHandoff));
                } else {
                    copyUtf8(status_.error, "无法读取交接队列，请在发送完成后重试");
                    finishLoad(result(Error::HandoffIo));
                }
                continue;
            }
            const auto handoff_rc = publication ? pending.loadHandoff(kHandoffDirectory, kHandoffManifest,
                                                                       header, &closing_) : ScanResult::Missing;
            if (handoff_rc == ScanResult::Cancelled) break;
            const bool available = handoff_rc == ScanResult::Ok;
            const bool handoff = available && load != QueueLoad::Local;
            const auto rc = !handoff && local_fallback ? pending.scan(kMusicDirectory, &closing_) : handoff_rc;
            if (rc == ScanResult::Cancelled) break;
            bool start = false;
            {
                const std::lock_guard guard(mutex);
                if (publication || load == QueueLoad::Startup) {
                    status_.flags &= ~HandoffAvailable;
                    if (available) status_.flags |= HandoffAvailable;
                }
                if (!handoff && !local_fallback) {
                    publication.reset();
                    copyUtf8(status_.error, "没有有效的交接队列，请从主程序发送");
                    finishLoad(result(Error::NoHandoff));
                    continue;
                }
                start = load_ == QueueLoad::HandoffAndPlay && !(status_.flags & Suspended);
                active_queue_ = slot;
                status_.queue_count = pending.size();
                ++status_.queue_revision;
                status_.flags &= ~SourceHandoff;
                resetTrack(handoff ? header.selected_index : pending.size() ? 0 : kNoTrack, State::Stopped);
                bad_tracks.fill(false);
                if (handoff) {
                    status_.flags |= SourceHandoff;
                    if (!pending.online(header.selected_index)) pending_seek_ms_ = header.elapsed_ms;
                    status_.play_mode = header.play_mode;
                    status_.volume_pct = header.volume_pct;
                } else if (rc == ScanResult::ReadError) copyUtf8(status_.error, "无法读取音乐目录");
                else if (!pending.size()) copyUtf8(status_.error, "音乐目录中没有 MP3");
            }
            if (handoff) pending.pruneOrphanHandoffFiles(kHandoffDirectory);
            publication.reset();
            {
                const std::lock_guard guard(mutex);
                if (start && load_ == QueueLoad::HandoffAndPlay && !(status_.flags & Suspended)) {
                    status_.state = State::Starting;
                }
                finishLoad(rc == ScanResult::ReadError ? result(Error::LocalQueueIo) : 0);
            }
            continue;
        }
        if (!wantsPlayback(snapshot.state)) {
            if (playback.audioOpen()) closeAudio();
            cancelNetwork();
            joinNetwork();
            eventWait(&wake_, UINT64_MAX);
            continue;
        }

        const bool online = snapshot.flags & OnlineTrack;
        uint32_t index;
        auto& queue = queues_[active_queue_];
        collectHeartbeat(serial, bad_tracks);
        bool next_requested;
        {
            const std::lock_guard guard(mutex);
            if (serial != track_serial_ || !wantsPlayback(status_.state)) continue;
            index = status_.queue_index;
            next_requested = heartbeat_next_;
        }
        const auto prepareHeartbeat = [&] {
            if (heartbeat_pending_) return;
            bool can_fetch;
            {
                const std::lock_guard guard(mutex);
                can_fetch = shouldRefillHeartbeat(serial);


            }
            if (!can_fetch) return;
            if (network_started_) {
                cancelNetwork();
                joinNetwork();
            }
            startNetwork(serial, false);
        };
        const auto waitHeartbeat = [&] {
            if (heartbeat_pending_ && !heartbeat_done_.load() && !network_cancel_.load()) {
                eventWait(&wake_, 20'000'000);
                return false;
            }
            collectHeartbeat(serial, bad_tracks);
            return true;
        };
        if (next_requested) {
            closeAudio();
            prepareHeartbeat();
            if (waitHeartbeat()) advance(serial, false);
            continue;
        }
        const auto failedOnline = [&] {
            closeAudio();
            playback.resetTrack();
            track_open = false;
            if (!media_done_.load()) cancelNetwork();
            joinNetwork();
            if (!shouldPlay(serial)) return;
            if (media_retryable_.load() && refreshes == 0) {
                ++refreshes;
                const std::lock_guard guard(mutex);
                if (serial == track_serial_ && wantsPlayback(status_.state)) {
                    status_.flags |= Buffering;
                    status_.state = State::Starting;
                    status_.elapsed_ms = 0;
                }
            } else {
                advance(serial, true, media_result_.load());
            }
        };
        char path[kPathCapacity];
        uint32_t initial_ms = 0;
        if (!online && !queue.path(index, path)) {
            audioFailure(serial);
            continue;
        }
        if (!track_open) {
            if (online) {
                if (network_started_) {
                    cancelNetwork();
                    joinNetwork();
                }
                track_open = startNetwork(serial, true) &&
                             media_ring_.waitPrebuffer(kPrebuffer, network_cancel_) && playback.openStream(media_ring_);
                collectHeartbeat(serial, bad_tracks);
                if (!track_open) {
                    failedOnline();
                    continue;
                }
            } else {
                {
                    const std::lock_guard guard(mutex);
                    if (serial != track_serial_ || !wantsPlayback(status_.state)) continue;
                    initial_ms = pending_seek_ms_;
                    pending_seek_ms_ = 0;
                }
                track_open = playback.openTrack(path, initial_ms);
                if (!track_open) {
                    advance(serial, true);
                    continue;
                }
            }
        }
        const auto finishTrack = [&] {
            if (online && network_song_ && !media_done_.load()) {
                // Xing can end decoding before the HTTP body (including trailers) ends.
                char tail[4096];
                while (!media_done_.load() && !network_cancel_.load())
                    media_ring_.readExact(tail, sizeof(tail), network_cancel_);
            }
            if (!shouldPlay(serial)) return;
            if (online && network_song_ && R_FAILED(media_result_.load())) {
                failedOnline();
                return;
            }
            prepareHeartbeat();
            if (heartbeat_pending_) {
                closeAudio();
                if (!waitHeartbeat()) return;
            }
            advance(serial, playback.decodeFailed() || !playback.playedAnything());
        };
        if (playback.drained()) {
            finishTrack();
            continue;
        }
        if (!online && !network_started_) startNetwork(serial, false);
        if (!shouldPlay(serial)) continue;
        if (!playback.audioOpen()) {
            {
                const std::lock_guard guard(mutex);
                if (serial != track_serial_ || !wantsPlayback(status_.state) || (status_.flags & Suspended)) continue;
                audio_releasing_ = true;
            }
            if (!playback.startAudio()) {
                audioFailure(serial);
                continue;
            }
            if (!online && playback.rateChanged()) {
                initial_ms = playback.elapsedMs();
                playback.resetTrack();
                track_open = playback.openTrack(path, initial_ms);
                if (!track_open) {
                    closeAudio();
                    advance(serial, true);
                    continue;
                }
            }
            const std::lock_guard guard(mutex);
            status_.flags |= AudioOpen;
            status_.flags &= ~Buffering;
        }

        playback.fill();
        if (!shouldPlay(serial)) continue;
        if (online && (playback.decodeFailed() || (media_done_.load() && R_FAILED(media_result_.load())))) {
            failedOnline();
            continue;
        }
        if (playback.drained()) {
            finishTrack();
            continue;
        }
        if (!playback.submit(snapshot.volume_pct) || !playback.waitForBuffer()) {
            audioFailure(serial);
            continue;
        }

        const auto elapsed = playback.elapsedMs();
        const auto duration = playback.durationMs();
        const std::lock_guard guard(mutex);
        if (serial == track_serial_) {
            status_.elapsed_ms = elapsed;
            status_.duration_ms = std::max({duration, queue.duration(status_.queue_index), online ? online_duration_.load() : 0u});
            if (status_.state == State::Starting) status_.state = State::Playing;
        }
    }

    closeAudio();
    cancelNetwork();
    joinNetwork();
    playback.resetTrack();
    const std::lock_guard guard(mutex);
    status_.flags &= ~Buffering;
    if (load_ != QueueLoad::None) finishLoad(result(Error::Cancelled));
}

} // namespace ntv::bg
