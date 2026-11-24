// The four-band EQ: low shelf (or bell), two bells, high shelf (or bell). CLASSIC: a British
// console's curves (shelves with a little overshoot, the mid bell broad when gentle and narrowing
// as it's boosted).

#include "Builtin.h"
#include "faider/modifiers/Builtins.h"

namespace faider::builtin {
namespace {

using namespace faider::dsp;

class Eq : public Section<13> {
public:
    enum : uint32_t { LowGain, LowFreq, LowBell, MidGain, MidFreq, MidQ, Mid2Gain, Mid2Freq, Mid2Q,
                      HighGain, HighFreq, HighBell, Classic };
    static constexpr const char* kId = "dev.faider.eq";
    static constexpr const char* kName = "EQ";
    static constexpr bool kTakesKey = false;
    static constexpr std::array<faider_param_info, 13> kParams{{
        param(LowGain, "Low", "dB", -15.0f, 15.0f, 0.0f),
        param(LowFreq, "Low frequency", "Hz", 30.0f, 500.0f, 100.0f),
        toggle(LowBell, "Low as a bell", false),
        param(MidGain, "Mid", "dB", -15.0f, 15.0f, 0.0f),
        param(MidFreq, "Mid frequency", "Hz", 60.0f, 8000.0f, 1000.0f),
        param(MidQ, "Mid Q", "", 0.3f, 4.0f, 1.0f),
        param(Mid2Gain, "Mid 2", "dB", -15.0f, 15.0f, 0.0f),
        param(Mid2Freq, "Mid 2 frequency", "Hz", 300.0f, 21000.0f, 3000.0f),
        param(Mid2Q, "Mid 2 Q", "", 0.3f, 4.0f, 1.0f),
        param(HighGain, "High", "dB", -15.0f, 15.0f, 0.0f),
        param(HighFreq, "High frequency", "Hz", 1500.0f, 16000.0f, 10000.0f),
        toggle(HighBell, "High as a bell", false),
        toggle(Classic, "Classic curves", false),
    }};

    static constexpr double kShelfQ = 0.7, kClassicShelfQ = 1.1, kBellQ = 0.9;
    static double classicMidQ(float gainDb) { return gainDb >= 0.0f ? 0.7 + 0.13 * gainDb : 0.7 - 0.04 * gainDb; }

    Eq(double rate, uint32_t, uint32_t) : Section(kParams), rate_(rate) {}

    void reset() {
        for (auto* bank : {&low_, &mid_, &mid2_, &high_})
            for (auto& f : *bank) f.reset();
    }

    void process(float* const* ch, uint32_t channels, uint32_t frames) {
        if (takeChanged()) update();
        for (uint32_t c = 0; c < channels; ++c)
            for (uint32_t i = 0; i < frames; ++i)
                ch[c][i] = high_[c].process(mid2_[c].process(mid_[c].process(low_[c].process(ch[c][i]))));
    }

private:
    void update() {
        const double top = rate_ * 0.45;
        auto hz = [top](float f) { return std::min<double>(f, top); };
        const bool classic = flag(Classic);
        const double shelf = classic ? kClassicShelfQ : kShelfQ;
        const auto low = flag(LowBell) ? design::peak(rate_, hz(value(LowFreq)), kBellQ, value(LowGain))
                                       : design::lowShelf(rate_, hz(value(LowFreq)), shelf, value(LowGain));
        const auto mid = design::peak(rate_, hz(value(MidFreq)), classic ? classicMidQ(value(MidGain)) : value(MidQ),
                                      value(MidGain));
        const auto mid2 = design::peak(rate_, hz(value(Mid2Freq)), value(Mid2Q), value(Mid2Gain));
        const auto high = flag(HighBell) ? design::peak(rate_, hz(value(HighFreq)), kBellQ, value(HighGain))
                                         : design::highShelf(rate_, hz(value(HighFreq)), shelf, value(HighGain));
        for (auto& f : low_) f.set(low);
        for (auto& f : mid_) f.set(mid);
        for (auto& f : mid2_) f.set(mid2);
        for (auto& f : high_) f.set(high);
    }

    double rate_;
    std::array<Biquad, kMaxChannels> low_, mid_, mid2_, high_;
};

}  // namespace

const faider_modifier_descriptor* eq() { return describe<Eq>(); }

}  // namespace faider::builtin
