// Width: a stereo pair's side (L - R) turned down or up against its middle (L + R). 0%: mono;
// 100%: as it is; 200%: twice as wide. On a mono strip it does nothing; with more than two channels,
// the first two are the pair. Moves are smoothed across a block, so they don't click.

#include "Builtin.h"
#include "faider/modifiers/Builtins.h"

namespace faider::builtin {
namespace {

class Width : public Section<1> {
public:
    enum : uint32_t { Amount };
    static constexpr const char* kId = "dev.faider.width";
    static constexpr const char* kName = "Width";
    static constexpr bool kTakesKey = false;
    static constexpr std::array<faider_param_info, 1> kParams{{
        param(Amount, "Width", "%", 0.0f, 200.0f, 100.0f),
    }};

    Width(double, uint32_t, uint32_t) : Section(kParams) {}
    void reset() { now_ = value(Amount) / 100.0f; }

    void process(float* const* ch, uint32_t channels, uint32_t frames) {
        const float target = value(Amount) / 100.0f;
        if (channels < 2 || frames == 0) {
            now_ = target;
            return;
        }
        const float step = (target - now_) / static_cast<float>(frames);
        for (uint32_t i = 0; i < frames; ++i) {
            now_ += step;
            const float mid = 0.5f * (ch[0][i] + ch[1][i]), side = 0.5f * (ch[0][i] - ch[1][i]) * now_;
            ch[0][i] = mid + side;
            ch[1][i] = mid - side;
        }
        now_ = target;
    }

private:
    float now_ = 1.0f;
};

}  // namespace

const faider_modifier_descriptor* width() { return describe<Width>(); }

}  // namespace faider::builtin
