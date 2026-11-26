#pragma once

// Loudness as EBU R128 / ITU-R BS.1770-4 measures it, in LUFS: K-weighted (a high shelf for the
// head, then a high-pass), summed over channels (surround's rear pair weighted 1.41, LFE left
// out), in 100 ms steps:
//   momentary  the last 400 ms
//   short-term the last 3 s
//   integrated since the start or the last reset, gated: blocks of 400 ms (every 100 ms) under
//              -70 LUFS are left out, then those more than 10 LU under the mean of the rest.
// Audio thread: process(). Any thread: the readings and requestReset().

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace faider::engine {

class Loudness {
public:
    static constexpr float kSilence = -120.0f;  // what's read before there's anything to measure

    Loudness(double sampleRate, uint32_t channels);

    void process(const float* const* channels, uint32_t frames) noexcept;

    float momentary() const { return momentary_.load(std::memory_order_relaxed); }
    float shortTerm() const { return shortTerm_.load(std::memory_order_relaxed); }
    float integrated() const { return integrated_.load(std::memory_order_relaxed); }
    // The integrated reading starts again (at the audio thread's next block).
    void requestReset() { reset_.store(true, std::memory_order_relaxed); }

private:
    struct Biquad {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        double z1 = 0, z2 = 0;
        double run(double x) noexcept {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };
    static constexpr int kBins = 800;          // gating blocks by loudness: -70..+10 LUFS in 0.1 LU steps
    static constexpr float kBinFloor = -70.0f;

    void endStep() noexcept;
    void computeIntegrated() noexcept;

    uint32_t channels_;
    uint32_t stepLength_;                       // frames in 100 ms
    std::vector<Biquad> shelf_, highPass_;
    std::vector<double> weight_;
    double stepSum_ = 0.0;
    uint32_t stepFrames_ = 0;
    std::array<double, 30> steps_{};            // the last 3 s of 100 ms mean squares
    uint32_t stepsDone_ = 0;
    std::array<uint32_t, kBins> binCount_{};
    std::array<double, kBins> binEnergy_{};
    std::atomic<float> momentary_{kSilence}, shortTerm_{kSilence}, integrated_{kSilence};
    std::atomic<bool> reset_{false};
};

}  // namespace faider::engine
