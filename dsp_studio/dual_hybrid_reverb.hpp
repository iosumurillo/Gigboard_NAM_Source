#pragma once
// DualHybridReverbEffect — BigSky-style dual engine: Dattorro plate (A) + 8ch Hadamard FDN cloud (B).
#include "dsp_common.hpp"

namespace sgdsp {

class DualHybridReverbEffect final : public IDspEffect {
public:
    void setParameters(float preDelayMs, float decayA, float decayB, float dampingHz, float toneHz,
                       float modDepth, float balanceAB, float mix, int routingMode) noexcept {
        pPre_.setTarget(std::clamp<double>(preDelayMs, 0.0, 250.0));
        pDecA_.setTarget(std::clamp<double>(decayA, 0.2, 20.0));
        pDecB_.setTarget(std::clamp<double>(decayB, 0.2, 30.0));
        pDamp_.setTarget(std::clamp<double>(dampingHz, 500.0, 16000.0));
        pTone_.setTarget(std::clamp<double>(toneHz, 1000.0, 18000.0));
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
        creamIn_.prepare(fs_); creamL_.prepare(fs_); creamR_.prepare(fs_);
        reset();
    }

    void reset() noexcept override {
        pPre_.snap(20.0); pDecA_.snap(3.0); pDecB_.snap(5.0); pDamp_.snap(6000.0);
        pTone_.snap(9000.0); pMod_.snap(0.5); pBal_.snap(0.5); pMix_.snap(0.35);
        preDelay_.clear();
        hpf_.reset(); toneL_.reset(); toneR_.reset();
        creamIn_.reset(); creamL_.reset(); creamR_.reset();
        hpf_.setHighpass(fs_, 90.0, 0.7071);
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

            const double dl = inL[i], dr = inR[i];
            const double m = 0.5 * (dl + dr);
            const double pd = preDelay_.readHermite(std::max(1.0, pre * 0.001 * fs_));
            preDelay_.push(m);
            const double x = creamIn_.process(pd);

            double aL, aR, bL, bR;
            a_.process(x, decA, damp, mod, aL, aR);
            const double xB = routing == 1 ? 0.5 * (aL + aR) : x;
            b_.process(xB, decB, mod, bL, bR);

            const double wL = creamL_.process(toneL_.process((1.0 - bal) * aL + bal * bL) * 2.8);
            const double wR = creamR_.process(toneR_.process((1.0 - bal) * aR + bal * bR) * 2.8);
            double dryG, wetG;
            rackParallelMix(mix, dryG, wetG);
            outL[i] = static_cast<float>(dl * dryG + wL * wetG);
            outR[i] = static_cast<float>(dr * dryG + wR * wetG);
        }
    }

private:
    // ------------------------------------------------------------ Section A: Dattorro plate
    struct SectionA {
        double fs = 48000.0;
        std::array<Allpass, 4> diff;
        std::array<int, 4> diffLen{};
        static constexpr std::array<double, 4> kDiffMs{4.7, 3.6, 12.7, 9.3};
        static constexpr std::array<double, 4> kDiffG{0.75, 0.75, 0.625, 0.625};
        // per half [0]=L [1]=R
        std::array<Allpass, 2> apMod, apB;
        std::array<DelayLine, 2> d1, d2;
        std::array<OnePoleLP, 2> damp;
        std::array<SineLFO, 2> lfo;
        std::array<double, 2> apModLen{}, apBLen{}, fb{};
        std::array<int, 2> d1Len{}, d2Len{};
        std::array<int, 7> tL{}, tR{};
        double modScale = 1.0;
        DenormalNoise noise;

        void prepare(double sr) {
            fs = sr;
            for (int k = 0; k < 4; ++k) { diffLen[k] = msToSamples(kDiffMs[k], fs); diff[k].allocate(diffLen[k] + 8); }
            const double apM[2] = {22.6, 30.5}, apb[2] = {60.5, 89.2}, l1[2] = {141.7, 149.6}, l2[2] = {106.3, 125.0};
            modScale = fs / 48000.0;
            for (int h = 0; h < 2; ++h) {
                apModLen[h] = msToSamples(apM[h], fs);
                apMod[h].allocate(static_cast<int>(apModLen[h] + 12.0 * modScale) + 8);
                apBLen[h] = msToSamples(apb[h], fs);
                apB[h].allocate(static_cast<int>(apBLen[h]) + 8);
                d1Len[h] = msToSamples(l1[h], fs); d1[h].allocate(d1Len[h] + 8);
                d2Len[h] = msToSamples(l2[h], fs); d2[h].allocate(d2Len[h] + 8);
                lfo[h].prepare(fs); lfo[h].setRate(0.7);
            }
            auto s = [&](double ms) { return msToSamples(ms, fs); };
            tL = {s(8.9), s(99.9), s(64.3), s(67.1), s(66.9), s(6.3), s(35.8)};
            tR = {s(11.9), s(121.9), s(41.3), s(89.8), s(70.9), s(11.3), s(4.1)};
        }
        void reset() noexcept {
            for (auto& a : diff) a.reset();
            for (int h = 0; h < 2; ++h) {
                apMod[h].reset(); apB[h].reset(); d1[h].clear(); d2[h].clear(); damp[h].reset();
                lfo[h].reset(h * 0.25); fb[h] = 0.0;
            }
        }
        void process(double x, double t60, double dampHz, double mod, double& oL, double& oR) noexcept {
            double v = x + noise.next();
            for (int k = 0; k < 4; ++k) v = diff[k].process(v, diffLen[k], kDiffG[k]);
            const double fbPrev[2] = {fb[0], fb[1]};
            for (int h = 0; h < 2; ++h) {
                const double loop = apModLen[h] + d1Len[h] + apBLen[h] + d2Len[h];
                const double g = std::min(0.9995, t60Gain(loop, t60, fs));
                damp[h].setCutoff(dampHz, fs);
                double s = v + g * fbPrev[1 - h] + noise.next();  // figure-8 cross feed
                s = apMod[h].process(s, apModLen[h] + lfo[h].next() * 12.0 * mod * modScale, -0.70);
                const double a1 = d1[h].readInt(d1Len[h] - 1); d1[h].push(softClip6dB(s));
                double t = damp[h].process(a1) * g;
                t = apB[h].process(t, apBLen[h], 0.5);
                const double a2 = d2[h].readInt(d2Len[h] - 1); d2[h].push(softClip6dB(t));
                fb[h] = softClip6dB(a2);
            }
            oL = 0.6 * (d1[0].readInt(tL[0]) + d1[0].readInt(tL[1]) - apB[0].dl.readInt(tL[2]) + d2[0].readInt(tL[3])
                        - d1[1].readInt(tL[4]) - apB[1].dl.readInt(tL[5]) - d2[1].readInt(tL[6]));
            oR = 0.6 * (d1[1].readInt(tR[0]) + d1[1].readInt(tR[1]) - apB[1].dl.readInt(tR[2]) + d2[1].readInt(tR[3])
                        - d1[0].readInt(tR[4]) - apB[0].dl.readInt(tR[5]) - d2[0].readInt(tR[6]));
        }
    };

    // ------------------------------------------------------------ Section B: 8ch Hadamard FDN
    struct SectionB {
        static constexpr int N = 8;
        static constexpr std::array<double, N> kMs{65, 79, 93, 107, 122, 139, 163, 195};
        double fs = 48000.0, maxMod = 0.0;
        std::array<DelayLine, N> dl;
        std::array<int, N> len{};
        std::array<SineLFO, N> lfo;
        std::array<Biquad, N> lpf;
        std::array<Allpass, 4> diff;
        std::array<int, 4> dLen{};
        DenormalNoise noise;

        void prepare(double sr) {
            fs = sr; maxMod = 0.002 * fs;
            static constexpr double kDiffMs[4] = {3.1, 4.7, 7.9, 11.3};
            for (int k = 0; k < 4; ++k) { dLen[k] = msToSamples(kDiffMs[k], fs); diff[k].allocate(dLen[k] + 8); }
            for (int i = 0; i < N; ++i) {
                len[i] = primeMs(kMs[i], fs);
                dl[i].allocate(len[i] + static_cast<int>(maxMod) + 8);
                lfo[i].prepare(fs); lfo[i].setRate(0.11 + 0.037 * i);
            }
        }
        void setDamping(double hz) noexcept { for (auto& f : lpf) f.setLowpass(fs, hz, 0.7071); }
        void reset() noexcept {
            for (auto& d : diff) d.reset();
            for (int i = 0; i < N; ++i) { dl[i].clear(); lpf[i].reset(); lfo[i].reset(i * 0.125); }
        }
        void process(double xB, double t60, double mod, double& oL, double& oR) noexcept {
            for (int k = 0; k < 4; ++k) xB = diff[k].process(xB, dLen[k], 0.62);
            std::array<double, N> v{}, w{};
            for (int i = 0; i < N; ++i) {
                v[i] = dl[i].readHermite(len[i] - 1.0 + lfo[i].next() * mod * maxMod * 0.5 + maxMod * 0.5);
                const double s = lpf[i].process(v[i]);
                w[i] = (std::tanh(0.8 * s) / 0.8) * t60Gain(len[i] + maxMod * 0.5, t60, fs);
            }
            hadamardInPlace(w);
            const double in = xB * 0.35;
            for (int i = 0; i < N; ++i) dl[i].push(softClip6dB(w[i] + in + noise.next()));
            oL = 0.35 * (v[0] - v[2] + v[4] - v[6]);
            oR = 0.35 * (v[1] - v[3] + v[5] - v[7]);
        }
    };

    void updateSlow() noexcept {
        b_.setDamping(pDamp_.current);
        toneL_.setLowpass(fs_, pTone_.current, 0.7071);
        toneR_.setLowpass(fs_, pTone_.current, 0.7071);
    }
    std::array<SmoothedParam*, 8> params() noexcept { return {&pPre_, &pDecA_, &pDecB_, &pDamp_, &pTone_, &pMod_, &pBal_, &pMix_}; }

    double fs_ = 48000.0;
    unsigned ctr_ = 0;
    SmoothedParam pPre_, pDecA_, pDecB_, pDamp_, pTone_, pMod_, pBal_, pMix_;
    std::atomic<int> routing_{0};
    DelayLine preDelay_;
    Biquad hpf_, toneL_, toneR_;
    CreamInput creamIn_;
    CreamOutput creamL_, creamR_;
    SectionA a_;
    SectionB b_;
};

}  // namespace sgdsp
