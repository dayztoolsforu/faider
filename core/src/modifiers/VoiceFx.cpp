// Voice effects: robot (ring modulation), echo, radio (a small speaker) and pitch.

#include "Builtin.h"
#include "faider/modifiers/Builtins.h"

#include <vector>

namespace faider::builtin {
namespace {

using namespace faider::dsp;

class Robot : public Section<1> {
public:
    enum : uint32_t { Frequency };
    static constexpr const char* kId = "dev.faider.robot";
    static constexpr const char* kName = "Robot";
    static constexpr bool kTakesKey = false;
    static constexpr std::array<faider_param_info, 1> kParams{{
        param(Frequency, "Frequency", "Hz", 20.0f, 200.0f, 60.0f),
    }};

    Robot(double rate, uint32_t, uint32_t) : Section(kParams), rate_(rate) {}
    void reset() { phase_ = 0.0; }

    void process(float* const* ch, uint32_t channels, uint32_t frames) {
        const double advance = 2.0 * kPi * value(Frequency) / rate_;
        for (uint32_t i = 0; i < frames; ++i) {
            const float m = static_cast<float>(std::sin(phase_)) * 1.4f;
            phase_ = std::fmod(phase_ + advance, 2.0 * kPi);
            for (uint32_t c = 0; c < channels; ++c) ch[c][i] *= m;
        }
    }

private:
    double rate_;
    double phase_ = 0.0;
};

class Echo : public Section<3> {
public:
    enum : uint32_t { Time, Feedback, Mix };
    static constexpr const char* kId = "dev.faider.echo";
    static constexpr const char* kName = "Echo";
    static constexpr bool kTakesKey = false;
    static constexpr std::array<faider_param_info, 3> kParams{{
        param(Time, "Time", "ms", 50.0f, 1000.0f, 300.0f),
        param(Feedback, "Feedback", "%", 0.0f, 90.0f, 40.0f),
        param(Mix, "Mix", "%", 0.0f, 100.0f, 35.0f),
    }};

    Echo(double rate, uint32_t, uint32_t channels)
        : Section(kParams), rate_(rate), length_(static_cast<uint32_t>(rate * 1.05) + 1),
          line_(static_cast<size_t>(channels) * length_, 0.0f) {}

    void reset() {
        std::fill(line_.begin(), line_.end(), 0.0f);
        pos_ = 0;
    }

    void process(float* const* ch, uint32_t channels, uint32_t frames) {
        const uint32_t delay = std::clamp(static_cast<uint32_t>(value(Time) * 0.001 * rate_), 1u, length_ - 1);
        const float feedback = value(Feedback) * 0.01f, mix = value(Mix) * 0.01f;
        for (uint32_t i = 0; i < frames; ++i) {
            const uint32_t read = (pos_ + length_ - delay) % length_;
            for (uint32_t c = 0; c < channels; ++c) {
                float* line = line_.data() + static_cast<size_t>(c) * length_;
                const float delayed = line[read];
                line[pos_] = ch[c][i] + delayed * feedback;
                ch[c][i] += delayed * mix;
            }
            pos_ = (pos_ + 1) % length_;
        }
    }

private:
    double rate_;
    uint32_t length_;
    std::vector<float> line_;
    uint32_t pos_ = 0;
};

class Radio : public Section<1> {
public:
    enum : uint32_t { Drive };
    static constexpr const char* kId = "dev.faider.radio";
    static constexpr const char* kName = "Radio";
    static constexpr bool kTakesKey = false;
    static constexpr std::array<faider_param_info, 1> kParams{{
        param(Drive, "Drive", "dB", 0.0f, 24.0f, 8.0f),
    }};

    Radio(double rate, uint32_t, uint32_t) : Section(kParams) {
        for (auto& f : low_) f.set(design::highPass(rate, 300.0, 0.9));
        for (auto& f : high_) f.set(design::lowPass(rate, 3000.0, 0.9));
    }

    void reset() {
        for (auto* bank : {&low_, &high_})
            for (auto& f : *bank) f.reset();
    }

    void process(float* const* ch, uint32_t channels, uint32_t frames) {
        const float drive = dbToGain(value(Drive));
        const float norm = std::tanh(std::max(1.0f, drive) * 0.5f);
        for (uint32_t c = 0; c < channels; ++c)
            for (uint32_t i = 0; i < frames; ++i)
                ch[c][i] = std::tanh(high_[c].process(low_[c].process(ch[c][i])) * drive) / norm;
    }

private:
    std::array<Biquad, kMaxChannels> low_, high_;
};

// Two read heads sweep through a short delay at the pitch ratio, each faded in and out over the
// window and half a window apart, so the joins don't click.
class Pitch : public Section<1> {
public:
    enum : uint32_t { Semitones };
    static constexpr const char* kId = "dev.faider.pitch";
    static constexpr const char* kName = "Pitch";
    static constexpr bool kTakesKey = false;
    static constexpr std::array<faider_param_info, 1> kParams{{
        param(Semitones, "Pitch", "st", -12.0f, 12.0f, -4.0f),
    }};

    Pitch(double rate, uint32_t, uint32_t channels)
        : Section(kParams), length_(std::max(2u, static_cast<uint32_t>(rate * 0.2))),
          line_(static_cast<size_t>(channels) * length_, 0.0f) {}

    void reset() {
        std::fill(line_.begin(), line_.end(), 0.0f);
        pos_ = 0;
        tap_ = 0.0;
    }

    void process(float* const* ch, uint32_t channels, uint32_t frames) {
        const double length = length_;
        const double ratio = std::pow(2.0, value(Semitones) / 12.0);
        for (uint32_t i = 0; i < frames; ++i) {
            tap_ = std::fmod(tap_ + (1.0 - ratio) + length, length);
            float out[kMaxChannels]{};
            for (uint32_t c = 0; c < channels; ++c) line_[static_cast<size_t>(c) * length_ + pos_] = ch[c][i];
            for (int head = 0; head < 2; ++head) {
                const double d = std::fmod(tap_ + head * length * 0.5, length);
                const float fade = static_cast<float>(std::sin(kPi * d / length));
                const double read = std::fmod(pos_ - d + length, length);
                const uint32_t r0 = static_cast<uint32_t>(read) % length_, r1 = (r0 + 1) % length_;
                const float f = static_cast<float>(read - std::floor(read));
                for (uint32_t c = 0; c < channels; ++c) {
                    const float* line = line_.data() + static_cast<size_t>(c) * length_;
                    out[c] += fade * fade * (line[r0] * (1.0f - f) + line[r1] * f);
                }
            }
            pos_ = (pos_ + 1) % length_;
            for (uint32_t c = 0; c < channels; ++c) ch[c][i] = out[c];
        }
    }

private:
    uint32_t length_;
    std::vector<float> line_;
    uint32_t pos_ = 0;
    double tap_ = 0.0;
};

}  // namespace

const faider_modifier_descriptor* robot() { return describe<Robot>(); }
const faider_modifier_descriptor* echo() { return describe<Echo>(); }
const faider_modifier_descriptor* radio() { return describe<Radio>(); }
const faider_modifier_descriptor* pitch() { return describe<Pitch>(); }

}  // namespace faider::builtin
