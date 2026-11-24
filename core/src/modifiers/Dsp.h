#pragma once

// Small DSP pieces the built-in modifiers share: level conversions, smoothing, and biquads with the
// usual (RBJ cookbook) designs. Internal to core.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace faider::dsp {

inline constexpr double kPi = 3.14159265358979323846;

inline float dbToGain(float db) { return db <= -120.0f ? 0.0f : std::pow(10.0f, db * 0.05f); }
inline float gainToDb(float gain) { return gain <= 1.0e-6f ? -120.0f : 20.0f * std::log10(gain); }

// One-pole smoothing coefficient for a time constant in ms.
inline float smoothing(double rate, double ms) {
    return static_cast<float>(1.0 - std::exp(-1.0 / (std::max(0.01, ms) * 0.001 * rate)));
}

struct BiquadCoefficients {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;  // normalised: a0 = 1
};

// Transposed direct form II, double state: stable at low frequencies and high sample rates.
class Biquad {
public:
    void set(const BiquadCoefficients& c) { c_ = c; }
    void reset() { z1_ = z2_ = 0.0; }
    float process(float in) {
        const double x = in;
        const double y = c_.b0 * x + z1_;
        z1_ = c_.b1 * x - c_.a1 * y + z2_;
        z2_ = c_.b2 * x - c_.a2 * y;
        return static_cast<float>(y);
    }

private:
    BiquadCoefficients c_;
    double z1_ = 0.0, z2_ = 0.0;
};

namespace design {

struct Prewarp {
    double cosw, alpha;
    Prewarp(double rate, double hz, double q) {
        const double w = 2.0 * kPi * std::clamp(hz, 1.0, rate * 0.49) / rate;
        cosw = std::cos(w);
        alpha = std::sin(w) / (2.0 * std::max(q, 0.01));
    }
};

inline BiquadCoefficients normalise(double b0, double b1, double b2, double a0, double a1, double a2) {
    return {b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0};
}

inline BiquadCoefficients lowPass(double rate, double hz, double q) {
    Prewarp p(rate, hz, q);
    return normalise((1 - p.cosw) / 2, 1 - p.cosw, (1 - p.cosw) / 2, 1 + p.alpha, -2 * p.cosw, 1 - p.alpha);
}

inline BiquadCoefficients highPass(double rate, double hz, double q) {
    Prewarp p(rate, hz, q);
    return normalise((1 + p.cosw) / 2, -(1 + p.cosw), (1 + p.cosw) / 2, 1 + p.alpha, -2 * p.cosw, 1 - p.alpha);
}

// Unity gain at the centre.
inline BiquadCoefficients bandPass(double rate, double hz, double q) {
    Prewarp p(rate, hz, q);
    return normalise(p.alpha, 0, -p.alpha, 1 + p.alpha, -2 * p.cosw, 1 - p.alpha);
}

inline BiquadCoefficients peak(double rate, double hz, double q, double gainDb) {
    Prewarp p(rate, hz, q);
    const double a = std::pow(10.0, gainDb / 40.0);
    return normalise(1 + p.alpha * a, -2 * p.cosw, 1 - p.alpha * a, 1 + p.alpha / a, -2 * p.cosw, 1 - p.alpha / a);
}

inline BiquadCoefficients lowShelf(double rate, double hz, double q, double gainDb) {
    Prewarp p(rate, hz, q);
    const double a = std::pow(10.0, gainDb / 40.0), s = 2 * std::sqrt(a) * p.alpha;
    return normalise(a * ((a + 1) - (a - 1) * p.cosw + s), 2 * a * ((a - 1) - (a + 1) * p.cosw),
                     a * ((a + 1) - (a - 1) * p.cosw - s), (a + 1) + (a - 1) * p.cosw + s,
                     -2 * ((a - 1) + (a + 1) * p.cosw), (a + 1) + (a - 1) * p.cosw - s);
}

inline BiquadCoefficients highShelf(double rate, double hz, double q, double gainDb) {
    Prewarp p(rate, hz, q);
    const double a = std::pow(10.0, gainDb / 40.0), s = 2 * std::sqrt(a) * p.alpha;
    return normalise(a * ((a + 1) + (a - 1) * p.cosw + s), -2 * a * ((a - 1) + (a + 1) * p.cosw),
                     a * ((a + 1) + (a - 1) * p.cosw - s), (a + 1) - (a - 1) * p.cosw + s,
                     2 * ((a - 1) - (a + 1) * p.cosw), (a + 1) - (a - 1) * p.cosw - s);
}

// First order (6 dB/oct), bilinear.
inline BiquadCoefficients highPass1(double rate, double hz) {
    const double k = std::tan(kPi * std::clamp(hz, 1.0, rate * 0.49) / rate);
    const double b0 = 1.0 / (1.0 + k);
    return {b0, -b0, 0.0, (k - 1.0) / (k + 1.0), 0.0};
}

}  // namespace design
}  // namespace faider::dsp
