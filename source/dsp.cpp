#include "dsp.hpp"

#include <algorithm>
#include <cmath>

namespace ntv {
namespace {

struct EqPreset {
    const char *name;
    std::array<float, 10> gains;
};
struct ToneBand { float frequency, q, gain; };
struct ReverbPreset {
    const char *name;
    uint32_t pattern;
    float room, reflection_delay, predelay, decay, damping, diffusion, width;
    float dry, early, wet;
    std::array<ToneBand, 3> tone;
};

constexpr EqPreset eq_presets[]{
    {"ACG", {4.0f, 6.19f, 3.5f, -0.5f, -0.8f, 2.0f, 5.19f, 1.0f, 1.5f, 4.0f}},
    {"抒情", {0.0f, 3.0f, 0.0f, -0.8f, 1.5f, 4.8f, 5.8f, 3.2f, 0.5f, 2.0f}},
    {"低音与高音", {6.0f, 5.0f, 6.2f, 1.5f, 0.0f, 0.0f, 1.0f, 3.2f, 4.0f, 0.0f}},
    {"低音", {6.0f, 4.5f, 6.2f, 2.09f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
    {"蓝调", {2.0f, 6.0f, 4.5f, 0.0f, -2.2f, -1.5f, 2.0f, 2.5f, 1.79f, 3.0f}},
    {"中国风", {4.0f, 2.0f, 2.0f, -0.5f, -1.0f, 3.5f, 4.5f, 1.0f, 1.0f, 3.0f}},
    {"古典", {4.5f, 4.0f, 3.0f, 2.29f, -1.0f, -1.2f, 0.0f, 1.79f, 3.0f, 4.5f}},
    {"乡村", {0.0f, 2.2f, 3.0f, 0.6f, 0.0f, 2.29f, 3.09f, 1.0f, -0.19f, -0.3f}},
    {"舞曲", {4.0f, 5.8f, 7.0f, 0.0f, 1.5f, 3.0f, 4.59f, 4.0f, 3.2f, 0.0f}},
    {"慢拍", {2.0f, 0.0f, 0.6f, 0.0f, -0.8f, 0.0f, 0.0f, 0.0f, -1.0f, 1.0f}},
    {"电子", {5.0f, 6.09f, 5.2f, 0.0f, -1.6f, 1.5f, 0.0f, 1.0f, 4.57f, 3.77f}},
    {"重金属", {-2.5f, 5.29f, 4.49f, -2.0f, -2.09f, -1.6f, 2.09f, 3.0f, 1.11f, 4.0f}},
    {"嘻哈", {5.6f, 5.09f, 4.0f, 0.5f, -2.0f, 1.2f, 3.79f, 0.5f, 3.5f, 4.0f}},
    {"爵士", {3.2f, 3.0f, 1.5f, 2.4f, -1.5f, -1.0f, 0.0f, 1.6f, 2.0f, 4.5f}},
    {"现场", {5.59f, 5.0f, 6.0f, 0.0f, -1.0f, 0.0f, 3.09f, 4.5f, 6.0f, 5.0f}},
    {"中频", {-2.0f, -3.0f, -3.5f, 0.0f, 1.29f, 4.5f, 3.2f, 2.0f, -1.5f, -2.0f}},
    {"流行", {-1.5f, -1.0f, 0.0f, 1.79f, 4.0f, 3.79f, 1.79f, 0.5f, -1.0f, 1.0f}},
    {"摇滚", {4.5f, 3.09f, 3.4f, 1.2f, 0.0f, -1.0f, 0.0f, 1.5f, 2.79f, 4.5f}},
    {"柔和低音", {3.5f, 2.2f, 1.0f, 0.6f, 0.0f, 0.0f, 0.0f, -2.0f, -2.5f, -2.0f}},
    {"柔和高音", {-3.0f, -1.88f, 0.0f, 0.0f, 0.0f, 0.0f, -0.5f, -1.28f, 3.2f, 2.0f}},
    {"柔和", {0.5f, 0.3f, 0.0f, 0.0f, 0.0f, 0.0f, -0.5f, -2.08f, -2.79f, 0.0f}},
    {"强劲低音", {6.0f, 5.5f, 8.3f, 2.07f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}},
};
constexpr ReverbPreset reverb_presets[]{
    {"浴室", 24, 50.0f, 40.0f, 0.0f, 3.59f, 2.0f, 40.0f, 110.0f,
     0.0f, -3.0f, -20.0f, {{{200.0f, 1.0f, -1.0f}, {2000.0f, 0.5f, -3.0f}, {8000.0f, 0.5f, 0.0f}}}},
    {"明亮室内", 0, 80.0f, 40.0f, 25.0f, 2.4f, 2.0f, 80.0f, 180.0f,
     0.0f, -15.0f, -20.0f, {{{160.0f, 1.0f, -2.0f}, {2000.0f, 0.5f, -2.5f}, {8000.0f, 0.5f, -3.0f}}}},
    {"混凝土场馆", 2, 90.0f, 40.0f, 110.0f, 2.5f, 2.79f, 44.0f, 180.0f,
     0.0f, -5.0f, -24.0f, {{{200.0f, 1.0f, -4.0f}, {2000.0f, 0.5f, 0.0f}, {8000.0f, 0.5f, 0.0f}}}},
    {"大厅", 15, 100.0f, 40.0f, 130.0f, 3.5f, 3.5f, 80.0f, 180.0f,
     0.0f, -30.0f, -25.0f, {{{125.0f, 1.0f, 2.0f}, {2000.0f, 0.5f, -6.0f}, {8000.0f, 0.5f, -4.0f}}}},
    {"大房间", 23, 60.0f, 40.0f, 25.0f, 1.2f, 2.5f, 80.0f, 150.0f,
     0.0f, -14.0f, -17.0f, {{{160.0f, 1.0f, -1.0f}, {2000.0f, 0.5f, -3.0f}, {8000.0f, 0.5f, -3.0f}}}},
    {"夜店", 4, 70.0f, 40.0f, 25.0f, 1.5f, 2.79f, 80.0f, 150.0f,
     0.0f, -23.0f, -20.0f, {{{200.0f, 1.0f, -1.0f}, {2000.0f, 0.5f, -3.0f}, {8000.0f, 0.5f, -5.0f}}}},
    {"泳池", 28, 100.0f, 40.0f, 50.0f, 4.5f, 2.0f, 50.0f, 110.0f,
     0.0f, -8.0f, -23.0f, {{{200.0f, 1.0f, -4.0f}, {2000.0f, 0.5f, 0.0f}, {8000.0f, 0.5f, 0.0f}}}},
    {"演奏厅", 17, 85.0f, 40.0f, 100.0f, 2.59f, 3.39f, 52.0f, 160.0f,
     0.0f, -12.0f, -21.0f, {{{200.0f, 1.0f, -6.0f}, {2000.0f, 0.5f, 0.0f}, {8000.0f, 0.5f, -3.5f}}}},
    {"小型板式", 18, 80.0f, 40.0f, 0.0f, 2.4f, 2.0f, 80.0f, 90.0f,
     0.0f, -30.0f, -19.0f, {{{250.0f, 1.0f, -6.0f}, {2000.0f, 0.5f, 0.0f}, {8000.0f, 0.5f, -3.0f}}}},
    {"人声板式", 21, 20.0f, 40.0f, 0.0f, 1.2f, 1.78f, 80.0f, 150.0f,
     0.0f, -9.0f, -18.0f, {{{250.0f, 1.0f, -6.0f}, {2000.0f, 0.5f, 4.0f}, {8000.0f, 0.5f, -1.0f}}}},
};
static_assert(std::size(eq_presets) == AudioDsp::eq_count);
static_assert(std::size(reverb_presets) == AudioDsp::reverb_count);

constexpr std::array<float, 10> frequencies{31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};

float linearGain(float db) { return std::pow(10.0f, db / 20.0f); }

float softLimit(float sample) {
    constexpr float knee = 24576.0f;
    constexpr float headroom = 32760.0f - knee;
    const float magnitude = std::abs(sample);
    if (magnitude <= knee) return sample;
    const float excess = magnitude - knee;
    return std::copysign(knee + headroom * (excess / (excess + headroom)), sample);
}

} // namespace

const char *AudioDsp::eqName(int index) {
    return index > 0 && index <= eq_count ? eq_presets[index - 1].name : "关";
}

const char *AudioDsp::reverbName(int index) {
    return index > 0 && index <= reverb_count ? reverb_presets[index - 1].name : "关";
}

AudioDsp::Filter AudioDsp::peaking(int rate, float frequency, float q, float gain) {
    if (gain == 0 || frequency >= rate * 0.5f) return {};
    const double a = std::pow(10.0, gain / 40.0);
    const double omega = 6.283185307179586 * frequency / rate;
    const double alpha = std::sin(omega) / (2 * q);
    const double a0 = 1 + alpha / a;
    const float b1 = static_cast<float>(-2 * std::cos(omega) / a0);
    return {static_cast<float>((1 + alpha * a) / a0), b1,
            static_cast<float>((1 - alpha * a) / a0), b1,
            static_cast<float>((1 - alpha / a) / a0), {}, {}};
}

float AudioDsp::Filter::tick(float input, int channel) {
    const float output = b0 * input + z1[channel];
    z1[channel] = b1 * input - a1 * output + z2[channel];
    z2[channel] = b2 * input - a2 * output;
    return output;
}

void AudioDsp::configure(int rate, int eq, int reverb) {
    eq = std::clamp(eq, 0, eq_count);
    reverb = std::clamp(reverb, 0, reverb_count);
    if (rate <= 0 || (rate_ == rate && eq_ == eq && reverb_ == reverb)) return;
    if (rate_ != rate || eq_ != eq) {
        eq_bands_ = 0;
        if (eq) {
            for (size_t i = 0; i < frequencies.size(); ++i) {
                const float gain = eq_presets[eq - 1].gains[i];
                if (gain != 0 && frequencies[i] < rate * 0.5f)
                    eq_filters_[eq_bands_++] = peaking(rate, frequencies[i], 1.41f, gain);
            }
        }
    }
    if (reverb && (rate_ != rate || reverb_ != reverb)) {
        const auto &preset = reverb_presets[reverb - 1];
        constexpr int comb_lengths[]{1116, 1188, 1277, 1356};
        constexpr int allpass_lengths[]{556, 441};
        dry_ = linearGain(preset.dry);
        // Reflections add mostly in power. Cap individual taps in very live rooms.
        early_ = std::min(0.24f, 0.8f * linearGain(preset.early));
        // The comb/diffuser network already spreads the late tail in time.
        wet_ = 1.25f * linearGain(preset.wet);
        damping_ = std::clamp(preset.damping * 0.25f, 0.0f, 0.95f);
        diffusion_ = std::clamp(preset.diffusion * 0.01f, 0.2f, 0.85f);
        stereo_ = std::clamp(preset.width / 180.0f, 0.0f, 1.0f);
        use_predelay_ = preset.predelay > 0;
        for (size_t i = 0; i < tone_.size(); ++i) {
            const auto &band = preset.tone[i];
            tone_[i] = peaking(rate, band.frequency, band.q, band.gain);
        }
        for (int ch = 0; ch < 2; ++ch) {
            const auto scale = [rate, ch](int length, size_t capacity) {
                const auto samples = static_cast<size_t>((length + 23 * ch) * (rate / 44100.0));
                return std::clamp(samples, size_t{1}, capacity);
            };
            for (int i = 0; i < comb_count; ++i) {
                auto &delay = comb_[ch][i];
                delay.length = scale(comb_lengths[i], delay.buffer.size());
                delay.reset();
                comb_feedback_[ch][i] = std::min(0.98f, std::pow(10.0f,
                    -3.0f * delay.length / (rate * preset.decay)));
            }
            for (int i = 0; i < allpass_count; ++i) {
                auto &delay = allpass_[ch][i];
                delay.length = scale(allpass_lengths[i], delay.buffer.size());
                delay.reset();
            }
            auto &pre = predelay_[ch];
            pre.length = std::clamp(static_cast<size_t>(rate * preset.predelay / 1000), size_t{1}, pre.buffer.size());
            pre.reset();
            auto &er = reflections_[ch];
            er.length = std::clamp(static_cast<size_t>(rate * (preset.reflection_delay + preset.room * 0.55f) / 1000),
                                   size_t{2}, er.buffer.size());
            er.reset();
            uint32_t seed = preset.pattern * 11 + ch + 1;
            for (auto &tap : taps_[ch]) {
                seed = seed * 1664525u + 1013904223u;
                const auto start = std::min(er.length - 1,
                    static_cast<size_t>(rate * preset.reflection_delay / 1000));
                tap = std::max(size_t{1}, start + (seed >> 16) % (er.length - start));
            }
        }
        damping_state_ = {};
    }
    rate_ = rate;
    eq_ = eq;
    reverb_ = reverb;
}

void AudioDsp::reset() {
    const int rate = rate_;
    rate_ = 0;
    configure(rate, eq_, reverb_);
}

void AudioDsp::process(int16_t *stereo, size_t frames) {
    if (!eq_ && !reverb_) return;
    for (size_t frame = 0; frame < frames; ++frame, stereo += 2) {
        float dry[2]{static_cast<float>(stereo[0]), static_cast<float>(stereo[1])};
        float wet[2]{};
        for (int ch = 0; ch < 2; ++ch) {
            for (size_t i = 0; i < eq_bands_; ++i) dry[ch] = eq_filters_[i].tick(dry[ch], ch);
            if (!reverb_) continue;
            float input = dry[ch];
            for (auto &filter : tone_) input = filter.tick(input, ch);
            auto &pre = predelay_[ch];
            if (use_predelay_) {
                const float delayed = pre.front();
                pre.push(input);
                input = delayed;
            }
            auto &er = reflections_[ch];
            float reflected = 0;
            for (const size_t tap : taps_[ch]) reflected += er.tap(tap);
            er.push(input);
            float tail = 0;
            for (int i = 0; i < comb_count; ++i) {
                auto &delay = comb_[ch][i];
                const float delayed = delay.front();
                auto &state = damping_state_[ch][i];
                state = delayed * (1 - damping_) + state * damping_;
                delay.push(input + state * comb_feedback_[ch][i]);
                tail += delayed;
            }
            for (auto &delay : allpass_[ch]) {
                const float delayed = delay.front();
                delay.push(tail + diffusion_ * delayed);
                tail = delayed * (1 - diffusion_ * diffusion_) - diffusion_ * tail;
            }
            wet[ch] = early_ * reflected + wet_ * tail;
        }
        for (int ch = 0; ch < 2; ++ch) {
            const float mixed = reverb_ ? dry_ * dry[ch] +
                0.5f * ((1 + stereo_) * wet[ch] + (1 - stereo_) * wet[1 - ch]) : dry[ch];
            stereo[ch] = static_cast<int16_t>(softLimit(mixed));
        }
    }
}

} // namespace ntv
