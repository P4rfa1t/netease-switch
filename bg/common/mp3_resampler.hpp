#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace ntv::bg {

struct StereoFrame { int16_t left, right; };
static_assert(sizeof(StereoFrame) == 4);

template <std::size_t Capacity>
class StereoRing {
public:
    static_assert(Capacity > 0);
    std::size_t size() const { return size_; }
    std::size_t free() const { return Capacity - size_; }
    void clear() { head_ = size_ = 0; }

    bool push(StereoFrame frame) {
        if (size_ == Capacity) return false;
        frames_[(head_ + size_) % Capacity] = frame;
        ++size_;
        return true;
    }

    bool peek(std::size_t offset, StereoFrame& frame) const {
        if (offset >= size_) return false;
        frame = frames_[(head_ + offset) % Capacity];
        return true;
    }

    bool discard(std::size_t count) {
        if (count > size_) return false;
        head_ = (head_ + count) % Capacity;
        size_ -= count;
        return true;
    }

private:
    std::array<StereoFrame, Capacity> frames_{};
    std::size_t head_ = 0;
    std::size_t size_ = 0;
};

// Integer phase, in units of 1/output_rate input frames. One input frame of lookahead
// makes linear interpolation identical across block boundaries. Finish once at EOF.
class Mp3Resampler {
public:
    bool reset(uint32_t input_rate, uint32_t output_rate, uint32_t channels) {
        *this = {};
        if (!input_rate || !output_rate || (channels != 1 && channels != 2)) return false;
        input_rate_ = input_rate;
        output_rate_ = output_rate;
        channels_ = channels;
        return true;
    }

    std::size_t maxOutputPerInput() const {
        return input_rate_ ? (uint64_t{output_rate_} + input_rate_ - 1) / input_rate_ : 0;
    }

    template <typename Emit>
    void push(const int16_t* pcm, std::size_t frames, const Emit& emit) {
        if (!input_rate_) return;
        for (std::size_t i = 0; i < frames; ++i, pcm += channels_) {
            const StereoFrame next{pcm[0], pcm[channels_ - 1]};
            if (has_previous_) advance(next, emit);
            previous_ = next;
            has_previous_ = true;
        }
    }

    template <typename Emit>
    void finish(const Emit& emit) {
        if (has_previous_) advance(previous_, emit);
        has_previous_ = false;
    }

private:
    template <typename Emit>
    void advance(StereoFrame next, const Emit& emit) {
        while (phase_ < output_rate_) {
            emit(StereoFrame{interpolate(previous_.left, next.left),
                             interpolate(previous_.right, next.right)});
            phase_ += input_rate_;
        }
        phase_ -= output_rate_;
    }

    int16_t interpolate(int16_t a, int16_t b) const {
        const auto phase = static_cast<int64_t>(phase_);
        return static_cast<int16_t>((a * (output_rate_ - phase) + b * phase) / output_rate_);
    }

    uint32_t input_rate_ = 0;
    uint32_t output_rate_ = 0;
    uint32_t channels_ = 0;
    uint64_t phase_ = 0;
    StereoFrame previous_{};
    bool has_previous_ = false;
};

} // namespace ntv::bg
