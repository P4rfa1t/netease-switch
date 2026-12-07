#pragma once

#define DR_MP3_NO_STDIO
#define DRMP3_DATA_CHUNK_SIZE (16 * 1024)
#include "dr_mp3.h"
#include "stream_ring.hpp"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstdint>
#include <limits>

namespace ntv::bg {

// Define DR_MP3_IMPLEMENTATION before including this header in one translation unit.
class Mp3Stream {
public:
    explicit Mp3Stream(const std::atomic<bool>* cancelled = nullptr) : cancelled_(cancelled) {}
    ~Mp3Stream() { close(); }
    Mp3Stream(const Mp3Stream&) = delete;
    Mp3Stream& operator=(const Mp3Stream&) = delete;

    bool open(const char* path) {
        close();
        file_ = std::fopen(path, "rb");
        if (!file_) return false;
        if (std::setvbuf(file_, read_buffer_, _IOFBF, sizeof(read_buffer_)) != 0 ||
            std::fseek(file_, 0, SEEK_END) != 0 || (file_size_ = std::ftell(file_)) <= 0 ||
            std::fseek(file_, 0, SEEK_SET) != 0) {
            close();
            return false;
        }

        beginDecode();
        const drmp3_allocation_callbacks allocation{this, allocate, reallocate, deallocate};
        initialized_ = drmp3_init(&decoder_, read, seek, tell, nullptr, this, &allocation) != 0;
        if (!initialized_ || failed_ || (channels() != 1 && channels() != 2) ||
            sampleRate() < 8000 || sampleRate() > 48000) {
            close();
            return false;
        }
        return true;
    }

    bool openStream(StreamSource& source) {
        return openStream(source, cancelled_ ? *cancelled_ : never_cancelled_);
    }

    bool openStream(StreamSource& source, const std::atomic<bool>& cancel) {
        close();
        source_ = &source;
        stream_cancelled_ = &cancel;
        beginDecode();
        const drmp3_allocation_callbacks allocation{this, allocate, reallocate, deallocate};
        initialized_ = drmp3_init(&decoder_, read, nullptr, nullptr, nullptr, this, &allocation) != 0;
        if (!initialized_ || failed_ || (channels() != 1 && channels() != 2) ||
            sampleRate() < 8000 || sampleRate() > 48000) {
            close();
            return false;
        }
        return true;
    }

    void close() {
        if (initialized_) drmp3_uninit(&decoder_);
        if (file_) std::fclose(file_);
        initialized_ = false;
        file_ = nullptr;
        source_ = nullptr;
        stream_cancelled_ = nullptr;
        file_size_ = 0;
        decoded_ = 0;
        failed_ = false;
    }

    // An invalid offset or failed seek leaves a freshly opened decoder at frame zero.
    bool restorePosition(const char* path, uint32_t elapsed_ms, uint64_t& frame) {
        frame = 0;
        if (!elapsed_ms || !initialized_ || !file_) return initialized_;
        bytes_left_ = std::numeric_limits<std::size_t>::max();
        const auto total = drmp3_get_pcm_frame_count(&decoder_);
        const auto target = initialSeekFrame(elapsed_ms, sampleRate(), total);
        if (!failed_ && target && drmp3_seek_to_pcm_frame(&decoder_, target) && !failed_) {
            frame = target;
            decoded_ = target;
            return true;
        }
        return open(path);
    }

    static constexpr uint64_t initialSeekFrame(uint32_t elapsed_ms, uint32_t rate, uint64_t total) {
        const auto frame = static_cast<uint64_t>(elapsed_ms) * rate / 1000;
        return frame < total ? frame : 0;
    }

    uint32_t sampleRate() const { return decoder_.sampleRate; }
    uint32_t channels() const { return decoder_.channels; }
    bool failed() const { return failed_; }
    uint64_t decodedFrames() const { return decoded_; }

    std::size_t decode(int16_t* pcm, std::size_t frames) {
        if (!initialized_ || failed_) return 0;
        beginDecode();
        const auto count = drmp3_read_pcm_frames_s16(&decoder_, frames, pcm);
        decoded_ += count;
        return static_cast<std::size_t>(count);
    }

    uint32_t durationMs() const {
        if (!initialized_) return 0;
        double frames = 0;
        if (decoder_.totalPCMFrameCount != std::numeric_limits<drmp3_uint64>::max()) {
            // Apply the Xing/Info gapless values without scanning the file.
            auto count = decoder_.totalPCMFrameCount;
            if (count >= decoder_.delayInPCMFrames) count -= decoder_.delayInPCMFrames;
            if (count >= decoder_.paddingInPCMFrames) count -= decoder_.paddingInPCMFrames;
            frames = static_cast<double>(count);
        } else if (decoder_.atEnd) {
            frames = static_cast<double>(decoded_);
        } else {
            const uint64_t start = decoder_.streamStartOffset;
            const uint64_t consumed = decoder_.streamCursor >= decoder_.dataSize ?
                                      decoder_.streamCursor - decoder_.dataSize : 0;
            if (consumed > start && static_cast<uint64_t>(file_size_) > start) {
                frames = static_cast<double>(decoded_) * (static_cast<uint64_t>(file_size_) - start) /
                         (consumed - start);
            }
        }
        const double ms = frames * 1000.0 / sampleRate();
        return static_cast<uint32_t>(std::min(ms, static_cast<double>(UINT32_MAX)));
    }

private:
    // With metadata callbacks disabled dr_mp3 needs one growable compressed-data buffer.
    static constexpr std::size_t kDecoderCapacity = 32 * 1024;
    static constexpr std::size_t kReadBudget = 256 * 1024;
    void beginDecode() { bytes_left_ = kReadBudget; }

    static void* allocate(std::size_t size, void* context) {
        auto& stream = *static_cast<Mp3Stream*>(context);
        if (stream.buffer_used_ || size > kDecoderCapacity) {
            stream.failed_ = true;
            return nullptr;
        }
        stream.buffer_used_ = true;
        return stream.decoder_buffer_;
    }
    static void* reallocate(void* data, std::size_t size, void* context) {
        if (!data) return allocate(size, context);
        auto& stream = *static_cast<Mp3Stream*>(context);
        if (data != stream.decoder_buffer_ || !stream.buffer_used_ || size > kDecoderCapacity) {
            stream.failed_ = true;
            return nullptr;
        }
        return data;
    }
    static void deallocate(void* data, void* context) {
        auto& stream = *static_cast<Mp3Stream*>(context);
        if (data == stream.decoder_buffer_) stream.buffer_used_ = false;
    }

    static std::size_t read(void* context, void* out, std::size_t size) {
        auto& stream = *static_cast<Mp3Stream*>(context);
        if ((stream.cancelled_ && stream.cancelled_->load(std::memory_order_relaxed)) ||
            size > stream.bytes_left_) {
            stream.failed_ = true;
            return 0;
        }
        if (stream.source_) {
            const auto& cancel = *stream.stream_cancelled_;
            const auto got = stream.source_->readExact(out, size, cancel);
            stream.bytes_left_ -= got;
            if (got < size && (cancel.load() || stream.source_->failed())) stream.failed_ = true;
            return got;
        }
        const std::size_t got = std::fread(out, 1, size, stream.file_);
        stream.bytes_left_ -= got;
        if (std::ferror(stream.file_)) stream.failed_ = true;
        return got;
    }

    static drmp3_bool32 seek(void* context, int offset, drmp3_seek_origin origin) {
        auto& stream = *static_cast<Mp3Stream*>(context);
        const int whence = origin == DRMP3_SEEK_SET ? SEEK_SET :
                           origin == DRMP3_SEEK_CUR ? SEEK_CUR : SEEK_END;
        const long base = whence == SEEK_SET ? 0 :
                          whence == SEEK_END ? stream.file_size_ : std::ftell(stream.file_);
        if (base < 0 || offset < -base || offset > stream.file_size_ - base) return 0;
        return std::fseek(stream.file_, base + offset, SEEK_SET) == 0;
    }

    static drmp3_bool32 tell(void* context, drmp3_int64* out) {
        const auto& stream = *static_cast<Mp3Stream*>(context);
        const long offset = std::ftell(stream.file_);
        if (offset < 0) return 0;
        *out = offset;
        return 1;
    }

    const std::atomic<bool>* cancelled_;
    inline static const std::atomic<bool> never_cancelled_{false};
    const std::atomic<bool>* stream_cancelled_ = nullptr;
    StreamSource* source_ = nullptr;
    std::FILE* file_ = nullptr;
    long file_size_ = 0;
    std::size_t bytes_left_ = 0;
    uint64_t decoded_ = 0;
    bool initialized_ = false;
    bool failed_ = false;
    bool buffer_used_ = false;
    char read_buffer_[16 * 1024];
    alignas(std::max_align_t) unsigned char decoder_buffer_[kDecoderCapacity];
    drmp3 decoder_{};
};

} // namespace ntv::bg
