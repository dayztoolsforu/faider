#pragma once

// Carries audio between two clocks (a device and the engine, or two devices).
//
// The producer pushes at its own rate. The consumer pulls blocks at its rate and resamples on the
// way out (4-point Lagrange). The ratio is nominal (producerRate / consumerRate) plus a small
// correction from a PI controller holding the fill level at a target, which absorbs clock drift
// without clicks. The target grows for devices burstier than they announce and shrinks back after
// a calm spell. One producer thread, one consumer thread; both real-time safe after prepare().
//
// Ported from the old Faider's DriftFifo (JUCE's AbstractFifo and LagrangeInterpolator replaced).

#include <atomic>
#include <cstdint>
#include <vector>

namespace faider::engine {

class Lagrange {
public:
    void reset() {
        history_[0] = history_[1] = history_[2] = history_[3] = 0.0f;
        position_ = 0.0;
    }
    // Writes numOut samples read at `ratio` input samples per output sample; returns how many
    // input samples it took (at most ceil(numOut * ratio) + 1).
    uint32_t process(double ratio, const float* in, float* out, uint32_t numOut);

private:
    float history_[4]{};
    double position_ = 0.0;
};

class DriftFifo {
public:
    void prepare(uint32_t channels, double producerRate, double consumerRate, uint32_t producerBlock, uint32_t consumerBlock);

    // Producer thread. Drops the block (an overrun) if there's no room.
    void push(const float* const* data, uint32_t numChannels, uint32_t frames);
    // Consumer thread. Silence (an underrun) until enough is buffered.
    void pull(float* const* data, uint32_t numChannels, uint32_t frames);

    uint32_t fill() const;
    uint32_t target() const { return target_.load(); }
    double correctionPpm() const { return correctionPpm_.load(); }
    uint32_t underruns() const { return underruns_.load(); }
    uint32_t overruns() const { return overruns_.load(); }
    uint32_t resyncs() const { return resyncs_.load(); }
    void resetCounters() {
        underruns_ = 0;
        overruns_ = 0;
        resyncs_ = 0;
    }

private:
    void silence(float* const* data, uint32_t numChannels, uint32_t frames);

    uint32_t channels_ = 0, capacity_ = 0, producerBlock_ = 0;
    double nominalRatio_ = 1.0, consumerRate_ = 48000.0;
    std::vector<float> ring_, scratch_, discard_;
    uint32_t scratchFrames_ = 0, discardFrames_ = 0;
    std::vector<Lagrange> interpolators_;
    std::atomic<uint64_t> written_{0}, read_{0};

    std::atomic<uint32_t> target_{0};
    bool primed_ = false;
    double smoothedFill_ = 0.0, integral_ = 0.0;
    uint32_t floorTarget_ = 0;
    double calmSeconds_ = 0.0, shrink_ = 0.0;

    std::atomic<double> correctionPpm_{0.0};
    std::atomic<uint32_t> underruns_{0}, overruns_{0}, resyncs_{0};
};

}  // namespace faider::engine
