#pragma once
// DualHybridReverbEffect — Rebuilt BigSky MX-style Dual Studio Reverb:
//   Engine A: Lush 4-ch Modulated Hadamard Plate/Hall (immediate, velvety, zero metallic ring)
//   Engine B: Huge 8-ch Modulated Hadamard Cloud (deep ambient bloom)
//   Parallel (default) or Series routing, musical pre-delay, dry-preserving mix law.
#include "dsp_common.hpp"

namespace sgdsp {

class DualHybridReverbEffect final : public IDspEffect {
public:
    void setParameters(float preDelayMs, float decayA, float decayB, float dampingHz, float toneHz,
                       float modDepth, float balanceAB, float mix, int routingMode) noexcept {
        pPre_.setTarget(std::clamp<double>(preDelayMs, 0.0, 250.0));
        pDecA_.setTarget(std::clamp<double>(decayA, 0.3, 20.0));
        pDecB_.setTarget(std::clamp<double>(decayB, 0.4, 30.0));
        pDamp_.setTarget(std::clamp<double>(dampingHz, 800.0, 16000.0));
        pTone_.setTarget(std::clamp<double>(toneHz, 1200.0, 18000.0));
        pMod_.setTarget(std::clamp<double>(modDepth, 0.0, 1.0));
        pBal_.setTarget(std::clamp<double>(balanceAB, 0.0, 1.0));
        pMix_.setTarget(std::clamp<double>(mix, 0.0, 1.0));
        routing_.store(routingMode != 0 ? 1 : 0, std::memory_order_relaxed);
    }

    void prepare(double sampleRate, int /*maxBlockSize*/) override {
        fs_ = sampleRate;
        for (auto* p : params()) p->prepare(fs_, 15.0);
        preDelay_.allocate(msToSamples(260.0, fs_) + 8);
        a_.prepare(fs_);
        b_.prepare(fs_);
        creamIn_.prepare(fs_);
        creamL_.prepare(fs_);
        creamR_.prepare(fs_);
        reset();
    }

    void reset() noexcept override {
        pPre_.snap(15.0); pDecA_.snap(3.0); pDecB_.snap(6.0); pDamp_.snap(6500.0);
        pTone_.snap(9500.0); pMod_.snap(0.40); pBal_.snap(0.50); pMix_.snap(0.35);
        preDelay_.clear();
        toneL_.reset(); toneR_.reset();
        creamIn_.reset(); creamL_.reset(); creamR_.reset();
        a_.reset(); b_.reset();
        ctr_ = 0;
        updateSlow();
    }

    void process(const float* inL, const float* inR, float* outL, float* outR, int n) noexcept override {
        ScopedDenormalGuard dg;
        const int routing = routing_.load(std::memory_order_relaxed);
        for (int i = 0; i < n; ++i) {
            const double pre = pPre_.next(), decA = pDecA_.next(), decB = pDecB_.next();
            const double damp = pDamp_.next(); pTone_.next();
            const double mod = pMod_.next(), bal = pBal_.next(), mix = pMix_.next();
            if ((ctr_++ & 15) == 0) updateSlow();

            const double dL = inL[i], dR = inR[i];
            const double m = 0.5 * (dL + dR);
            const double pd = preDelay_.readHermite(std::max(1.0, pre * 0.001 * fs_));
            preDelay_.push(m);
            const double x = creamIn_.process(pd);

            double aL = 0.0, aR = 0.0, bL = 0.0, bR = 0.0;
            a_.process(x, decA, damp, mod, aL, aR);
            const double xB = (routing == 1) ? (0.5 * (aL + aR) * 0.85) : x;
            b_.process(xB, decB, damp, mod, bL, bR);

            // Equal-power A/B engine blend
            const double gA = std::cos(bal * 0.5 * kPi);
            const double gB = std::sin(bal * 0.5 * kPi);
            const double wL = creamL_.process(toneL_.process(gA * aL + gB * bL));
            const double wR = creamR_.process(toneR_.process(gA * aR + gB * bR));

            // Dry-preserving studio reverb mix (0..50%: dry=1.0, wet ramps 0..0.80; 50..100%: dry->0, wet->1.0)
            const double dryG = (mix <= 0.5) ? 1.0 : std::cos((mix - 0.5) * kPi);
            const double wetG = std::sin(mix * 0.5 * kPi);
            outL[i] = static_cast<float>(dL * dryG + wL * wetG);
            outR[i] = static_cast<float>(dR * dryG + wR * wetG);
        }
    }

private:
    // ------------------------------------------------------------ Engine A: Smooth 4ch Plate/Hall FDN
    struct PlateHallA {
        static constexpr int N = 4;
        static constexpr std::array<double, N> kMs{29.3, 37.1, 47.7, 59.3};
        static constexpr std::array<double, 4> kDiffMs{4.1, 6.7, 9.3, 13.1};
        double fs = 48000.0, maxMod = 0.0;
        std::array<Allpass, 4> diff;
        std::array<int, 4> diffLen{};
        std::array<DelayLine, N> dl;
        std::array<int, N> len{};
        std::array<OnePoleLP, N> damp;
        std::array<SineLFO, N> lfo;
        DenormalNoise noise;

        void prepare(double sr) {
            fs = sr;
            maxMod = 0.0007 * fs;
            for (int k = 0; k < 4; ++k) {
                diffLen[k] = msToSamples(kDiffMs[k], fs);
                diff[k].allocate(diffLen[k] + 8);
            }
            const double rates[N] = {0.53, 0.67, 0.79, 0.91};
            for (int i = 0; i < N; ++i) {
                len[i] = primeMs(kMs[i], fs);
                dl[i].allocate(len[i] + static_cast<int>(2.0 * maxMod) + 8);
                lfo[i].prepare(fs);
                lfo[i].setRate(rates[i]);
            }
        }
        void reset() noexcept {
            for (auto& d : diff) d.reset();
            for (int i = 0; i < N; ++i) {
                dl[i].clear();
                damp[i].reset();
                lfo[i].reset(i * 0.25);
            }
        }
        void process(double in, double t60, double dampHz, double mod, double& oL, double& oR) noexcept {
            double x = in + noise.next();
            for (int k = 0; k < 4; ++k) x = diff[k].process(x, diffLen[k], 0.55);
            std::array<double, N> v{}, h{};
            for (int i = 0; i < N; ++i) {
                v[i] = dl[i].readHermite(len[i] - 1.0 + maxMod + lfo[i].next() * mod * maxMod);
                damp[i].setCutoff(dampHz, fs);
                const double g = std::min(0.9992, t60Gain(len[i] + maxMod, t60, fs));
                h[i] = damp[i].process(v[i]) * g;
            }
            hadamardInPlace(h);
            const double feed = x * 0.45;
            for (int i = 0; i < N; ++i) dl[i].push(softClip6dB(h[i] + feed + noise.next()));
            oL = 0.85 * (v[0] - v[2] + 0.5 * v[1]);
            oR = 0.85 * (v[1] - v[3] + 0.5 * v[2]);
        }
    };

    // ------------------------------------------------------------ Engine B: Huge 8ch Cloud FDN
    struct CloudB {
        static constexpr int N = 8;
        static constexpr std::array<double, N> kMs{43.1, 53.7, 67.3, 79.9, 97.1, 113.7, 131.3, 151.9};
        static constexpr std::array<double, 4> kDiffMs{7.3, 11.9, 17.3, 23.1};
        double fs = 48000.0, maxMod = 0.0;
        std::array<Allpass, 4> diff;
        std::array<int, 4> diffLen{};
        std::array<DelayLine, N> dl;
        std::array<int, N> len{};
        std::array<OnePoleLP, N> damp;
        std::array<SineLFO, N> lfo;
        DenormalNoise noise;

        void prepare(double sr) {
            fs = sr;
            maxMod = 0.0014 * fs;
            for (int k = 0; k < 4; ++k) {
                diffLen[k] = msToSamples(kDiffMs[k], fs);
                diff[k].allocate(diffLen[k] + 8);
            }
            const double rates[N] = {0.29, 0.37, 0.43, 0.51, 0.59, 0.67, 0.73, 0.83};
            for (int i = 0; i < N; ++i) {
                len[i] = primeMs(kMs[i], fs);
                dl[i].allocate(len[i] + static_cast<int>(2.0 * maxMod) + 8);
                lfo[i].prepare(fs);
                lfo[i].setRate(rates[i]);
            }
        }
        void reset() noexcept {
            for (auto& d : diff) d.reset();
            for (int i = 0; i < N; ++i) {
                dl[i].clear();
                damp[i].reset();
                lfo[i].reset(i * 0.125);
            }
        }
        void process(double in, double t60, double dampHz, double mod, double& oL, double& oR) noexcept {
            double x = in + noise.next();
            for (int k = 0; k < 4; ++k) x = diff[k].process(x, diffLen[k], 0.62);
            std::array<double, N> v{}, h{};
            const double cDamp = std::min(dampHz, 7500.0);
            for (int i = 0; i < N; ++i) {
                v[i] = dl[i].readHermite(len[i] - 1.0 + maxMod + lfo[i].next() * mod * maxMod);
                damp[i].setCutoff(cDamp, fs);
                const double g = std::min(0.9994, t60Gain(len[i] + maxMod, t60, fs));
                h[i] = damp[i].process(v[i]) * g;
            }
            hadamardInPlace(h);
            const double feed = x * 0.35;
            for (int i = 0; i < N; ++i) dl[i].push(softClip6dB(h[i] + feed + noise.next()));
            oL = 0.66 * (v[0] - v[2] + v[4] - v[6]);
            oR = 0.66 * (v[1] - v[3] + v[5] - v[7]);
        }
    };

    void updateSlow() noexcept {
        const double th = pTone_.current;
        toneL_.setLowpass(fs_, th, 0.7071);
        toneR_.setLowpass(fs_, th, 0.7071);
    }

    std::array<SmoothedParam*, 8> params() noexcept {
        return {&pPre_, &pDecA_, &pDecB_, &pDamp_, &pTone_, &pMod_, &pBal_, &pMix_};
    }

    double fs_ = 48000.0;
    unsigned ctr_ = 0;
    std::atomic<int> routing_{0};
    SmoothedParam pPre_, pDecA_, pDecB_, pDamp_, pTone_, pMod_, pBal_, pMix_;
    DelayLine preDelay_;
    Biquad toneL_, toneR_;
    CreamInput creamIn_;
    CreamOutput creamL_, creamR_;
    PlateHallA a_;
    CloudB b_;
};

}  // namespace sgdsp
