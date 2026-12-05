#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace ntv {

class FfmpegDecoder {
public:
    FfmpegDecoder();
    ~FfmpegDecoder();

    FfmpegDecoder(const FfmpegDecoder &) = delete;
    FfmpegDecoder &operator=(const FfmpegDecoder &) = delete;

    bool open(const std::vector<unsigned char> &data);
    bool seek(uint64_t frame);
    // Returns frames written, zero at EOF, or a negative FFmpeg error code.
    int read(int16_t *out, size_t capacity_samples, int frames);

    int sampleRate() const { return rate_; }
    int channels() const { return 2; }
    uint64_t totalFrames() const { return total_frames_; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    int rate_ = 44100;
    uint64_t total_frames_ = 0;
};

} // namespace ntv
