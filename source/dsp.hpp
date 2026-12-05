#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace ntv {

class AudioDsp {
public:
    static constexpr int eq_count = 22;
    static constexpr int reverb_count = 10;

    static const char *eqName(int index);
    static const char *reverbName(int index);

    void configure(int sample_rate, int eq, int reverb);
    void reset();
    void process(int16_t *stereo, size_t frames);

private:
    struct Filter {
        float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        std::array<float, 2> z1{}, z2{};
        float tick(float input, int channel);
    };
    template <size_t Capacity>
    struct Delay {
        std::array<float, Capacity> buffer{};
        size_t length = 1;
        size_t position = 0;
        float front() const { return buffer[position]; }
        float tap(size_t distance) const {
            return buffer[(position + length - distance) % length];
        }
        void push(float value) {
            buffer[position] = value;
            if (++position == length) position = 0;
        }
        void reset() {
            buffer.fill(0);
            position = 0;
        }
    };

    static Filter peaking(int rate, float frequency, float q, float gain);
    static constexpr int comb_count = 4;
    static constexpr int allpass_count = 2;
    static constexpr int tap_count = 6;
    int rate_ = 0;
    int eq_ = 0;
    int reverb_ = 0;
    std::array<Filter, 10> eq_filters_{};
    size_t eq_bands_ = 0;
    std::array<Filter, 3> tone_{};
    std::array<std::array<Delay<2048>, comb_count>, 2> comb_{};
    std::array<std::array<Delay<1024>, allpass_count>, 2> allpass_{};
    std::array<Delay<9601>, 2> predelay_{};
    std::array<Delay<4800>, 2> reflections_{};
    std::array<std::array<float, comb_count>, 2> comb_feedback_{};
    std::array<std::array<float, comb_count>, 2> damping_state_{};
    std::array<std::array<size_t, tap_count>, 2> taps_{};
    float damping_ = 0, diffusion_ = 0, dry_ = 1, early_ = 0, wet_ = 0, stereo_ = 1;
    bool use_predelay_ = false;
};

} // namespace ntv
