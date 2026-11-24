#pragma once

// A radix-2 complex FFT for the spectral noise reducer. Forward is unscaled; inverse divides by N,
// so inverse(forward(x)) == x. Twiddles and bit reversal are computed once, in the constructor.

#include <complex>
#include <cstdint>
#include <vector>

namespace faider::dsp {

class Fft {
public:
    explicit Fft(uint32_t order) : size_(1u << order), twiddles_(size_ / 2), reversed_(size_) {
        constexpr double twoPi = 6.283185307179586;
        for (uint32_t i = 0; i < size_ / 2; ++i)
            twiddles_[i] = std::polar(1.0f, static_cast<float>(-twoPi * i / size_));
        for (uint32_t i = 0; i < size_; ++i) {
            uint32_t r = 0;
            for (uint32_t bit = 0; bit < order; ++bit)
                if (i & (1u << bit)) r |= 1u << (order - 1 - bit);
            reversed_[i] = r;
        }
    }

    uint32_t size() const { return size_; }

    void forward(std::complex<float>* data) const { run(data, false); }
    void inverse(std::complex<float>* data) const {
        run(data, true);
        const float scale = 1.0f / static_cast<float>(size_);
        for (uint32_t i = 0; i < size_; ++i) data[i] *= scale;
    }

private:
    void run(std::complex<float>* data, bool inverse) const {
        for (uint32_t i = 0; i < size_; ++i)
            if (i < reversed_[i]) std::swap(data[i], data[reversed_[i]]);
        for (uint32_t length = 2; length <= size_; length <<= 1) {
            const uint32_t half = length / 2, stride = size_ / length;
            for (uint32_t start = 0; start < size_; start += length)
                for (uint32_t k = 0; k < half; ++k) {
                    const std::complex<float> w = inverse ? std::conj(twiddles_[k * stride]) : twiddles_[k * stride];
                    const std::complex<float> odd = data[start + k + half] * w;
                    data[start + k + half] = data[start + k] - odd;
                    data[start + k] += odd;
                }
        }
    }

    uint32_t size_;
    std::vector<std::complex<float>> twiddles_;
    std::vector<uint32_t> reversed_;
};

}  // namespace faider::dsp
