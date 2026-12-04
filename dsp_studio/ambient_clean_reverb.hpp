#pragma once
// Ambient Clean Studio Reverb (Lexicon 480L / Eventide / Strymon Cloud inspired)
// 4-stage modulated allpass diffuser + 8-channel modulated Hadamard FDN +
// optional warm +12st velvet shimmer halo + gentle dynamic bloom + dry-preserving mix.
#include "dsp_common.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace sgdsp {

class AmbientCleanReverbEffect : public IDspEffect {
public:
    struct Parameters {
        double preDelayMs = 38.0;    // [0 .. 120] ms
        bool shimmerOn = true;       // enable warm +12st velvet air halo
        double decaySec = 3.8;       // [0.8 .. 16.0] s RT60
        double size = 1.05;          // [0.65 .. 1.45] tank scale
        double modDepth = 0.45;      // [0.0 .. 1.0] -> 0 .. 1.6 ms quadrature LFO
        double loCutHz = 140.0;      // [60 .. 400] Hz HPF (keeps bass strings clean)
        double dampingHz = 5200.0;   // [1800 .. 11000] Hz HF air damping
        double airHalo = 0.18;       // [0.0 .. 1.0] subtle warm +12st octave shimmer
        double bloomDuck = 0.25;     // [0.0 .. 1.0] gentle chord-transient bloom
        double modRateHz = 0.45;     // [0.15 .. 1.50] Hz
        double mix = 0.38;           // [0.0 .. 1.0] dry-preserving mix
    };

    void prepare(double sampleRate, int /*maxBlockSize*/) override {
        fs_ = std::max(8000.0, sampleRate);
        maxMod_ = 0.0016 * fs_;

        preDelay_.allocate(msToSamples(135.0, fs_) + 16);
        for (int k = 0; k < 4; ++k) {
            diffLen_[k] = msToSamples(kDiffMs[k], fs_);
            diff_[k].allocate(diffLen_[k] + 16);
        }
        for (int i = 0; i < N; ++i) {
            baseLen_[i] = primeMs(kMs[i], fs_);
            const int maxSamples = static_cast<int>(std::ceil(baseLen_[i] * 1.50 + 2.0 * maxMod_)) + 32;
            dl_[i].allocate(maxSamples);
            lfo_[i].prepare(fs_);
            lfo_[i].setRate(0.45 * kLfoScale[i]);
        }

        // Dual-grain +12st octave-up velvet air shifter (50 ms Hann window, 2x read speed)
        grainLen_ = std::max(512, msToSamples(50.0, fs_));
        shimmerBuf_.allocate(grainLen_ * 2 + 32);

        for (auto* p : params()) p->prepare(fs_, 18.0);
        pPre_.snap(38.0);
        pDecay_.snap(3.8);
        pSize_.snap(1.05);
        pMod_.snap(0.45);
        pLoCut_.snap(140.0);
        pDamp_.snap(5200.0);
        pAir_.snap(0.18);
        pBloom_.snap(0.25);
        pRate_.snap(0.45);
        pMix_.snap(0.38);
        shimmerOn_.store(true, std::memory_order_relaxed);

        creamIn_.prepare(fs_);
        creamOutL_.prepare(fs_);
        creamOutR_.prepare(fs_);
        reset();
    }

    void setParameters(const Parameters& p) noexcept {
        pPre_.setTarget(std::clamp(p.preDelayMs, 0.0, 120.0));
        shimmerOn_.store(p.shimmerOn, std::memory_order_relaxed);
        pDecay_.setTarget(std::clamp(p.decaySec, 0.8, 16.0));
        pSize_.setTarget(std::clamp(p.size, 0.65, 1.45));
        pMod_.setTarget(std::clamp(p.modDepth, 0.0, 1.0));
        pLoCut_.setTarget(std::clamp(p.loCutHz, 60.0, 400.0));
        pDamp_.setTarget(std::clamp(p.dampingHz, 1800.0, 11000.0));
        pAir_.setTarget(std::clamp(p.airHalo, 0.0, 1.0));
        pBloom_.setTarget(std::clamp(p.bloomDuck, 0.0, 1.0));
        pRate_.setTarget(std::clamp(p.modRateHz, 0.15, 1.50));
        pMix_.setTarget(std::clamp(p.mix, 0.0, 1.0));
    }

    void reset() noexcept override {
        preDelay_.clear();
        for (auto& d : diff_) d.reset();
        for (int i = 0; i < N; ++i) {
            dl_[i].clear();
            damp_[i].reset();
            tankHp_[i].reset();
            lfo_[i].reset(i * 0.125);
        }
        shimmerBuf_.clear();
        shimmerLp_.reset();
        shimmerPhase_ = 0.0;
        inHp_.reset();
        env_ = 0.0;
        bloomGain_ = 1.0;
        ctr_ = 0;
        creamIn_.reset();
        creamOutL_.reset();
        creamOutR_.reset();
        updateSlow();
    }

    void process(const float* inL, const float* inR, float* outL, float* outR,
                 int numSamples) noexcept override {
        ScopedDenormalGuard guard;
        const bool doShimmer = shimmerOn_.load(std::memory_order_relaxed);
        const double invGrain = 1.0 / static_cast<double>(grainLen_);

        for (int i = 0; i < numSamples; ++i) {
            if ((ctr_++ & 31u) == 0u) updateSlow();

            const double preMs = pPre_.next();
            const double t60 = pDecay_.next();
            const double size = pSize_.next();
            const double mod = pMod_.next();
            const double dampHz = pDamp_.next();
            const double air = doShimmer ? pAir_.next() : 0.0;
            const double bloom = pBloom_.next();
            const double mix = pMix_.next();
            (void)pLoCut_.next();
            (void)pRate_.next();

            const double dL = inL[i];
            const double dR = inR ? inR[i] : dL;
            const double mono = creamIn_.process(0.5 * (dL + dR));

            // Gentle chord-transient bloom envelope (ducks max -4.5 dB on hard strums, blooms cleanly)
            const double peakIn = std::max(std::abs(dL), std::abs(dR));
            const double ec = (peakIn > env_) ? attCoeff_ : relCoeff_;
            env_ += ec * (peakIn - env_);
            const double lvl = std::min(1.0, env_ / 0.14);
            const double targetDb = -4.5 * bloom * lvl;
            const double targetBloom = std::pow(10.0, targetDb / 20.0);
            bloomGain_ += 0.002 * (targetBloom - bloomGain_);

            // Pre-delay + clean input HPF
            preDelay_.push(inHp_.process(mono));
            const double preS = std::max(1.0, preMs * 0.001 * fs_);
            double x = preDelay_.readHermite(preS) + noise_.next();

            // 4-stage allpass input diffuser (zero flutter echo on clean plucks)
            for (int k = 0; k < 4; ++k) {
                x = diff_[k].process(x, diffLen_[k], 0.58);
            }

            // 8-channel modulated Hadamard FDN
            std::array<double, N> v{}, h{};
            for (int c = 0; c < N; ++c) {
                const double L = baseLen_[c] * size;
                const double tap = L - 1.0 + maxMod_ + lfo_[c].next() * mod * maxMod_;
                v[c] = dl_[c].readHermite(std::max(4.0, tap));
                damp_[c].setCutoff(dampHz, fs_);
                const double g = std::min(0.9993, t60Gain(L + maxMod_, t60, fs_));
                const double cleanV = v[c] - tankHp_[c].process(v[c]);  // subtle 55 Hz DC/sub cleanup
                h[c] = damp_[c].process(cleanV) * g;
            }

            // Optional warm +12st octave-up velvet air halo fed gently into tank
            double shimFeed = 0.0;
            if (air > 0.002) {
                const double tankSum = 0.25 * (v[0] + v[2] + v[4] + v[6]);
                shimmerBuf_.push(tankSum);
                // Dual overlapping Hann grains reading backward at 2x speed (+1 octave)
                const double ph1 = shimmerPhase_;
                const double ph2 = (ph1 >= 0.5) ? (ph1 - 0.5) : (ph1 + 0.5);
                const double w1 = 0.5 - 0.5 * std::cos(2.0 * kPi * ph1);
                const double w2 = 0.5 - 0.5 * std::cos(2.0 * kPi * ph2);
                const double d1 = 4.0 + (1.0 - ph1) * grainLen_;
                const double d2 = 4.0 + (1.0 - ph2) * grainLen_;
                const double rawOct = w1 * shimmerBuf_.readHermite(d1) + w2 * shimmerBuf_.readHermite(d2);
                // Advance phase by 1/grainLen per sample -> delay decreases at 1 sample/sample -> 2x speed (+12st)
                shimmerPhase_ += invGrain;
                if (shimmerPhase_ >= 1.0) shimmerPhase_ -= 1.0;
                // Warm 3.2 kHz LPF on shimmer so it's silky angel-pad air, never brittle
                shimFeed = shimmerLp_.process(rawOct) * (0.22 * air);
            } else {
                shimmerBuf_.push(0.0);
            }

            hadamardInPlace(h);
            const double feed = (x * 0.34) + shimFeed;
            for (int c = 0; c < N; ++c) {
                dl_[c].push(softClip6dB(h[c] + feed + noise_.next()));
            }

            // Wide decorrelated stereo tap readout (orthogonal Hadamard signs)
            const double rawL = 0.56 * (v[0] - v[2] + v[4] - v[6]);
            const double rawR = 0.56 * (v[1] - v[3] + v[5] - v[7]);
            const double wL = creamOutL_.process(rawL * bloomGain_);
            const double wR = creamOutR_.process(rawR * bloomGain_);

            // Dry-preserving ambient mix: 100% untouched dry guitar up to Mix = 50%
            const double dryG = (mix <= 0.5) ? 1.0 : std::cos((mix - 0.5) * kPi);
            const double wetG = std::sin(mix * 0.5 * kPi);
            outL[i] = static_cast<float>(dL * dryG + wL * wetG);
            outR[i] = static_cast<float>(dR * dryG + wR * wetG);
        }
    }

private:
    static constexpr int N = 8;
    static constexpr std::array<double, N> kMs{31.7, 39.1, 47.3, 56.9, 68.3, 81.1, 95.3, 111.7};
    static constexpr std::array<double, N> kLfoScale{0.62, 0.74, 0.83, 0.94, 1.06, 1.17, 1.29, 1.43};
    static constexpr std::array<double, 4> kDiffMs{5.3, 8.9, 13.7, 19.9};

    void updateSlow() noexcept {
        inHp_.setHighpass(fs_, pLoCut_.current, 0.7071);
        shimmerLp_.setCutoff(3200.0, fs_);
        for (int c = 0; c < N; ++c) {
            tankHp_[c].setCutoff(55.0, fs_);
            lfo_[c].setRate(pRate_.current * kLfoScale[c]);
        }
        attCoeff_ = 1.0 - std::exp(-1.0 / (0.005 * fs_));   // 5 ms attack
        relCoeff_ = 1.0 - std::exp(-1.0 / (0.200 * fs_));   // 200 ms bloom release
    }

    std::array<SmoothedParam*, 10> params() noexcept {
        return {&pPre_, &pDecay_, &pSize_, &pMod_, &pLoCut_, &pDamp_, &pAir_, &pBloom_, &pRate_, &pMix_};
    }

    double fs_ = 48000.0, maxMod_ = 0.0;
    double attCoeff_ = 0.01, relCoeff_ = 0.0002;
    double env_ = 0.0, bloomGain_ = 1.0;
    double shimmerPhase_ = 0.0;
    int grainLen_ = 2400;
    unsigned ctr_ = 0;
    std::atomic<bool> shimmerOn_{true};

    SmoothedParam pPre_, pDecay_, pSize_, pMod_, pLoCut_, pDamp_, pAir_, pBloom_, pRate_, pMix_;
    DelayLine preDelay_, shimmerBuf_;
    std::array<Allpass, 4> diff_;
    std::array<int, 4> diffLen_{};
    std::array<DelayLine, N> dl_;
    std::array<int, N> baseLen_{};
    std::array<OnePoleLP, N> damp_, tankHp_;
    std::array<SineLFO, N> lfo_;
    OnePoleLP shimmerLp_;
    Biquad inHp_;
    CreamInput creamIn_;
    CreamOutput creamOutL_, creamOutR_;
    DenormalNoise noise_;
};

}  // namespace sgdsp
