#include "faider/engine/DriftFifo.h"

#include <algorithm>
#include <cmath>

namespace faider::engine {

namespace {
// PI controller on fill error (samples), tuned in seconds so it behaves the same for any block
// size: critically damped at ~0.5 rad/s, so a fill error settles in a few seconds and the integral
// ends up holding the real drift. Real drift is ~10-200 ppm; the clamp is far above that but still
// inaudible.
constexpr double kProportional = 2.0e-5;  // correction per sample of error
constexpr double kIntegral = 5.0e-6;      // correction per sample-second of error
constexpr double kMaxCorrection = 0.005;  // 5000 ppm
constexpr double kFillSmoothing = 0.25;   // s
// A target grown by underruns comes back down after this long without one, at this share of the
// consumed rate (500 ppm: the controller follows it with a small, inaudible correction).
constexpr double kDecayAfter = 30.0;
constexpr double kDecayShare = 0.0005;
}  // namespace

uint32_t Lagrange::process(double ratio, const float* in, float* out, uint32_t numOut) {
    uint32_t taken = 0;
    double pos = position_;
    for (uint32_t i = 0; i < numOut; ++i) {
        while (pos >= 1.0) {
            history_[0] = history_[1];
            history_[1] = history_[2];
            history_[2] = history_[3];
            history_[3] = in[taken++];
            pos -= 1.0;
        }
        // Points at -1, 0, 1, 2 (history 0..3); read at t between 0 and 1.
        const float t = static_cast<float>(pos);
        const float c0 = -t * (t - 1.0f) * (t - 2.0f) / 6.0f;
        const float c1 = (t + 1.0f) * (t - 1.0f) * (t - 2.0f) / 2.0f;
        const float c2 = -(t + 1.0f) * t * (t - 2.0f) / 2.0f;
        const float c3 = (t + 1.0f) * t * (t - 1.0f) / 6.0f;
        out[i] = c0 * history_[0] + c1 * history_[1] + c2 * history_[2] + c3 * history_[3];
        pos += ratio;
    }
    position_ = pos;
    return taken;
}

void DriftFifo::prepare(uint32_t channels, double producerRate, double consumerRate, uint32_t producerBlock,
                        uint32_t consumerBlock) {
    channels_ = std::max(1u, channels);
    consumerRate_ = consumerRate;
    nominalRatio_ = producerRate / consumerRate;
    producerBlock_ = producerBlock;
    target_ = producerBlock + static_cast<uint32_t>(std::ceil(consumerBlock * nominalRatio_)) + 64;

    // Devices may ask for blocks much larger than announced (WASAPI often does; a virtual cable
    // with a large latency setting asks for up to 8192). The target can grow to a third of the
    // ring, so the ring holds three of the largest such blocks at least.
    const uint32_t maxConsumerBlock = std::max(consumerBlock * 4, 8192u);
    const uint32_t biggestRead = static_cast<uint32_t>(std::ceil(maxConsumerBlock * nominalRatio_ * (1.0 + kMaxCorrection))) + 16;
    capacity_ = std::max({32768u, target_.load() * 8, 3 * (biggestRead + producerBlock + 64)});
    ring_.assign(static_cast<size_t>(channels_) * capacity_, 0.0f);
    scratchFrames_ = biggestRead;
    scratch_.assign(static_cast<size_t>(channels_) * scratchFrames_, 0.0f);
    discardFrames_ = maxConsumerBlock;
    discard_.assign(discardFrames_, 0.0f);
    interpolators_.assign(channels_, Lagrange{});
    for (auto& l : interpolators_) l.reset();

    written_ = 0;
    read_ = 0;
    primed_ = false;
    smoothedFill_ = target_;
    integral_ = 0.0;
    floorTarget_ = target_;
    calmSeconds_ = shrink_ = 0.0;
    correctionPpm_ = 0.0;
    resetCounters();
}

uint32_t DriftFifo::fill() const {
    return static_cast<uint32_t>(written_.load(std::memory_order_acquire) - read_.load(std::memory_order_acquire));
}

void DriftFifo::push(const float* const* data, uint32_t numChannels, uint32_t frames) {
    if (capacity_ == 0) return;
    const uint64_t w = written_.load(std::memory_order_relaxed);
    if (capacity_ - static_cast<uint32_t>(w - read_.load(std::memory_order_acquire)) < frames) {
        ++overruns_;
        return;
    }
    for (uint32_t c = 0; c < channels_; ++c) {
        float* ring = ring_.data() + static_cast<size_t>(c) * capacity_;
        const float* src = c < numChannels ? data[c] : nullptr;
        for (uint32_t i = 0; i < frames; ++i) ring[(w + i) % capacity_] = src ? src[i] : 0.0f;
    }
    written_.store(w + frames, std::memory_order_release);
}

void DriftFifo::silence(float* const* data, uint32_t numChannels, uint32_t frames) {
    for (uint32_t c = 0; c < numChannels; ++c)
        if (data[c]) std::fill_n(data[c], frames, 0.0f);
}

void DriftFifo::pull(float* const* data, uint32_t numChannels, uint32_t frames) {
    if (capacity_ == 0) return silence(data, numChannels, frames);
    uint32_t available = fill();

    // A bigger block than the target allows for: hold enough for blocks this size from now on.
    floorTarget_ = std::max(floorTarget_, std::min(producerBlock_ + static_cast<uint32_t>(std::ceil(frames * nominalRatio_)) + 64,
                                                   capacity_ / 3));
    if (floorTarget_ > target_) target_ = floorTarget_;
    uint32_t target = target_;

    // Far too much buffered (a device delivering a backlog as it opens): drop the excess at once
    // instead of slowly speeding up, and restart the controller.
    if (available > target * 3) {
        read_.store(read_.load(std::memory_order_relaxed) + (available - target), std::memory_order_release);
        available = target;
        smoothedFill_ = target;
        integral_ = 0.0;
        ++resyncs_;
    }

    if (!primed_) {
        if (available < target) return silence(data, numChannels, frames);
        primed_ = true;
        smoothedFill_ = available;
    }

    const double dt = frames / consumerRate_;
    smoothedFill_ += std::min(1.0, dt / kFillSmoothing) * (available - smoothedFill_);
    const double error = smoothedFill_ - target;
    integral_ = std::clamp(integral_ + kIntegral * error * dt, -kMaxCorrection, kMaxCorrection);
    const double correction = std::clamp(kProportional * error + integral_, -kMaxCorrection, kMaxCorrection);
    correctionPpm_ = correction * 1.0e6;

    // More buffered than the target: consume slightly faster, and the other way round.
    const double ratio = nominalRatio_ * (1.0 + correction);
    const uint32_t needed = static_cast<uint32_t>(std::ceil(frames * ratio)) + 4;
    if (frames > discardFrames_ || needed > scratchFrames_) {
        ++underruns_;  // a block far larger than the device announced
        return silence(data, numChannels, frames);
    }
    if (available < needed) {
        ++underruns_;
        primed_ = false;  // rebuild the cushion rather than crackle on every block
        target_ = std::min(target + frames, capacity_ / 3);  // and keep a bigger one: this device is burstier
        if (calmSeconds_ > kDecayAfter) floorTarget_ = target_;  // ran dry while decaying: stop the decay here
        calmSeconds_ = 0.0;
        return silence(data, numChannels, frames);
    }

    // Long enough without a hiccup: the cushion grown for one shrinks back toward what blocks need.
    calmSeconds_ += dt;
    if (calmSeconds_ > kDecayAfter && target > floorTarget_) {
        shrink_ += frames * nominalRatio_ * kDecayShare;
        const auto step = static_cast<uint32_t>(shrink_);
        shrink_ -= step;
        target_ = std::max(floorTarget_, target - std::min(step, target));
    }

    const uint64_t r = read_.load(std::memory_order_relaxed);
    uint32_t consumed = 0;
    for (uint32_t c = 0; c < channels_; ++c) {
        const float* ring = ring_.data() + static_cast<size_t>(c) * capacity_;
        float* s = scratch_.data() + static_cast<size_t>(c) * scratchFrames_;
        for (uint32_t i = 0; i < needed; ++i) s[i] = ring[(r + i) % capacity_];
        // Every interpolator runs each block so all channels stay aligned, listened to or not.
        float* dest = c < numChannels && data[c] ? data[c] : discard_.data();
        consumed = interpolators_[c].process(ratio, s, dest, frames);
    }
    for (uint32_t c = channels_; c < numChannels; ++c)
        if (data[c]) std::fill_n(data[c], frames, 0.0f);
    read_.store(r + std::min(consumed, needed), std::memory_order_release);
}

}  // namespace faider::engine
