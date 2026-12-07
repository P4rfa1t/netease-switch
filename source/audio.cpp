#include "audio.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <new>
#include <cstring>
#include <vector>

#include <SDL2/SDL.h>

#include "dr_flac.h"
#include "dsp.hpp"
#include "ffmpeg_decoder.hpp"
#include "dr_mp3.h"
#include "http.hpp"
#include "playback_interaction.hpp"
#include "util.hpp"

namespace ntv {

namespace {
constexpr size_t kChunkFrames = 2048;

struct Mp3Decoder {
    drmp3 decoder{};
    bool opened = false;
    ~Mp3Decoder() { if (opened) drmp3_uninit(&decoder); }
};

struct CacheWrite {
    AudioCache &cache;
    const std::vector<unsigned char> &bytes;
    const std::atomic<bool> &cancel;
    uint64_t id;
    uint64_t generation;
    bool overwrite;
    Thread thread{};
    bool running = false;

    void start() {
        const auto entry = [](void *context) {
            auto &job = *static_cast<CacheWrite *>(context);
            try {
                job.cache.commit(job.id, job.bytes, job.generation, job.cancel, job.overwrite);
            } catch (const std::bad_alloc &) {
                logf("[audio] cache write ran out of memory");
            }
        };
        if (R_FAILED(threadCreate(&thread, entry, this, nullptr, 64 * 1024, 0x30, -2))) return;
        running = R_SUCCEEDED(threadStart(&thread));
        if (!running) threadClose(&thread);
    }

    ~CacheWrite() {
        if (!running) return;
        threadWaitForExit(&thread);
        threadClose(&thread);
    }
};

struct AudioDevice {
    SDL_AudioDeviceID id;
    ~AudioDevice() { if (id) SDL_CloseAudioDevice(id); }
};
} // namespace

Player::~Player() {
    stop();
}

bool Player::init() {
    if (!SDL_WasInit(SDL_INIT_AUDIO)) {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
            logf("[audio] SDL audio init failed: %s", SDL_GetError());
            return false;
        }
    }
    return true;
}

void Player::shutdown() {
    stop();
}

void Player::play(uint64_t id, const std::string &url, const std::string &title, const std::string &artist,
                  double initial_position, bool start_paused, bool prefer_cache, bool overwrite_cache) {
    stop();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        title_ = title;
        artist_ = artist;
        pending_url_ = url;
        pending_id_ = id;
        prefer_cache_ = prefer_cache;
        overwrite_cache_ = overwrite_cache;
        initial_position_ = initial_position;
        pause_requested_ = start_paused;
    }
    state_ = State::Loading;

    Result rc = threadCreate(&thread_, &Player::threadEntry, this, nullptr, 1024 * 1024, 0x2C, -2);
    if (R_FAILED(rc)) {
        logf("[audio] threadCreate failed: 0x%x", rc);
        fail("无法创建播放线程");
        return;
    }
    rc = threadStart(&thread_);
    if (R_FAILED(rc)) {
        logf("[audio] threadStart failed: 0x%x", rc);
        threadClose(&thread_);
        fail("无法启动播放线程");
        return;
    }
    thread_running_ = true;
}

void Player::stop() {
    if (thread_running_) {
        stop_ = true;
        threadWaitForExit(&thread_);
        threadClose(&thread_);
        thread_running_ = false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    ring_.clear();
    read_pos_ = write_pos_ = count_ = 0;
    audible_frames_ = played_frames_ = seek_offset_frames_ = total_frames_ = 0;
    seek_request_ = -1;
    pause_requested_ = false;
    error_.clear();
    title_.clear();
    artist_.clear();
    pending_url_.clear();
    cached_ = false;
    clearAudioLevels();
    stop_ = false;
    state_ = State::Idle;
}

void Player::togglePause() {
    std::lock_guard<std::mutex> lock(mutex_);
    const State state = state_.load();
    if (state == State::Playing || state == State::Paused) pause_requested_ = !pause_requested_;
}

void Player::pause() {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto state = state_.load();
    if (state == State::Loading || state == State::Playing || state == State::Paused) pause_requested_ = true;
}

void Player::seek(double seconds) {
    if (!std::isfinite(seconds)) return;
    std::lock_guard<std::mutex> lock(mutex_);
    const State state = state_.load();
    if (state != State::Playing && state != State::Paused) return;
    const double frames = std::max(0.0, seconds) * sample_rate_;
    const uint64_t max_frame = total_frames_ ? std::min<uint64_t>(total_frames_, INT64_MAX) : INT64_MAX;
    seek_request_ = frames >= static_cast<double>(max_frame) ? static_cast<int64_t>(max_frame)
                                                            : static_cast<int64_t>(frames);
}

void Player::adjustVolume(float delta) {
    float v = volume_.load() + delta;
    volume_ = std::clamp(v, 0.0f, 1.0f);
}

void Player::setEffects(int eq, int reverb) {
    effects_ = std::clamp(eq, 0, AudioDsp::eq_count) +
               (AudioDsp::eq_count + 1) * std::clamp(reverb, 0, AudioDsp::reverb_count);
}

double Player::position() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (sample_rate_ <= 0) return 0.0;
    return (double)(seek_offset_frames_ + played_frames_) / sample_rate_;
}

double Player::playedSeconds() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return sample_rate_ > 0.0 ? audible_frames_ / sample_rate_ : 0.0;
}

double Player::duration() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (sample_rate_ <= 0) return 0.0;
    return (double)total_frames_ / sample_rate_;
}

std::string Player::title() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return title_;
}

std::string Player::artist() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return artist_;
}

std::string Player::error() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return error_;
}

void Player::threadEntry(void *arg) {
    auto &player = *static_cast<Player *>(arg);
    try {
        player.threadMain();
    } catch (const std::bad_alloc &) {
        player.fail("音频内存不足");
    }
}

void Player::fail(const std::string &message) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stop_) return;
    error_ = message;
    clearAudioLevels();
    state_ = State::Error;
}

void Player::clearAudioLevels() {
    meter_.store(0, std::memory_order_relaxed);
}

void Player::sdlCallback(void *userdata, uint8_t *stream, int len) {
    static_cast<Player *>(userdata)->audioCallback(stream, len);
}

void Player::audioCallback(uint8_t *stream, int len) {
    int16_t *out = (int16_t *)stream;
    size_t frames = (size_t)len / 4; // stereo s16
    size_t written = 0;
    float vol = volume_.load();

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (pause_requested_ || ring_.empty()) {
            memset(stream, 0, len);
            return;
        }
        size_t available = count_ / 2;
        size_t n = std::min(frames, available);
        size_t mask = ring_.size();
        for (size_t i = 0; i < n * 2; ++i) {
            int32_t v = (int32_t)(ring_[(read_pos_ + i) % mask] * vol);
            out[i] = (int16_t)std::clamp(v, -32768, 32767);
        }
        read_pos_ = (read_pos_ + n * 2) % mask;
        count_ -= n * 2;
        played_frames_ += n;
        audible_frames_ += n;
        written = n;
    }

    if (written < frames) {
        memset(out + written * 2, 0, (frames - written) * 4);
    }
}

size_t Player::ringFree() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return ring_.empty() ? 0 : ring_.size() - count_;
}

void Player::appendStereo(const int16_t *in, size_t frames) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (ring_.empty()) return;
    const size_t samples = frames * 2;
    const size_t first = std::min(samples, ring_.size() - write_pos_);
    std::copy_n(in, first, ring_.data() + write_pos_);
    std::copy_n(in + first, samples - first, ring_.data());
    write_pos_ = (write_pos_ + samples) % ring_.size();
    count_ += samples;
}

void Player::threadMain() {
    std::string url;
    double initial_position;
    bool paused;
    uint64_t id;
    bool prefer_cache;
    bool overwrite_cache;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        url = pending_url_;
        initial_position = initial_position_;
        paused = pause_requested_;
        id = pending_id_;
        prefer_cache = prefer_cache_;
        overwrite_cache = overwrite_cache_;
    }

    HttpClient http;
    std::vector<unsigned char> file;
    std::string failure;
    const auto cache_generation = cache_.generation();
    bool cached = (url.empty() || (prefer_cache && initial_position <= 0)) && cache_.read(id, file, stop_);
    if (!cached) {
        if (url.empty()) {
            fail("歌曲缓存已失效，请重新播放");
            return;
        }
        if (!http.download(url, HttpClient::Media::Audio, file, &stop_, &failure)) {
            cached = cache_.read(id, file, stop_);
            if (!cached) {
                if (!stop_) fail("音频下载失败: " + failure);
                return;
            }
        }
    }
    if (stop_) return;
    cached_ = cached;
    // Both decoder and cache writer read the same immutable media buffer.
    CacheWrite cache_write{cache_, file, stop_, id, cache_generation, overwrite_cache};
    const auto failDecode = [&](const char *message) {
        if (stop_) return;
        if (cached) cache_.remove(id, cache_generation);
        fail(message);
    };

    // Sniff the container instead of trusting the requested format. Note that
    // most streams start with an ID3v2 tag, so the real marker sits after it.
    size_t probe = 0;
    bool has_id3 = file.size() > 10 && memcmp(file.data(), "ID3", 3) == 0;
    if (has_id3) {
        // ID3v2 size is a 28-bit syncsafe integer at offset 6.
        size_t tag = ((size_t)(file[6] & 0x7F) << 21) | ((size_t)(file[7] & 0x7F) << 14) |
                     ((size_t)(file[8] & 0x7F) << 7) | (size_t)(file[9] & 0x7F);
        probe = 10 + tag;
        if (probe + 8 > file.size()) probe = 0;
    }

    const unsigned char *body = file.data() + probe;
    size_t body_len = file.size() - probe;

    bool is_flac = body_len > 4 && memcmp(body, "fLaC", 4) == 0;
    bool is_m4a = body_len > 12 && memcmp(body + 4, "ftyp", 4) == 0;
    // ADTS has zero layer bits. A valid MPEG audio header has a nonzero layer.
    bool is_aac = body_len >= 7 && body[0] == 0xFF && (body[1] & 0xF6) == 0xF0;
    bool looks_html = body_len > 5 && memcmp(body, "<!DOC", 5) == 0;
    bool looks_json = body_len > 1 && body[0] == '{';

    char magic[8] = {};
    for (int i = 0; i < 4 && (size_t)i < body_len; ++i) {
        magic[i] = (body[i] >= 32 && body[i] < 127) ? (char)body[i] : '.';
    }
    logf("[audio] %zu bytes, id3=%d probe=%zu magic=%02X%02X%02X%02X (%s)", file.size(),
         (int)has_id3, probe, body_len > 0 ? body[0] : 0, body_len > 1 ? body[1] : 0,
         body_len > 2 ? body[2] : 0, body_len > 3 ? body[3] : 0, magic);

    Mp3Decoder mp3;
    std::unique_ptr<drflac, decltype(&drflac_close)> flac(nullptr, drflac_close);
    FfmpegDecoder ffmpeg;
    bool using_ffmpeg = is_m4a || is_aac;
    int channels;
    uint32_t rate;
    uint64_t total;

    if (looks_html || looks_json) {
        failDecode("取到的不是音频（链接已失效或需要重新登录）");
        return;
    }

    if (is_flac) {
        flac.reset(drflac_open_memory(file.data(), file.size(), nullptr));
        if (!flac) {
            failDecode("FLAC 解码失败");
            return;
        }
        channels = flac->channels;
        rate = flac->sampleRate;
        total = flac->totalPCMFrameCount;
    } else if (using_ffmpeg) {
        if (!ffmpeg.open(file)) {
            failDecode("M4A/AAC 解码失败");
            return;
        }
        channels = ffmpeg.channels();
        rate = static_cast<uint32_t>(ffmpeg.sampleRate());
        total = ffmpeg.totalFrames();
    } else {
        mp3.opened = drmp3_init_memory(&mp3.decoder, file.data(), file.size(), nullptr);
        if (!mp3.opened) {
            failDecode("MP3 解码失败（格式可能不受支持）");
            return;
        }
        channels = mp3.decoder.channels;
        rate = mp3.decoder.sampleRate;
        total = drmp3_get_pcm_frame_count(&mp3.decoder);
    }
    if (stop_) return;
    if (channels <= 0 || channels > 8 || rate == 0 || rate > 768000) {
        failDecode("音频采样率或声道数不受支持");
        return;
    }

    SDL_AudioSpec want{};
    want.freq = static_cast<int>(rate);
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 1024;
    want.callback = &Player::sdlCallback;
    want.userdata = this;

    // The worker owns SDL device calls. The device is always destroyed outside mutex_.
    AudioDevice device{SDL_OpenAudioDevice(nullptr, 0, &want, nullptr, 0)};
    if (!device.id) {
        fail(std::string("音频设备打开失败: ") + SDL_GetError());
        return;
    }
    std::vector<int16_t> chunk(kChunkFrames * std::max(2, channels));
    AudioDsp dsp;
    playback::PcmMeter meter;
    int active_effects = -1;
    auto seekDecoder = [&](uint64_t target) {
        if (using_ffmpeg) return ffmpeg.seek(target);
        if (flac) return drflac_seek_to_pcm_frame(flac.get(), target) != 0;
        return drmp3_seek_to_pcm_frame(&mp3.decoder, target) != 0;
    };
    uint64_t initial_frame = 0;
    if (std::isfinite(initial_position) && initial_position > 0.0) {
        const uint64_t limit = total ? std::min<uint64_t>(total - 1, INT64_MAX) : INT64_MAX;
        const double requested = initial_position * rate;
        const uint64_t target = requested >= static_cast<double>(limit) ? limit : static_cast<uint64_t>(requested);
        if (target && seekDecoder(target)) initial_frame = target;
        else if (target) logf("[audio] unable to restore playback position");
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        sample_rate_ = rate;
        total_frames_ = total;
        played_frames_ = 0;
        seek_offset_frames_ = initial_frame;
        read_pos_ = write_pos_ = count_ = 0;
        // Leave at most half a block of old PCM queued when the next block is rendered.
        ring_.assign((kChunkFrames + want.samples) * 2, 0);
    }

    bool at_end = false;
    bool produced_audio = false;
    int decoder_error = 0;
    while (!stop_) {
        int64_t request;
        bool pause;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            request = seek_request_;
            seek_request_ = -1;
            pause = pause_requested_;
            if (at_end && count_ == 0 && request < 0 && (!pause || decoder_error < 0)) {
                clearAudioLevels();
                if (decoder_error < 0) {
                    lock.unlock();
                    logf("[audio] decode failed: %d", decoder_error);
                    failDecode("音频解码中断");
                } else {
                    state_ = State::Finished;
                }
                return;
            }
        }

        if (produced_audio && pause != paused) {
            SDL_PauseAudioDevice(device.id, pause ? 1 : 0);
            paused = pause;
            if (paused) clearAudioLevels();
            state_ = paused ? State::Paused : State::Playing;
        }
        if (request >= 0) {
            const uint64_t target = static_cast<uint64_t>(request);
            if (seekDecoder(target)) {
                dsp.reset();
                meter = {};
                clearAudioLevels();
                std::lock_guard<std::mutex> lock(mutex_);
                read_pos_ = write_pos_ = count_ = 0;
                seek_offset_frames_ = target;
                played_frames_ = 0;
                at_end = false;
                decoder_error = 0;
            } else {
                logf("[audio] seek failed at frame %llu", static_cast<unsigned long long>(target));
            }
        }

        if (at_end || ringFree() < kChunkFrames * 2) {
            SDL_Delay(at_end || pause ? 5 : 1);
            continue;
        }

        int got = using_ffmpeg ? ffmpeg.read(chunk.data(), chunk.size(), kChunkFrames)
                  : flac ? static_cast<int>(drflac_read_pcm_frames_s16(flac.get(), kChunkFrames, chunk.data()))
                         : static_cast<int>(drmp3_read_pcm_frames_s16(&mp3.decoder, kChunkFrames, chunk.data()));
        if (got <= 0) {
            if (!produced_audio) {
                if (initial_frame > 0 && seekDecoder(0)) {
                    initial_frame = 0;
                    std::lock_guard<std::mutex> lock(mutex_);
                    seek_offset_frames_ = 0;
                    continue;
                }
                failDecode(got < 0 ? "音频解码失败" : "解码后没有得到音频数据");
                return;
            }
            at_end = true;
            decoder_error = got;
        } else {
            if (channels == 1) {
                for (int i = got - 1; i >= 0; --i) {
                    chunk[i * 2 + 1] = chunk[i];
                    chunk[i * 2] = chunk[i];
                }
            } else if (channels > 2) {
                for (int i = 0; i < got; ++i) {
                    chunk[i * 2] = chunk[i * channels];
                    chunk[i * 2 + 1] = chunk[i * channels + 1];
                }
            }
            const int effects = effects_.load();
            if (effects != active_effects) {
                constexpr int stride = AudioDsp::eq_count + 1;
                dsp.configure(static_cast<int>(rate), effects % stride, effects / stride);
                active_effects = effects;
            }
            if (effects) dsp.process(chunk.data(), static_cast<size_t>(got));
            if (!pause) {
                const auto frames = static_cast<size_t>(got);
                meter_.store(meter.measure(chunk.data(), frames, rate), std::memory_order_relaxed);
            }
            appendStereo(chunk.data(), static_cast<size_t>(got));
            if (!produced_audio) {
                if (stop_) return;
                produced_audio = true;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    paused = pause_requested_;
                    state_ = paused ? State::Paused : State::Playing;
                }
                if (!paused) SDL_PauseAudioDevice(device.id, 0);
                else clearAudioLevels();
                if (!cached && initial_position <= 0 && !stop_) cache_write.start();
            }
        }
    }
}

} // namespace ntv
