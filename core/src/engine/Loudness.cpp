#include "faider/engine/Loudness.h"

#include <algorithm>
#include <cmath>

namespace faider::engine {

namespace {

constexpr double kPi = 3.14159265358979323846;

double toLufs(double meanSquare) { return meanSquare > 1.0e-12 ? -0.691 + 10.0 * std::log10(meanSquare) : Loudness::kSilence; }

}  // namespace

Loudness::Loudness(double sampleRate, uint32_t channels)
    : channels_(channels), stepLength_(std::max<uint32_t>(1, static_cast<uint32_t>(std::lround(sampleRate * 0.1)))),
      shelf_(channels), highPass_(channels), weight_(channels, 1.0) {
    // BS.1770's two stages, for any rate (their analogue prototypes, bilinear transformed).
    {
        const double f0 = 1681.974450955533, gainDb = 3.999843853973347, q = 0.7071752369554196;
        const double k = std::tan(kPi * f0 / sampleRate);
        const double vh = std::pow(10.0, gainDb / 20.0), vb = std::pow(vh, 0.4996667741545416);
        const double a0 = 1.0 + k / q + k * k;
        Biquad b;
        b.b0 = (vh + vb * k / q + k * k) / a0;
        b.b1 = 2.0 * (k * k - vh) / a0;
        b.b2 = (vh - vb * k / q + k * k) / a0;
        b.a1 = 2.0 * (k * k - 1.0) / a0;
        b.a2 = (1.0 - k / q + k * k) / a0;
        for (auto& s : shelf_) s = b;
    }
    {
        const double f0 = 38.13547087602444, q = 0.5003270373238773;
        const double k = std::tan(kPi * f0 / sampleRate);
        const double a0 = 1.0 + k / q + k * k;
        Biquad b;
        b.b0 = 1.0;
        b.b1 = -2.0;
        b.b2 = 1.0;
        b.a1 = 2.0 * (k * k - 1.0) / a0;
        b.a2 = (1.0 - k / q + k * k) / a0;
        for (auto& s : highPass_) s = b;
    }
    // 5.1 (L R C LFE Ls Rs): no LFE, the rear pair at +1.5 dB.
    if (channels == 6) {
        weight_[3] = 0.0;
        weight_[4] = weight_[5] = 1.41;
    }
}

void Loudness::process(const float* const* channels, uint32_t frames) noexcept {
    if (reset_.exchange(false, std::memory_order_relaxed)) {
        binCount_.fill(0);
        binEnergy_.fill(0.0);
        integrated_.store(kSilence, std::memory_order_relaxed);
    }
    for (uint32_t i = 0; i < frames; ++i) {
        double e = 0.0;
        for (uint32_t c = 0; c < channels_; ++c) {
            const double k = highPass_[c].run(shelf_[c].run(static_cast<double>(channels[c][i])));
            e += weight_[c] * k * k;
        }
        stepSum_ += e;
        if (++stepFrames_ == stepLength_) endStep();
    }
}

void Loudness::endStep() noexcept {
    steps_[stepsDone_ % steps_.size()] = stepSum_ / static_cast<double>(stepFrames_);
    ++stepsDone_;
    stepSum_ = 0.0;
    stepFrames_ = 0;

    auto meanOfLast = [&](uint32_t n) {
        n = std::min<uint32_t>(n, std::min<uint32_t>(stepsDone_, static_cast<uint32_t>(steps_.size())));
        double sum = 0.0;
        for (uint32_t k = 0; k < n; ++k) sum += steps_[(stepsDone_ - 1 - k) % steps_.size()];
        return n ? sum / n : 0.0;
    };
    const double block = meanOfLast(4);
    momentary_.store(static_cast<float>(toLufs(block)), std::memory_order_relaxed);
    shortTerm_.store(static_cast<float>(toLufs(meanOfLast(30))), std::memory_order_relaxed);

    // A gating block (400 ms) ends every 100 ms once there have been four steps.
    if (stepsDone_ < 4) return;
    const double lufs = toLufs(block);
    if (lufs <= kBinFloor) return;  // the absolute gate
    const int bin = std::clamp(static_cast<int>((lufs - kBinFloor) * 10.0), 0, kBins - 1);
    ++binCount_[static_cast<size_t>(bin)];
    binEnergy_[static_cast<size_t>(bin)] += block;
    computeIntegrated();
}

void Loudness::computeIntegrated() noexcept {
    uint64_t count = 0;
    double energy = 0.0;
    for (int b = 0; b < kBins; ++b) {
        count += binCount_[static_cast<size_t>(b)];
        energy += binEnergy_[static_cast<size_t>(b)];
    }
    if (count == 0) return;
    const double relativeGate = toLufs(energy / static_cast<double>(count)) - 10.0;
    count = 0;
    energy = 0.0;
    for (int b = 0; b < kBins; ++b) {
        if (binCount_[static_cast<size_t>(b)] == 0) continue;
        // A bin's blocks all pass or all fail, by their mean (a bin is 0.1 LU wide).
        const double mean = binEnergy_[static_cast<size_t>(b)] / binCount_[static_cast<size_t>(b)];
        if (toLufs(mean) <= relativeGate) continue;
        count += binCount_[static_cast<size_t>(b)];
        energy += binEnergy_[static_cast<size_t>(b)];
    }
    if (count) integrated_.store(static_cast<float>(toLufs(energy / static_cast<double>(count))), std::memory_order_relaxed);
}

}  // namespace faider::engine
