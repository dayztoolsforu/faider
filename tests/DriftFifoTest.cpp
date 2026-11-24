// DriftFifo offline: two simulated clocks, interleaved by their own timing, as real devices would be.

#include "Check.h"
#include "faider/engine/DriftFifo.h"

#include <cmath>
#include <vector>

using faider::engine::DriftFifo;
using faider::engine::Lagrange;

namespace {

constexpr double kTwoPi = 6.283185307179586;

struct Run {
    double ppm = 0.0;
    uint32_t underruns = 0, overruns = 0;
    double outHz = 0.0;     // measured over the last 10 s
    float peak = 0.0f;      // over the last 10 s
    float worstStep = 0.0f; // largest sample-to-sample change over the last 10 s
};

// The producer announces `nominalRate` but its clock really runs at producerRate (blocks of pb);
// the consumer runs at consumerRate (blocks of cb); for `seconds`. The producer plays a 1 kHz sine
// at 0.5 by its own clock. Measured over the last half (at most 40 s: the controller wanders
// about +-90 ppm around the drift over ~20 s, inaudibly, so the average spans two of those).
Run simulate(double nominalRate, double producerRate, double consumerRate, uint32_t pb, uint32_t cb, double seconds) {
    DriftFifo fifo;
    fifo.prepare(2, nominalRate, consumerRate, pb, cb);
    std::vector<float> pl(pb), pr(pb), cl(cb), cr(cb);
    float* in[2] = {pl.data(), pr.data()};
    float* out[2] = {cl.data(), cr.data()};
    double tp = 0.0, tc = 0.0;  // when each side's next block is due
    uint64_t produced = 0;
    Run run;
    float last = 0.0f;
    uint64_t crossings = 0, measured = 0, ppmCount = 0;
    double ppmSum = 0.0;
    const double measureFrom = seconds - std::min(40.0, seconds / 2.0);
    while (tc < seconds) {
        if (tp <= tc) {
            for (uint32_t i = 0; i < pb; ++i)
                pl[i] = pr[i] = 0.5f * static_cast<float>(std::sin(kTwoPi * 1000.0 * static_cast<double>(produced + i) / producerRate));
            produced += pb;
            fifo.push(in, 2, pb);
            tp += pb / producerRate;
        } else {
            fifo.pull(out, 2, cb);
            if (tc >= measureFrom) {
                if (measured == 0) fifo.resetCounters();
                ppmSum += fifo.correctionPpm();  // averaged: a block's own reading follows the fill's sawtooth
                ++ppmCount;
                for (uint32_t i = 0; i < cb; ++i) {
                    if ((cl[i] > 0.0f) != (last > 0.0f)) ++crossings;
                    run.worstStep = std::max(run.worstStep, std::fabs(cl[i] - last));
                    run.peak = std::max(run.peak, std::fabs(cl[i]));
                    last = cl[i];
                }
                measured += cb;
            } else {
                last = cl[cb - 1];
            }
            tc += cb / consumerRate;
        }
    }
    run.ppm = ppmCount ? ppmSum / static_cast<double>(ppmCount) : 0.0;
    run.underruns = fifo.underruns();
    run.overruns = fifo.overruns();
    run.outHz = crossings / 2.0 / (measured / consumerRate) * (nominalRate / producerRate);  // in the producer's own time
    return run;
}

void lagrangeExactAtRatioOne() {
    Lagrange l;
    l.reset();
    std::vector<float> in{1, 2, 3, 4, 5, 6, 7, 8}, out(8);
    const uint32_t taken = l.process(1.0, in.data(), out.data(), 8);
    CHECK(taken == 7);  // the first output reads the history; then one in, one out
    CHECK(out[3] == 1.0f && out[7] == 5.0f);  // a whole-sample delay (3), nothing smeared
}

void sameRate() {
    const Run r = simulate(48000.0, 48000.0, 48000.0, 480, 256, 90.0);
    std::printf("  same clock: correction %.1f ppm\n", r.ppm);
    CHECK(std::fabs(r.ppm) < 20.0);
    CHECK(r.underruns == 0 && r.overruns == 0);
    CHECK(std::fabs(r.outHz - 1000.0) < 1.0);
}

void drift() {
    // The producer's clock runs 100 ppm fast: the controller settles on consuming 100 ppm faster,
    // with nothing dropped, no clicks (a 1 kHz sine at 0.5 moves at most ~0.066 a sample).
    const Run fast = simulate(48000.0, 48000.0 * (1.0 + 100e-6), 48000.0, 480, 256, 90.0);
    std::printf("  +100 ppm: correction %.1f ppm, %u underruns, %u overruns, step %.4f\n", fast.ppm, fast.underruns, fast.overruns,
                fast.worstStep);
    CHECK(std::fabs(fast.ppm - 100.0) < 20.0);
    CHECK(fast.underruns == 0 && fast.overruns == 0);
    CHECK(fast.worstStep < 0.07f);
    CHECK(std::fabs(fast.peak - 0.5f) < 0.01f);

    const Run slow = simulate(48000.0, 48000.0 * (1.0 - 150e-6), 48000.0, 441, 512, 90.0);
    std::printf("  -150 ppm: correction %.1f ppm\n", slow.ppm);
    CHECK(std::fabs(slow.ppm + 150.0) < 25.0);
    CHECK(slow.underruns == 0 && slow.overruns == 0);
}

void resample() {
    // 44.1 kHz into 48 kHz: the 1 kHz tone stays 1 kHz.
    const Run r = simulate(44100.0, 44100.0, 48000.0, 441, 480, 40.0);
    std::printf("  44.1 -> 48 kHz: %.2f Hz, step %.4f\n", r.outHz, r.worstStep);
    CHECK(std::fabs(r.outHz - 1000.0) < 1.0);
    CHECK(r.underruns == 0 && r.overruns == 0);
    CHECK(r.worstStep < 0.07f);
    CHECK(std::fabs(r.peak - 0.5f) < 0.01f);
}

void startsSilentThenPrimes() {
    DriftFifo fifo;
    fifo.prepare(1, 48000.0, 48000.0, 256, 256);
    std::vector<float> block(256, 0.25f), out(256, 9.0f);
    float* o[1] = {out.data()};
    const float* in[1] = {block.data()};
    fifo.pull(o, 1, 256);
    CHECK(out[0] == 0.0f);  // nothing yet: silence, not garbage
    for (int i = 0; i < 4; ++i) fifo.push(in, 1, 256);
    fifo.pull(o, 1, 256);
    CHECK(std::fabs(out[100] - 0.25f) < 1e-4f);

    // A backlog far over the target is dropped in one go (a resync), not slowly sped through.
    for (int i = 0; i < 60; ++i) fifo.push(in, 1, 256);
    fifo.pull(o, 1, 256);
    CHECK(fifo.resyncs() == 1);
    CHECK(fifo.fill() <= fifo.target());
}

}  // namespace

int main() {
    lagrangeExactAtRatioOne();
    sameRate();
    drift();
    resample();
    startsSilentThenPrimes();
    return finish("DriftFifoTest");
}
