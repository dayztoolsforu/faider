// Gate, compressor, de-esser, auto-level, bus compressor and limiter.

#include "Builtin.h"
#include "faider/modifiers/Builtins.h"

namespace faider::builtin {
namespace {

using namespace faider::dsp;

float peakOf(const float* x, uint32_t channels) {
    float most = 0.0f;
    for (uint32_t c = 0; c < channels; ++c) most = std::max(most, std::fabs(x[c]));
    return most;
}

// Soft-knee gain computer: dB of reduction (0 or less) for `over` dB above the threshold.
float kneeReduction(float over, float knee, float slope) {
    if (over >= knee * 0.5f) return slope * over;
    if (over > -knee * 0.5f) return slope * (over + knee * 0.5f) * (over + knee * 0.5f) / (2.0f * knee);
    return 0.0f;
}

// Opens over the threshold; closes under threshold less HYSTERESIS, and only after HOLD. RANGE: how
// far it closes (all the way down: silent). EXPANDER: 2:1 below the threshold instead of shutting.
class Gate : public Section<12> {
public:
    enum : uint32_t { Threshold, Range, Attack, Hold, Release, Hysteresis, Expand, KeyExternal, KeyHpf, KeyLpf, KeyListen, Open };
    static constexpr const char* kId = "dev.faider.gate";
    static constexpr const char* kName = "Gate";
    static constexpr bool kTakesKey = true;
    static constexpr float kSilent = -80.0f;
    static constexpr std::array<faider_param_info, 12> kParams{{
        param(Threshold, "Threshold", "dB", -80.0f, -8.0f, -50.0f),
        param(Range, "Range", "dB", kSilent, 0.0f, kSilent),
        param(Attack, "Attack", "ms", 0.1f, 50.0f, 1.0f),
        param(Hold, "Hold", "ms", 0.0f, 500.0f, 0.0f),
        param(Release, "Release", "ms", 10.0f, 4000.0f, 150.0f),
        param(Hysteresis, "Hysteresis", "dB", 0.0f, 20.0f, 0.0f),
        toggle(Expand, "Expander", false),
        toggle(KeyExternal, "Key from another channel", false),
        param(KeyHpf, "Key high-pass", "Hz", 20.0f, 2000.0f, 20.0f),
        param(KeyLpf, "Key low-pass", "Hz", 1000.0f, 20000.0f, 20000.0f),
        toggle(KeyListen, "Listen to the key", false),
        reading(Open, "Open", "", 0.0f, 1.0f, 1.0f),
    }};

    Gate(double rate, uint32_t, uint32_t) : Section(kParams), rate_(rate), side_(rate) {}
    void setKey(const float* const* key, uint32_t channels, uint32_t frames) { side_.setKey(key, channels, frames); }

    void reset() {
        env_ = 0.0f;
        gain_ = 1.0f;
        open_ = true;
        held_ = 0;
        side_.reset();
    }

    void process(float* const* ch, uint32_t channels, uint32_t frames) {
        side_.configure(flag(KeyExternal), value(KeyHpf), value(KeyLpf));
        const bool listen = flag(KeyListen), useKey = side_.shaping() || listen;
        const float threshold = dbToGain(value(Threshold));
        const float floor = value(Range) <= kSilent ? 0.0f : dbToGain(value(Range));
        const float close = dbToGain(value(Threshold) - value(Hysteresis));
        const int hold = static_cast<int>(value(Hold) * 0.001 * rate_);
        const bool expand = flag(Expand);
        const float fall = smoothing(rate_, 60.0), opening = smoothing(rate_, value(Attack)),
                    closing = smoothing(rate_, value(Release));

        float x[kMaxChannels], heard[kMaxChannels];
        for (uint32_t i = 0; i < frames; ++i) {
            for (uint32_t c = 0; c < channels; ++c) x[c] = ch[c][i];
            const float level = useKey ? side_.level(x, channels, i, heard) : peakOf(x, channels);
            env_ = level > env_ ? level : env_ + (level - env_) * fall;
            if (env_ > threshold || (open_ && env_ > close)) {
                open_ = true;
                held_ = hold;
            } else if (held_ > 0) {
                --held_;
            } else {
                open_ = false;
            }
            const float target = open_   ? 1.0f
                               : expand ? std::max(floor, std::min(1.0f, env_ / std::max(1.0e-9f, threshold)))
                                        : floor;
            gain_ += (target - gain_) * (target > gain_ ? opening : closing);
            if (target == 0.0f && gain_ < 1.0e-4f) gain_ = 0.0f;  // closed all the way: true silence
            for (uint32_t c = 0; c < channels; ++c) ch[c][i] = listen ? heard[c] : x[c] * gain_;
        }
        report(Open, gain_);
    }

private:
    double rate_;
    Sidechain side_;
    float env_ = 0.0f, gain_ = 1.0f;
    bool open_ = true;
    int held_ = 0;
};

// Soft knee, peak or average (RMS, 25 ms) detection, MIX for parallel compression, AUTO MAKE-UP
// (the gain lost at the line-up level, -18 dBFS, given back). RATIO all the way up: inf:1.
class Compressor : public Section<14> {
public:
    enum : uint32_t { Threshold, Ratio, Makeup, Attack, Release, Knee, Mix, AutoMakeup, PeakDetect,
                      KeyExternal, KeyHpf, KeyLpf, KeyListen, Reduction };
    static constexpr const char* kId = "dev.faider.compressor";
    static constexpr const char* kName = "Compressor";
    static constexpr bool kTakesKey = true;
    static constexpr float kRatioInf = 20.0f;
    static constexpr std::array<faider_param_info, 14> kParams{{
        param(Threshold, "Threshold", "dB", -40.0f, 0.0f, -20.0f),
        param(Ratio, "Ratio", ":1", 1.0f, kRatioInf, 3.0f),
        param(Makeup, "Makeup", "dB", 0.0f, 18.0f, 4.0f),
        param(Attack, "Attack", "ms", 0.1f, 100.0f, 5.0f),
        param(Release, "Release", "ms", 10.0f, 4000.0f, 120.0f),
        param(Knee, "Knee", "dB", 0.0f, 24.0f, 6.0f),
        param(Mix, "Mix", "%", 0.0f, 100.0f, 100.0f),
        toggle(AutoMakeup, "Automatic make-up", false),
        toggle(PeakDetect, "Peak detection", true),
        toggle(KeyExternal, "Key from another channel", false),
        param(KeyHpf, "Key high-pass", "Hz", 20.0f, 2000.0f, 20.0f),
        param(KeyLpf, "Key low-pass", "Hz", 1000.0f, 20000.0f, 20000.0f),
        toggle(KeyListen, "Listen to the key", false),
        reading(Reduction, "Gain reduction", "dB", -60.0f, 0.0f, 0.0f),
    }};

    Compressor(double rate, uint32_t, uint32_t) : Section(kParams), rate_(rate), side_(rate) {}
    void setKey(const float* const* key, uint32_t channels, uint32_t frames) { side_.setKey(key, channels, frames); }

    void reset() {
        env_ = rmsSq_ = 0.0f;
        side_.reset();
    }

    void process(float* const* ch, uint32_t channels, uint32_t frames) {
        side_.configure(flag(KeyExternal), value(KeyHpf), value(KeyLpf));
        const bool listen = flag(KeyListen), useKey = side_.shaping() || listen;
        const float threshold = value(Threshold), knee = value(Knee);
        const float slope = value(Ratio) >= kRatioInf ? -1.0f : 1.0f / value(Ratio) - 1.0f;
        const float makeup = flag(AutoMakeup) ? std::min(24.0f, -slope * std::max(0.0f, -18.0f - threshold)) : value(Makeup);
        const float mix = value(Mix) * 0.01f;
        const float attack = smoothing(rate_, value(Attack)), release = smoothing(rate_, value(Release));
        const bool peakDetect = flag(PeakDetect);
        const float rmsC = smoothing(rate_, 25.0);

        float most = 0.0f;
        float x[kMaxChannels], heard[kMaxChannels];
        for (uint32_t i = 0; i < frames; ++i) {
            for (uint32_t c = 0; c < channels; ++c) x[c] = ch[c][i];
            float level = useKey ? side_.level(x, channels, i, heard) : peakOf(x, channels);
            if (!peakDetect) {
                rmsSq_ += (level * level - rmsSq_) * rmsC;
                level = std::sqrt(rmsSq_);
            }
            env_ += (level - env_) * (level > env_ ? attack : release);
            const float reduction = kneeReduction(gainToDb(env_) - threshold, knee, slope);
            most = std::min(most, reduction);
            const float g = (1.0f - mix) + mix * dbToGain(reduction + makeup);
            for (uint32_t c = 0; c < channels; ++c) ch[c][i] = listen ? heard[c] : x[c] * g;
        }
        report(Reduction, std::max(-60.0f, most));
    }

private:
    double rate_;
    Sidechain side_;
    float env_ = 0.0f, rmsSq_ = 0.0f;
};

// The sibilance band (a band-pass at FREQUENCY) sets how far the highs alone come down: split with a
// Linkwitz-Riley crossover at 0.7 of the frequency, so the bands sum flat and the highs drop by the
// reduction shown (at most 12 dB).
class DeEsser : public Section<3> {
public:
    enum : uint32_t { Threshold, Frequency, Reduction };
    static constexpr const char* kId = "dev.faider.deesser";
    static constexpr const char* kName = "De-esser";
    static constexpr bool kTakesKey = false;
    static constexpr std::array<faider_param_info, 3> kParams{{
        param(Threshold, "Threshold", "dB", -50.0f, 0.0f, -30.0f),
        param(Frequency, "Frequency", "Hz", 3000.0f, 10000.0f, 6500.0f),
        reading(Reduction, "Reduction", "dB", -12.0f, 0.0f, 0.0f),
    }};

    DeEsser(double rate, uint32_t, uint32_t) : Section(kParams), rate_(rate) {}

    void reset() {
        env_ = 0.0f;
        for (auto* bank : {&band_, &low1_, &low2_, &high1_, &high2_})
            for (auto& f : *bank) f.reset();
    }

    void process(float* const* ch, uint32_t channels, uint32_t frames) {
        if (takeChanged()) {
            const double hz = std::min<double>(value(Frequency), rate_ * 0.45), split = hz * 0.7;
            for (auto& f : band_) f.set(design::bandPass(rate_, hz, 2.0));
            for (auto* bank : {&low1_, &low2_})
                for (auto& f : *bank) f.set(design::lowPass(rate_, split, 0.7071));
            for (auto* bank : {&high1_, &high2_})
                for (auto& f : *bank) f.set(design::highPass(rate_, split, 0.7071));
        }
        const float threshold = value(Threshold);
        const float attack = smoothing(rate_, 1.0), release = smoothing(rate_, 60.0);
        float most = 0.0f;
        for (uint32_t i = 0; i < frames; ++i) {
            float side = 0.0f;
            for (uint32_t c = 0; c < channels; ++c) side = std::max(side, std::fabs(band_[c].process(ch[c][i])));
            env_ += (side - env_) * (side > env_ ? attack : release);
            const float over = gainToDb(env_) - threshold;
            const float reduction = over > 0.0f ? std::max(-12.0f, -over * 0.7f) : 0.0f;
            most = std::min(most, reduction);
            const float keep = dbToGain(reduction);
            for (uint32_t c = 0; c < channels; ++c) {
                const float x = ch[c][i];
                const float lows = low2_[c].process(low1_[c].process(x));
                const float highs = high2_[c].process(high1_[c].process(x));
                ch[c][i] = lows + highs * keep;
            }
        }
        report(Reduction, most);
    }

private:
    double rate_;
    float env_ = 0.0f;
    std::array<Biquad, kMaxChannels> band_, low1_, low2_, high1_, high2_;
};

// A slow gain riding the voice toward TARGET (RMS), at most RANGE either way, held through pauses
// (the voice counts as there within 25 dB of the target over the last 50 ms) so it never pumps up
// room noise. Glides over about 3 s, ramped across each block.
class AutoLevel : public Section<3> {
public:
    enum : uint32_t { Target, Range, Gain };
    static constexpr const char* kId = "dev.faider.autolevel";
    static constexpr const char* kName = "Auto-level";
    static constexpr bool kTakesKey = false;
    static constexpr std::array<faider_param_info, 3> kParams{{
        param(Target, "Target", "dB", -30.0f, -10.0f, -18.0f),
        param(Range, "Range", "dB", 0.0f, 24.0f, 12.0f),
        reading(Gain, "Gain", "dB", -24.0f, 24.0f, 0.0f),
    }};

    AutoLevel(double rate, uint32_t, uint32_t) : Section(kParams), rate_(rate) {}

    void reset() { env_ = fast_ = gainDb_ = 0.0f; }

    void process(float* const* ch, uint32_t channels, uint32_t frames) {
        const float target = value(Target), range = value(Range);
        const float present = dbToGain(target - 25.0f) * dbToGain(target - 25.0f);
        const float from = dbToGain(gainDb_);
        if (fast_ > present)
            gainDb_ += (std::clamp(target - gainToDb(std::sqrt(env_)), -range, range) - gainDb_) *
                       static_cast<float>(1.0 - std::exp(-static_cast<double>(frames) / (3.0 * rate_)));
        gainDb_ = std::clamp(gainDb_, -range, range);
        const float to = dbToGain(gainDb_);
        const float average = smoothing(rate_, 1500.0), quick = smoothing(rate_, 50.0);

        for (uint32_t i = 0; i < frames; ++i) {
            float power = 0.0f;
            for (uint32_t c = 0; c < channels; ++c) power += ch[c][i] * ch[c][i];
            power /= static_cast<float>(channels);
            fast_ += (power - fast_) * quick;
            if (fast_ > present) env_ = env_ > 0.0f ? env_ + (power - env_) * average : fast_;
            const float g = from + (to - from) * static_cast<float>(i) / static_cast<float>(frames);
            for (uint32_t c = 0; c < channels; ++c) ch[c][i] *= g;
        }
        report(Gain, gainDb_);
    }

private:
    double rate_;
    float env_ = 0.0f, fast_ = 0.0f, gainDb_ = 0.0f;
};

// The classic console bus compressor: stepped ratio, attack and release (AUTO: a fast envelope for
// peaks and a slow one that builds under sustained squeeze, the deeper applied), 6 dB soft knee,
// stereo-linked.
class BusCompressor : public Section<7> {
public:
    enum : uint32_t { Threshold, Ratio, Attack, Release, Makeup, Mix, Reduction };
    static constexpr const char* kId = "dev.faider.buscomp";
    static constexpr const char* kName = "Bus compressor";
    static constexpr bool kTakesKey = false;
    static constexpr std::array<faider_param_info, 7> kParams{{
        param(Threshold, "Threshold", "dB", -40.0f, 0.0f, -10.0f),
        choice(Ratio, "Ratio", 2.0f, 1.0f),
        choice(Attack, "Attack", 5.0f, 4.0f),
        choice(Release, "Release", 4.0f, 4.0f),
        param(Makeup, "Makeup", "dB", 0.0f, 20.0f, 0.0f),
        param(Mix, "Mix", "%", 0.0f, 100.0f, 100.0f),
        reading(Reduction, "Gain reduction", "dB", -60.0f, 0.0f, 0.0f),
    }};

    static const char* choiceText(uint32_t id, int v) {
        static const char* ratios[] = {"2:1", "4:1", "10:1"};
        static const char* attacks[] = {"0.1 ms", "0.3 ms", "1 ms", "3 ms", "10 ms", "30 ms"};
        static const char* releases[] = {"0.1 s", "0.3 s", "0.6 s", "1.2 s", "Auto"};
        if (id == Ratio && v >= 0 && v < 3) return ratios[v];
        if (id == Attack && v >= 0 && v < 6) return attacks[v];
        if (id == Release && v >= 0 && v < 5) return releases[v];
        return nullptr;
    }

    BusCompressor(double rate, uint32_t, uint32_t) : Section(kParams), rate_(rate) {}

    void reset() { fast_ = slow_ = 0.0f; }

    void process(float* const* ch, uint32_t channels, uint32_t frames) {
        static constexpr float ratios[] = {2.0f, 4.0f, 10.0f};
        static constexpr float attacks[] = {0.1f, 0.3f, 1.0f, 3.0f, 10.0f, 30.0f};
        static constexpr float releases[] = {100.0f, 300.0f, 600.0f, 1200.0f};
        const float slope = 1.0f / ratios[std::clamp(step(Ratio), 0, 2)] - 1.0f;
        const float attack = smoothing(rate_, attacks[std::clamp(step(Attack), 0, 5)]);
        const int releaseIndex = std::clamp(step(Release), 0, 4);
        const bool autoRelease = releaseIndex == 4;
        const float release = smoothing(rate_, autoRelease ? 100.0f : releases[releaseIndex]);
        const float slowAttack = smoothing(rate_, 300.0), slowRelease = smoothing(rate_, 1200.0);
        const float threshold = value(Threshold), makeup = value(Makeup), mix = value(Mix) * 0.01f;

        float most = 0.0f;
        float x[kMaxChannels];
        for (uint32_t i = 0; i < frames; ++i) {
            for (uint32_t c = 0; c < channels; ++c) x[c] = ch[c][i];
            const float target = kneeReduction(gainToDb(peakOf(x, channels)) - threshold, 6.0f, slope);
            fast_ += (target - fast_) * (target < fast_ ? attack : release);
            if (autoRelease) slow_ += (target - slow_) * (target < slow_ ? slowAttack : slowRelease);
            const float reduction = autoRelease ? std::min(fast_, slow_) : fast_;
            most = std::min(most, reduction);
            const float g = (1.0f - mix) + mix * dbToGain(reduction + makeup);
            for (uint32_t c = 0; c < channels; ++c) ch[c][i] = x[c] * g;
        }
        report(Reduction, std::max(-60.0f, most));
    }

private:
    double rate_;
    float fast_ = 0.0f, slow_ = 0.0f;
};

// Instant attack, so nothing passes the ceiling; RELEASE lets go.
class Limiter : public Section<3> {
public:
    enum : uint32_t { Ceiling, Release, Reduction };
    static constexpr const char* kId = "dev.faider.limiter";
    static constexpr const char* kName = "Limiter";
    static constexpr bool kTakesKey = false;
    static constexpr std::array<faider_param_info, 3> kParams{{
        param(Ceiling, "Ceiling", "dB", -12.0f, 0.0f, -1.0f),
        param(Release, "Release", "ms", 5.0f, 1000.0f, 80.0f),
        reading(Reduction, "Reduction", "dB", -60.0f, 0.0f, 0.0f),
    }};

    Limiter(double rate, uint32_t, uint32_t) : Section(kParams), rate_(rate) {}

    void reset() { gain_ = 1.0f; }

    void process(float* const* ch, uint32_t channels, uint32_t frames) {
        const float ceiling = dbToGain(value(Ceiling)), release = smoothing(rate_, value(Release));
        float most = 0.0f;
        float x[kMaxChannels];
        for (uint32_t i = 0; i < frames; ++i) {
            for (uint32_t c = 0; c < channels; ++c) x[c] = ch[c][i];
            const float level = peakOf(x, channels);
            gain_ += (1.0f - gain_) * release;
            if (level * gain_ > ceiling) gain_ = ceiling / level;
            most = std::min(most, gainToDb(gain_));
            for (uint32_t c = 0; c < channels; ++c) ch[c][i] = x[c] * gain_;
        }
        report(Reduction, std::max(-60.0f, most));
    }

private:
    double rate_;
    float gain_ = 1.0f;
};

}  // namespace

const faider_modifier_descriptor* gate() { return describe<Gate>(); }
const faider_modifier_descriptor* compressor() { return describe<Compressor>(); }
const faider_modifier_descriptor* deEsser() { return describe<DeEsser>(); }
const faider_modifier_descriptor* autoLevel() { return describe<AutoLevel>(); }
const faider_modifier_descriptor* busCompressor() { return describe<BusCompressor>(); }
const faider_modifier_descriptor* limiter() { return describe<Limiter>(); }

}  // namespace faider::builtin
