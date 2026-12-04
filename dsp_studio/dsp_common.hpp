#pragma once
// Hybrid test: drafted by local executor (z4 vLLM), reviewed/corrected by cloud.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#if __has_include(<numbers>)
#include <numbers>
namespace sgdsp { inline constexpr double kPi = std::numbers::pi; }
#else
namespace sgdsp { inline constexpr double kPi = 3.14159265358979323846; }
#endif
#include <vector>

#if !defined(__aarch64__) && !defined(__arm__) && \
    (defined(__SSE__) || defined(_M_X64) || defined(_M_IX86_FP))
#include <pmmintrin.h>
#include <xmmintrin.h>
#define SGDSP_X86 1
#endif

namespace sgdsp {

class IDspEffect {
public:
    virtual ~IDspEffect() = default;
    virtual void prepare(double sampleRate, int maxBlockSize) = 0;
    virtual void reset() noexcept = 0;
    virtual void process(const float* inL, const float* inR, float* outL, float* outR,
                         int numSamples) noexcept = 0;
};

// ---------------------------------------------------------------- FTZ / DAZ
class ScopedDenormalGuard {
public:
    ScopedDenormalGuard() noexcept {
#if defined(__aarch64__)
        uint64_t v;
        asm volatile("mrs %0, fpcr" : "=r"(v));
        saved_ = v;
        v |= (1ull << 24);  // FZ
        asm volatile("msr fpcr, %0" : : "r"(v));
#elif defined(__arm__) && (defined(__ARM_NEON) || defined(__ARM_FP))
        uint32_t v;
        asm volatile("vmrs %0, fpscr" : "=r"(v));
        saved_ = v;
        v |= (1u << 24);  // FZ
        asm volatile("vmsr fpscr, %0" : : "r"(v));
#elif defined(SGDSP_X86)
        saved_ = _mm_getcsr();
        _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
        _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
#endif
    }
    ~ScopedDenormalGuard() noexcept {
#if defined(__aarch64__)
        uint64_t v = saved_;
        asm volatile("msr fpcr, %0" : : "r"(v));
#elif defined(__arm__) && (defined(__ARM_NEON) || defined(__ARM_FP))
        uint32_t v = static_cast<uint32_t>(saved_);
        asm volatile("vmsr fpscr, %0" : : "r"(v));
#elif defined(SGDSP_X86)
        _mm_setcsr(static_cast<unsigned>(saved_));
#endif
    }
    ScopedDenormalGuard(const ScopedDenormalGuard&) = delete;
    ScopedDenormalGuard& operator=(const ScopedDenormalGuard&) = delete;

private:
    [[maybe_unused]] uint64_t saved_ = 0;
};

// ---------------------------------------------------------------- utilities
struct SmoothedParam {
    double current = 0.0, target = 0.0, coeff = 1.0;
    void prepare(double fs, double timeMs = 15.0) {
        coeff = 1.0 - std::exp(-1.0 / (timeMs * 0.001 * fs));
    }
    void setTarget(double t) noexcept { target = t; }
    void snap(double v) noexcept { current = target = v; }
    double next() noexcept { current += coeff * (target - current); return current; }
};

struct DenormalNoise {
    double v = 1e-15;
    double next() noexcept { v = -v; return v; }
};

// Transparent below +6 dBFS, C1-continuous tanh knee towards +12 dBFS ceiling.
inline double softClip6dB(double x) noexcept {
    constexpr double T = 1.9952623149688795;  // +6 dBFS
    constexpr double L = 3.981071705534972;   // +12 dBFS
    const double a = std::abs(x);
    if (a <= T) return x;
    return std::copysign(T + (L - T) * std::tanh((a - T) / (L - T)), x);
}

inline double hermite4(double xm1, double x0, double x1, double x2, double t) noexcept {
    const double c0 = x0;
    const double c1 = 0.5 * (x1 - xm1);
    const double c2 = xm1 - 2.5 * x0 + 2.0 * x1 - 0.5 * x2;
    const double c3 = 0.5 * (x2 - xm1) + 1.5 * (x0 - x1);
    return ((c3 * t + c2) * t + c1) * t + c0;
}

class DelayLine {
public:
    void allocate(int maxSamples) {
        int n = 4;
        while (n < maxSamples + 4) n <<= 1;
        buf_.assign(static_cast<size_t>(n), 0.0);
        mask_ = n - 1;
        size_ = n;
        w_ = 0;
    }
    void clear() noexcept { std::fill(buf_.begin(), buf_.end(), 0.0); w_ = 0; }
    void push(double x) noexcept { buf_[static_cast<size_t>(w_)] = x; w_ = (w_ + 1) & mask_; }
    // delay 0 == most recently pushed sample
    double readInt(int d) const noexcept { return buf_[static_cast<size_t>((w_ - 1 - d) & mask_)]; }
    double readHermite(double d) const noexcept {
        d = std::clamp(d, 1.0, static_cast<double>(size_ - 3));
        const int i = static_cast<int>(d);
        const double t = d - i;
        // xm1 = newer neighbour, x0 = delay i, x1 = delay i+1, x2 = delay i+2
        return hermite4(readInt(i - 1), readInt(i), readInt(i + 1), readInt(i + 2), t);
    }
    int size() const noexcept { return size_; }

private:
    std::vector<double> buf_;
    int mask_ = 0, size_ = 0, w_ = 0;
};

struct OnePoleLP {
    double z = 0.0, a = 1.0;
    void setCutoff(double hz, double fs) noexcept { a = 1.0 - std::exp(-2.0 * kPi * hz / fs); }
    double process(double x) noexcept { z += a * (x - z); return z; }
    void reset() noexcept { z = 0.0; }
};

struct OnePoleHP {
    OnePoleLP lp;
    void setCutoff(double hz, double fs) noexcept { lp.setCutoff(hz, fs); }
    double process(double x) noexcept { return x - lp.process(x); }
    void reset() noexcept { lp.reset(); }
};

struct Allpass {
    DelayLine dl;
    void allocate(int maxSamples) { dl.allocate(maxSamples); }
    void reset() noexcept { dl.clear(); }
    double process(double x, double delaySamples, double g) noexcept {
        const double d = dl.readHermite(delaySamples - 1.0);  // push happens after read
        const double v = x + g * d;
        dl.push(v);
        return d - g * v;
    }
};

struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double s1 = 0, s2 = 0;

    void setLowShelf(double fs, double f, double q, double gainDb) noexcept {
        const double A = std::pow(10.0, gainDb / 40.0), w = 2 * kPi * f / fs;
        const double c = std::cos(w), al = std::sin(w) / (2 * q), sA = 2 * std::sqrt(A) * al;
        set(A * ((A + 1) - (A - 1) * c + sA), 2 * A * ((A - 1) - (A + 1) * c),
            A * ((A + 1) - (A - 1) * c - sA), (A + 1) + (A - 1) * c + sA,
            -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - sA);
    }
    void setHighShelf(double fs, double f, double q, double gainDb) noexcept {
        const double A = std::pow(10.0, gainDb / 40.0), w = 2 * kPi * f / fs;
        const double c = std::cos(w), al = std::sin(w) / (2 * q), sA = 2 * std::sqrt(A) * al;
        set(A * ((A + 1) + (A - 1) * c + sA), -2 * A * ((A - 1) + (A + 1) * c),
            A * ((A + 1) + (A - 1) * c - sA), (A + 1) - (A - 1) * c + sA,
            2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - sA);
    }
    void setPeak(double fs, double f, double q, double gainDb) noexcept {
        const double A = std::pow(10.0, gainDb / 40.0), w = 2 * kPi * f / fs;
        const double c = std::cos(w), al = std::sin(w) / (2 * q);
        set(1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A);
    }
    void setLowpass(double fs, double f, double q, double = 0.0) noexcept {
        const double w = 2 * kPi * f / fs, c = std::cos(w), al = std::sin(w) / (2 * q);
        set((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + al, -2 * c, 1 - al);
    }
    void setHighpass(double fs, double f, double q, double = 0.0) noexcept {
        const double w = 2 * kPi * f / fs, c = std::cos(w), al = std::sin(w) / (2 * q);
        set((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al);
    }
    double process(double x) noexcept {  // Transposed Direct Form II
        const double y = b0 * x + s1;
        s1 = b1 * x - a1 * y + s2;
        s2 = b2 * x - a2 * y;
        return y;
    }
    void reset() noexcept { s1 = s2 = 0.0; }

private:
    void set(double nb0, double nb1, double nb2, double a0, double na1, double na2) noexcept {
        const double inv = 1.0 / a0;
        b0 = nb0 * inv; b1 = nb1 * inv; b2 = nb2 * inv; a1 = na1 * inv; a2 = na2 * inv;
    }
};

// ---------------------------------------------------------------- helpers
inline int nextPrime(int n) noexcept {  // prepare()-time only
    if (n < 2) return 2;
    for (;; ++n) {
        bool p = true;
        for (int d = 2; d * d <= n; ++d)
            if (n % d == 0) { p = false; break; }
        if (p) return n;
    }
}
inline int msToSamples(double ms, double fs) noexcept { return static_cast<int>(std::lround(ms * 0.001 * fs)); }
inline int primeMs(double ms, double fs) noexcept { return nextPrime(msToSamples(ms, fs)); }
inline double t60Gain(double delaySamples, double t60Sec, double fs) noexcept {
    return std::pow(10.0, -3.0 * delaySamples / (t60Sec * fs));
}
// In-place normalized Walsh-Hadamard (add/sub butterflies, one final scale).
template <std::size_t N>
inline void hadamardInPlace(std::array<double, N>& v) noexcept {
    static_assert((N & (N - 1)) == 0, "N must be a power of two");
    for (std::size_t h = 1; h < N; h <<= 1)
        for (std::size_t i = 0; i < N; i += (h << 1))
            for (std::size_t j = i; j < i + h; ++j) {
                const double a = v[j], b = v[j + h];
                v[j] = a + b;
                v[j + h] = a - b;
            }
    const double s = 1.0 / std::sqrt(static_cast<double>(N));
    for (auto& x : v) x *= s;
}
struct Xorshift32 {
    uint32_t s = 0x9E3779B9u;
    double nextBipolar() noexcept {
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        return static_cast<double>(s) * (2.0 / 4294967295.0) - 1.0;
    }
};

struct SineLFO {
    double phase = 0.0, inc = 0.0, fs = 48000.0;
    void prepare(double sampleRate) noexcept { fs = sampleRate; }
    void setRate(double hz) noexcept { inc = hz / fs; }
    void reset(double p = 0.0) noexcept { phase = p; }
    double next() noexcept {
        const double v = std::sin(2.0 * kPi * phase);
        phase += inc;
        if (phase >= 1.0) phase -= 1.0;
        return v;
    }
};

// ---------------------------------------------------------------- "cream" voicing
// Tank-input conditioning: removes pick-attack harshness (4th-order Butterworth LP) and mud (HP 110 Hz).
struct CreamInput {
    Biquad hpf, lpf1, lpf2;
    double fs = 48000.0;
    void prepare(double sampleRate) noexcept { fs = sampleRate; hpf.setHighpass(fs, 110.0, 0.7071); setTone(6500.0); reset(); }
    void setTone(double hz) noexcept {
        hz = std::clamp(hz, 1500.0, 16000.0);
        lpf1.setLowpass(fs, hz, 0.5412);
        lpf2.setLowpass(fs, hz, 1.3066);
    }
    void reset() noexcept { hpf.reset(); lpf1.reset(); lpf2.reset(); }
    double process(double x) noexcept { return lpf2.process(lpf1.process(hpf.process(x))); }
};

// Wet-path voicing: low-mid bloom, softened air, 9.5 kHz LP and gentle tape-like saturation.
struct CreamOutput {
    Biquad bloom, air, lpf;
    double fs = 48000.0;
    void prepare(double sampleRate) noexcept {
        fs = sampleRate;
        bloom.setPeak(fs, 280.0, 0.7, 1.8);
        air.setHighShelf(fs, 4200.0, 0.7071, -3.5);
        lpf.setLowpass(fs, 9500.0, 0.7071);
        reset();
    }
    void reset() noexcept { bloom.reset(); air.reset(); lpf.reset(); }
    double process(double x) noexcept {
        const double y = lpf.process(air.process(bloom.process(x)));
        return std::tanh(y * 0.85) / 0.85;
    }
};

// Studio rack parallel dry/wet mix (Analog Dry-Through):
//   mix in [0.0, 0.5]: dry = 1.0 (0 dB untouched), wet = sin(mix * pi) (0 -> 1)
//   mix in (0.5, 1.0]: dry = cos((mix - 0.5) * pi) (1 -> 0 Kill-Dry), wet = 1.0
inline void rackParallelMix(double mix, double& dryG, double& wetG) noexcept {
    mix = std::clamp(mix, 0.0, 1.0);
    if (mix <= 0.5) {
        dryG = 1.0;
        wetG = std::sin(mix * kPi);
    } else {
        dryG = std::cos((mix - 0.5) * kPi);
        wetG = 1.0;
    }
}

}  // namespace sgdsp
