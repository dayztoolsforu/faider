// Trim and Filters: the start of a strip.

#include "Builtin.h"
#include "faider/modifiers/Builtins.h"

#include <vector>

namespace faider::builtin {
namespace {

using namespace faider::dsp;

// TRIM (ramped across the block so turning it doesn't click), POLARITY, a DELAY (asked for, to line
// up with video, so not reported as latency), and on a stereo channel the stereo module's input:
// each side's polarity, M/S decoding and a mono source (STEREO, L, R, L+R).
class Trim : public Section<7> {
public:
    enum : uint32_t { Gain, Polarity, Delay, PolarityL, PolarityR, MsDecode, StereoSource };
    static constexpr const char* kId = "dev.faider.trim";
    static constexpr const char* kName = "Trim";
    static constexpr bool kTakesKey = false;
    static constexpr float kMaxDelayMs = 500.0f;
    static constexpr std::array<faider_param_info, 7> kParams{{
        param(Gain, "Trim", "dB", -24.0f, 24.0f, 0.0f),
        toggle(Polarity, "Polarity invert", false),
        param(Delay, "Delay", "ms", 0.0f, kMaxDelayMs, 0.0f),
        toggle(PolarityL, "Polarity left", false),
        toggle(PolarityR, "Polarity right", false),
        toggle(MsDecode, "M/S decode", false),
        choice(StereoSource, "Stereo source", 3.0f, 0.0f),
    }};

    Trim(double rate, uint32_t, uint32_t channels)
        : Section(kParams), rate_(rate), length_(static_cast<uint32_t>(rate * kMaxDelayMs * 0.001) + 1),
          line_(static_cast<size_t>(channels) * length_, 0.0f) {}

    void reset() {
        std::fill(line_.begin(), line_.end(), 0.0f);
        pos_ = 0;
    }

    void process(float* const* ch, uint32_t channels, uint32_t frames) {
        const float to = dbToGain(value(Gain)) * (flag(Polarity) ? -1.0f : 1.0f);
        if (to != gain_ || to != 1.0f) {
            for (uint32_t c = 0; c < channels; ++c)
                for (uint32_t i = 0; i < frames; ++i)
                    ch[c][i] *= gain_ + (to - gain_) * static_cast<float>(i) / static_cast<float>(frames);
            gain_ = to;
        }

        if (channels == 2) {
            const bool flipL = flag(PolarityL), flipR = flag(PolarityR), ms = flag(MsDecode);
            const int source = step(StereoSource);
            if (flipL || flipR || ms || source != 0)
                for (uint32_t i = 0; i < frames; ++i) {
                    float a = flipL ? -ch[0][i] : ch[0][i], b = flipR ? -ch[1][i] : ch[1][i];
                    if (ms) {
                        const float m = a, s = b;
                        a = (m + s) * 0.7071f;
                        b = (m - s) * 0.7071f;
                    }
                    if (source == 1) b = a;
                    else if (source == 2) a = b;
                    else if (source == 3) a = b = 0.5f * (a + b);
                    ch[0][i] = a;
                    ch[1][i] = b;
                }
        }

        // The line is kept filled at 0 delay too, so turning DELAY up never plays old sound.
        const uint32_t delay = std::min(length_ - 1, static_cast<uint32_t>(value(Delay) * 0.001 * rate_));
        for (uint32_t i = 0; i < frames; ++i) {
            const uint32_t read = (pos_ + length_ - delay) % length_;
            for (uint32_t c = 0; c < channels; ++c) {
                float* line = line_.data() + static_cast<size_t>(c) * length_;
                line[pos_] = ch[c][i];
                ch[c][i] = line[read];
            }
            pos_ = (pos_ + 1) % length_;
        }
    }

private:
    double rate_;
    uint32_t length_;
    std::vector<float> line_;
    uint32_t pos_ = 0;
    float gain_ = 1.0f;
};

// HPF (12 dB/oct, 24 with STEEP, CLASSIC: 18 as a British console's) and LPF.
class Filters : public Section<6> {
public:
    enum : uint32_t { HpfOn, Hpf, HpfSteep, Classic, LpfOn, Lpf };
    static constexpr const char* kId = "dev.faider.filters";
    static constexpr const char* kName = "Filters";
    static constexpr bool kTakesKey = false;
    static constexpr std::array<faider_param_info, 6> kParams{{
        toggle(HpfOn, "HPF", true),
        param(Hpf, "HPF frequency", "Hz", 20.0f, 350.0f, 80.0f),
        toggle(HpfSteep, "HPF 24 dB/oct", false),
        toggle(Classic, "Classic curve", false),
        toggle(LpfOn, "LPF", false),
        param(Lpf, "LPF frequency", "Hz", 1000.0f, 20000.0f, 20000.0f),
    }};

    Filters(double rate, uint32_t, uint32_t) : Section(kParams), rate_(rate) {}

    void reset() {
        for (auto* bank : {&hp1_, &hp2_, &lp_})
            for (auto& f : *bank) f.reset();
    }

    void process(float* const* ch, uint32_t channels, uint32_t frames) {
        if (takeChanged()) update();
        const bool hpf = flag(HpfOn), lpf = flag(LpfOn);
        for (uint32_t c = 0; c < channels; ++c)
            for (uint32_t i = 0; i < frames; ++i) {
                float x = ch[c][i];
                if (hpf) {
                    x = hp1_[c].process(x);
                    if (second_) x = hp2_[c].process(x);
                }
                if (lpf) x = lp_[c].process(x);
                ch[c][i] = x;
            }
    }

private:
    void update() {
        const double hz = value(Hpf);
        const bool classic = flag(Classic);
        const bool second = classic || flag(HpfSteep);
        if (classic) {
            for (auto& f : hp1_) f.set(design::highPass(rate_, hz, 1.0));
            for (auto& f : hp2_) f.set(design::highPass1(rate_, hz));
        } else {
            for (auto& f : hp1_) f.set(design::highPass(rate_, hz, second ? 0.5412 : 0.7071));
            for (auto& f : hp2_) f.set(design::highPass(rate_, hz, 1.3066));
        }
        if (second && !second_)
            for (auto& f : hp2_) f.reset();
        second_ = second;
        for (auto& f : lp_) f.set(design::lowPass(rate_, std::min<double>(value(Lpf), rate_ * 0.45), 0.7071));
    }

    double rate_;
    bool second_ = false;
    std::array<Biquad, kMaxChannels> hp1_, hp2_, lp_;
};

}  // namespace

const faider_modifier_descriptor* trim() { return describe<Trim>(); }
const faider_modifier_descriptor* filters() { return describe<Filters>(); }

}  // namespace faider::builtin
