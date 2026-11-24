// Noise reduction: RNNoise (a neural network trained on speech and noise, 48 kHz only) or the
// spectral reducer (steady noise: fans, hum, hiss). Ported from the old Faider's NeuralNoise and
// NoiseReducer, for any channel count.

#include "Builtin.h"
#include "Fft.h"
#include "faider/modifiers/Builtins.h"

#include <rnnoise.h>

#include <complex>
#include <cstring>
#include <vector>

namespace faider::builtin {
namespace {

using namespace faider::dsp;

// DEPTH: what RNNoise took out is mixed back in at that level (-40 dB: RNNoise in full). Latency:
// one frame gathering the input, two inside RNNoise.
class Neural {
public:
    static constexpr uint32_t kFrame = 480;
    static constexpr uint32_t kLatency = 3 * kFrame;

    explicit Neural(uint32_t channels) : channels_(channels) {
        for (uint32_t c = 0; c < channels_; ++c) {
            states_[c] = rnnoise_create(nullptr);
            if (!states_[c]) throw std::bad_alloc();
        }
    }
    ~Neural() {
        for (uint32_t c = 0; c < channels_; ++c) rnnoise_destroy(states_[c]);
    }
    Neural(const Neural&) = delete;
    Neural& operator=(const Neural&) = delete;

    void reset() {
        for (uint32_t c = 0; c < channels_; ++c) {
            rnnoise_init(states_[c], nullptr);
            in_[c].fill(0.0f);
            out_[c].fill(0.0f);
            dry_[c][0].fill(0.0f);
            dry_[c][1].fill(0.0f);
        }
        pos_ = 0;
        voice_ = 0.0f;
    }

    void process(float* const* ch, uint32_t frames, float depthDb) {
        for (uint32_t i = 0; i < frames; ++i) {
            for (uint32_t c = 0; c < channels_; ++c) {
                in_[c][pos_] = ch[c][i];
                ch[c][i] = out_[c][pos_];
            }
            if (++pos_ == kFrame) {
                pos_ = 0;
                runFrame(dbToGain(depthDb));
            }
        }
    }

    float voice() const { return voice_; }

private:
    void runFrame(float floor) {
        std::array<float, kFrame> scaled, denoised;
        for (uint32_t c = 0; c < channels_; ++c) {
            // RNNoise works in 16-bit sample units; its output is the input of two frames ago.
            for (uint32_t i = 0; i < kFrame; ++i) scaled[i] = in_[c][i] * 32768.0f;
            const float vad = rnnoise_process_frame(states_[c], denoised.data(), scaled.data());
            if (c == 0) voice_ = vad;
            for (uint32_t i = 0; i < kFrame; ++i) {
                const float d = denoised[i] * (1.0f / 32768.0f);
                out_[c][i] = d + floor * (dry_[c][0][i] - d);
            }
            dry_[c][0] = dry_[c][1];
            dry_[c][1] = in_[c];
        }
    }

    uint32_t channels_;
    std::array<DenoiseState*, kMaxChannels> states_{};
    std::array<std::array<float, kFrame>, kMaxChannels> in_{}, out_{};
    std::array<std::array<std::array<float, kFrame>, 2>, kMaxChannels> dry_{};
    uint32_t pos_ = 0;
    float voice_ = 0.0f;
};

// Short-time spectra (512-point frames, half overlapped, sqrt-Hann in and out): each frequency's
// noise floor follows its quietest level (creeping up about 1.7 dB a second, so speech doesn't
// count as noise); each frequency is turned down by how far it sits above that floor, never further
// than DEPTH. The gains follow all channels' summed power, so the image holds. Latency: one frame.
class Spectral {
public:
    static constexpr uint32_t kOrder = 9, kSize = 1u << kOrder, kHop = kSize / 2, kBins = kSize / 2 + 1;
    static constexpr uint32_t kLatency = kSize;

    Spectral(double rate, uint32_t channels)
        : rate_(rate), channels_(channels), fft_(kOrder), spectra_(channels, std::vector<std::complex<float>>(kSize)) {
        for (uint32_t i = 0; i < kSize; ++i)
            window_[i] = static_cast<float>(std::sqrt(0.5 * (1.0 - std::cos(2.0 * kPi * i / kSize))));
        reset();
    }

    void reset() {
        for (uint32_t c = 0; c < kMaxChannels; ++c) {
            input_[c].fill(0.0f);
            output_[c].fill(0.0f);
        }
        noise_.fill(0.0f);
        smoothed_.fill(0.0f);
        gains_.fill(1.0f);
        pos_ = since_ = learnt_ = 0;
    }

    void process(float* const* ch, uint32_t frames, float depthDb) {
        for (uint32_t i = 0; i < frames; ++i) {
            for (uint32_t c = 0; c < channels_; ++c) {
                input_[c][pos_] = ch[c][i];
                ch[c][i] = output_[c][pos_];
                output_[c][pos_] = 0.0f;
            }
            pos_ = (pos_ + 1) % kSize;
            if (++since_ >= kHop) {
                since_ = 0;
                frame(dbToGain(depthDb));
            }
        }
    }

private:
    void frame(float floor) {
        for (uint32_t c = 0; c < channels_; ++c) {
            auto& s = spectra_[c];
            for (uint32_t i = 0; i < kSize; ++i) s[i] = {input_[c][(pos_ + i) % kSize] * window_[i], 0.0f};
            fft_.forward(s.data());
        }
        const float rise = 1.0f + 0.4f * static_cast<float>(kHop / rate_);
        for (uint32_t b = 0; b < kBins; ++b) {
            float power = 0.0f;
            for (uint32_t c = 0; c < channels_; ++c) power += std::norm(spectra_[c][b]);
            float& level = smoothed_[b];
            level = learnt_ == 0 ? power : level + (power - level) * 0.35f;
            float& n = noise_[b];
            n = learnt_ == 0 ? level : std::min(level, n * rise);
            // Wiener-style: keep what stands above the noise (its quietest moments times 3); cut at
            // most to the floor. Opens quickly, closes gently (less "musical noise").
            const float wanted = level > 0.0f ? std::clamp(1.0f - 2.0f * 3.0f * n / level, floor, 1.0f) : floor;
            float& g = gains_[b];
            g += (wanted - g) * (wanted > g ? 0.7f : 0.25f);
            for (uint32_t c = 0; c < channels_; ++c) {
                spectra_[c][b] *= g;
                if (b != 0 && b != kSize / 2) spectra_[c][kSize - b] *= g;
            }
        }
        ++learnt_;
        for (uint32_t c = 0; c < channels_; ++c) {
            auto& s = spectra_[c];
            fft_.inverse(s.data());
            for (uint32_t i = 0; i < kSize; ++i) output_[c][(pos_ + i) % kSize] += s[i].real() * window_[i];
        }
    }

    double rate_;
    uint32_t channels_;
    Fft fft_;
    std::vector<std::vector<std::complex<float>>> spectra_;
    std::array<float, kSize> window_{};
    std::array<std::array<float, kSize>, kMaxChannels> input_{}, output_{};
    std::array<float, kBins> noise_{}, smoothed_{}, gains_{};
    uint32_t pos_ = 0, since_ = 0, learnt_ = 0;
};

// TYPE: NEURAL (at 48 kHz; at other rates the spectral reducer runs) or SPECTRAL. Whichever runs
// is cleared when it comes in, so nothing stale plays out. VOICE: RNNoise's estimate that the last
// frame held a voice (-1 while the spectral reducer runs).
class Denoise : public Section<3> {
public:
    enum : uint32_t { Depth, Type, Voice };
    static constexpr const char* kId = "dev.faider.denoise";
    static constexpr const char* kName = "Noise reduction";
    static constexpr bool kTakesKey = false;
    static constexpr std::array<faider_param_info, 3> kParams{{
        param(Depth, "Depth", "dB", -40.0f, -3.0f, -18.0f),
        choice(Type, "Type", 1.0f, 0.0f),
        reading(Voice, "Voice", "", -1.0f, 1.0f, 0.0f),
    }};
    static const char* choiceText(uint32_t id, int v) {
        return id == Type ? (v == 0 ? "Neural" : v == 1 ? "Spectral" : nullptr) : nullptr;
    }

    Denoise(double rate, uint32_t, uint32_t channels)
        : Section(kParams), rate_(rate), neural_(channels), spectral_(rate, channels) {}

    uint32_t latency() const { return neuralWanted() ? Neural::kLatency : Spectral::kLatency; }

    void reset() {
        neural_.reset();
        spectral_.reset();
    }

    void process(float* const* ch, uint32_t, uint32_t frames) {
        const bool neural = neuralWanted();
        if (neural != running_) {
            if (neural) neural_.reset();
            else spectral_.reset();
            running_ = neural;
        }
        if (neural) {
            neural_.process(ch, frames, value(Depth));
            report(Voice, neural_.voice());
        } else {
            spectral_.process(ch, frames, value(Depth));
            report(Voice, -1.0f);
        }
    }

private:
    bool neuralWanted() const { return step(Type) == 0 && std::fabs(rate_ - 48000.0) < 1.0; }

    double rate_;
    Neural neural_;
    Spectral spectral_;
    bool running_ = true;
};

}  // namespace

const faider_modifier_descriptor* denoise() { return describe<Denoise>(); }

}  // namespace faider::builtin
