#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace ntv::playback {

constexpr std::array<int, 4> screen_off_minutes{0, 1, 3, 5};

class IdleScreenTimer {
public:
    bool update(double now, int option, bool eligible, bool input) {
        if (!eligible || option <= 0 || option >= static_cast<int>(screen_off_minutes.size())) {
            since_ = -1;
            return false;
        }
        if (input || since_ < 0) since_ = now;
        return now - since_ >= screen_off_minutes[option] * 60;
    }

private:
    double since_ = -1;
};

struct Touch {
    int count = 0;
    int x = 0;
    int y = 0;
    uint32_t id = 0;
};

class InputBarrier {
public:
    void start(double now, double duration) {
        active_ = true;
        until_ = now + duration;
    }

    bool active() const { return active_; }

    bool consume(double now, bool held, bool touch) {
        if (!active_) return false;
        if (now >= until_ && !held && !touch) active_ = false;
        return true;
    }

private:
    double until_ = 0;
    bool active_ = false;
};

constexpr bool nearby(int dx, int dy, int radius) {
    return dx * dx + dy * dy <= radius * radius;
}

class WakeTaps {
public:
    bool update(const Touch &touch, double now) {
        if (touch.count > 1 || (pressed_ && touch.count && touch.id != start_.id)) {
            reset(true);
            return false;
        }
        if (blocked_) {
            if (!touch.count) blocked_ = false;
            return false;
        }
        if (touch.count) {
            if (!pressed_) {
                pressed_ = true;
                start_ = touch;
                pressed_at_ = now;
            } else if (!nearby(touch.x - start_.x, touch.y - start_.y, 22)) {
                reset(true);
            }
            return false;
        }
        if (!pressed_) return false;
        pressed_ = false;
        if (now - pressed_at_ > 0.26) {
            last_at_ = -1;
            return false;
        }
        const bool wake = last_at_ >= 0 && now - last_at_ <= 0.45 &&
                          nearby(start_.x - last_.x, start_.y - last_.y, 96);
        last_ = start_;
        last_at_ = wake ? -1 : now;
        return wake;
    }

    void reset(bool wait_up = false) {
        pressed_ = false;
        blocked_ = wait_up;
        last_at_ = -1;
    }

private:
    Touch start_{};
    Touch last_{};
    double pressed_at_ = 0;
    double last_at_ = -1;
    bool pressed_ = false;
    bool blocked_ = false;
};

constexpr bool lockDiscDrag(int dx, int dy) {
    const int x = dx < 0 ? -dx : dx;
    const int y = dy < 0 ? -dy : dy;
    return x >= 10 && x >= y;
}

constexpr bool rejectDiscDrag(int dx, int dy) {
    const int x = dx < 0 ? -dx : dx;
    const int y = dy < 0 ? -dy : dy;
    return y >= 32 && 2 * y > 3 * x;
}

constexpr bool discDragReachedThreshold(int dx, double held_seconds) {
    const int x = dx < 0 ? -dx : dx;
    return x >= 60 || (x >= 36 && held_seconds <= 0.24);
}

constexpr int discDragDirection(int dx, double held_seconds, int count, bool heartbeat) {
    if (!discDragReachedThreshold(dx, held_seconds)) return 0;
    if (dx < 0 && (count >= 2 || (count == 1 && heartbeat))) return 1;
    if (dx > 0 && count >= 2) return -1;
    return 0;
}

constexpr int adjacentIndex(int count, int current, int pending, int direction) {
    const int base = pending >= 0 && pending < count ? pending : current;
    if (base < 0 || base >= count) return -1;
    if (direction > 0) return base + 1 == count ? 0 : base + 1;
    return base == 0 ? count - 1 : base - 1;
}

constexpr bool canCommitSeek(uint64_t drag_serial, uint64_t play_serial, bool pending) {
    return drag_serial == play_serial && !pending;
}

constexpr double ease(double progress) {
    const double t = std::clamp(progress, 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

class PcmMeter {
public:
    uint32_t measure(const int16_t *samples, std::size_t frames, double sample_rate) {
        if (!frames || sample_rate <= 0) return 0;
        // Downsample the analysis only. Keep independent envelopes for each stereo channel
        // so out-of-phase tracks still show a signal.
        const double rate = sample_rate / 4;
        const double low_factor = 1 - std::exp(-6.283185307 * 220 / rate);
        const double high_factor = 1 - std::exp(-6.283185307 * 2300 / rate);
        std::array<double, 4> squares{};
        for (std::size_t i = 0; i < frames; i += 4) {
            for (std::size_t ch = 0; ch < 2; ++ch) {
                const double sample = samples[2 * i + ch] / 32768.0;
                low_[ch] += low_factor * (sample - low_[ch]);
                mid_[ch] += high_factor * (sample - mid_[ch]);
                const double middle = mid_[ch] - low_[ch];
                const double high = sample - mid_[ch];
                squares[0] += low_[ch] * low_[ch];
                squares[1] += middle * middle;
                squares[2] += high * high;
                squares[3] += sample * sample;
            }
        }
        constexpr std::array<double, 4> gain{3, 4, 5, 2.6};
        const double count = 2.0 * ((frames - 1) / 4 + 1);
        uint32_t packed = 0;
        for (std::size_t i = 0; i < squares.size(); ++i) {
            const double level = std::sqrt(squares[i] / count) * gain[i];
            const auto value = static_cast<uint32_t>(255 * std::min(level, 1.0) + 0.5);
            packed |= value << (8 * i);
        }
        return packed;
    }

private:
    std::array<double, 2> low_{};
    std::array<double, 2> mid_{};
};

} // namespace ntv::playback
