#pragma once
// DualSpilloverReverbEffect — Ventris-style true spillover: two full reverb stages,
// 20 ms input crossfade, geometric 12-tap ER, 8ch Householder FDN, M/S width.
#include "dsp_common.hpp"

namespace sgdsp {

class DualSpilloverReverbEffect final : public IDspEffect {
public:
    void setParameters(float preDelayMs, float erLevel, float decaySec, float dampingHz, float modDepth,
                       float stereoWidth, float mix) noexcept {
        pPre_.setTarget(std::clamp<double>(preDelayMs, 0.0, 300.0));
        pEr_.setTarget(std::clamp<double>(erLevel, 0.0, 1.0));
        pDecay_.setTarget(std::clamp<double>(decaySec, 0.2, 30.0));
        pDamp_.setTarget(std::clamp<double>(dampingHz, 800.0, 16000.0));
        pMod_.setTarget(std::clamp<double>(modDepth, 0.0, 1.0));
        pWidth_.setTarget(std::clamp<double>(stereoWidth, 0.0, 1.5));
        pMix_.setTarget(std::clamp<double>(mix, 0.0, 1.0));
    }
    // Control-thread safe: only sets a flag consumed by process().
    void triggerSpilloverSwap() noexcept { swapRequest_.store(true, std::memory_order_release); }

    void prepare(double sampleRate, int /*maxBlockSize*/) override {
        fs_ = sampleRate;
        for (auto* p : params()) p->prepare(fs_, 15.0);
        for (auto& s : stages_) s.prepare(fs_);
        creamIn_.prepare(fs_); creamL_.prepare(fs_); creamR_.prepare(fs_);
        step_ = 1.0 / (0.020 * fs_);
        reset();
    }

    void reset() noexcept override {
        pPre_.snap(15.0); pEr_.snap(0.5); pDecay_.snap(3.0); pDamp_.snap(6500.0);
        pMod_.snap(0.4); pWidth_.snap(1.0); pMix_.snap(0.35);
        creamIn_.reset(); creamL_.reset(); creamR_.reset();
        for (auto& s : stages_) s.reset();
        active_ = 0;
        send_[0] = sendT_[0] = 1.0;
        send_[1] = sendT_[1] = 0.0;
        swapRequest_.store(false, std::memory_order_relaxed);
        ctr_ = 0;
    }

    void process(const float* inL, const float* inR, float* outL, float* outR, int n) noexcept override {
        ScopedDenormalGuard dg;
        for (int i = 0; i < n; ++i) {
            if (swapRequest_.exchange(false, std::memory_order_acquire)) {
                active_ ^= 1;
                sendT_[active_] = 1.0;
                sendT_[active_ ^ 1] = 0.0;
            }
            for (int s = 0; s < 2; ++s) {
                if (send_[s] < sendT_[s]) send_[s] = std::min(sendT_[s], send_[s] + step_);
                else if (send_[s] > sendT_[s]) send_[s] = std::max(sendT_[s], send_[s] - step_);
            }
            Frame f;
            f.preDelayMs = pPre_.next(); f.er = pEr_.next(); f.t60 = pDecay_.next();
            f.dampHz = pDamp_.next(); f.mod = pMod_.next();
            f.slow = (ctr_++ & 15) == 0;
            const double width = pWidth_.next(), mix = pMix_.next();

            const double dL = inL[i], dR = inR[i];
            const double m = creamIn_.process(0.5 * (dL + dR));
            double L = 0.0, R = 0.0;
            for (int s = 0; s < 2; ++s) {  // both always run: inactive one rings out
                double l, r;
                stages_[s].process(m * send_[s], f, l, r);
                L += l; R += r;
            }
            const double M = 0.5 * (L + R), S = 0.5 * (L - R) * width;
            const double wL = creamL_.process((M + S) * 3.2), wR = creamR_.process((M - S) * 3.2);
            double dryG, wetG;
            rackParallelMix(mix, dryG, wetG);
            outL[i] = static_cast<float>(dL * dryG + wL * wetG);
            outR[i] = static_cast<float>(dR * dryG + wR * wetG);
        }
    }

private:
    struct Frame { double preDelayMs, er, t60, dampHz, mod; bool slow; };

    struct Stage {
        static constexpr int N = 8, kTaps = 12;
        static constexpr std::array<double, N> kMs{43, 53, 67, 79, 97, 113, 131, 151};
        static constexpr std::array<double, N> kLfoHz{0.31, 0.37, 0.43, 0.53, 0.61, 0.71, 0.83, 0.97};
        static constexpr std::array<double, kTaps> kTapMs{8.3, 11.7, 15.1, 19.9, 23.3, 28.7, 32.9, 37.3, 41.9, 46.1, 51.7, 57.9};
        static constexpr std::array<double, kTaps> kTapG{0.84, 0.80, 0.75, 0.71, 0.66, 0.61, 0.57, 0.52, 0.47, 0.43, 0.38, 0.33};

        double fs = 48000.0, maxMod = 0.0;
        DelayLine pre, er;
        std::array<int, kTaps> tap{};
        std::array<DelayLine, N> dl;
        std::array<int, N> len{};
        std::array<double, N> g{};
        std::array<SineLFO, N> lfo;
        std::array<OnePoleLP, N> damp;
        std::array<Allpass, 4> diff;      // smears input before the FDN
        std::array<Allpass, 2> erDiffL, erDiffR;  // softens discrete ER taps
        std::array<int, 4> dLen{};
        std::array<int, 2> erLenL{}, erLenR{};
        DenormalNoise noise;

        void prepare(double sr) {
            fs = sr; maxMod = 0.001 * fs;
            static constexpr double kDiffMs[4] = {3.7, 5.3, 8.9, 12.7};
            static constexpr double kErL[2] = {1.9, 3.1}, kErR[2] = {2.3, 3.7};
            for (int k = 0; k < 4; ++k) { dLen[k] = msToSamples(kDiffMs[k], fs); diff[k].allocate(dLen[k] + 8); }
            for (int k = 0; k < 2; ++k) {
                erLenL[k] = msToSamples(kErL[k], fs); erDiffL[k].allocate(erLenL[k] + 8);
                erLenR[k] = msToSamples(kErR[k], fs); erDiffR[k].allocate(erLenR[k] + 8);
            }
            pre.allocate(msToSamples(310.0, fs) + 8);
            er.allocate(msToSamples(60.0, fs) + 8);
            for (int k = 0; k < kTaps; ++k) tap[k] = msToSamples(kTapMs[k], fs);
            for (int i = 0; i < N; ++i) {
                len[i] = primeMs(kMs[i], fs);
                dl[i].allocate(len[i] + static_cast<int>(2.0 * maxMod) + 8);
                lfo[i].prepare(fs); lfo[i].setRate(kLfoHz[i]);
            }
        }
        void reset() noexcept {
            pre.clear(); er.clear();
            for (auto& d : diff) d.reset();
            for (auto& d : erDiffL) d.reset();
            for (auto& d : erDiffR) d.reset();
            for (int i = 0; i < N; ++i) { dl[i].clear(); damp[i].reset(); lfo[i].reset(i / 8.0); g[i] = 0.0; }
        }
        void process(double in, const Frame& f, double& l, double& r) noexcept {
            if (f.slow) for (int i = 0; i < N; ++i) g[i] = t60Gain(len[i] + maxMod, f.t60, fs);
            const double x = pre.readHermite(std::max(1.0, f.preDelayMs * 0.001 * fs));
            pre.push(in);
            er.push(x);
            double erL = 0.0, erR = 0.0;
            for (int k = 0; k < kTaps; k += 2) erL += kTapG[k] * er.readInt(tap[k]);
            for (int k = 1; k < kTaps; k += 2) erR += kTapG[k] * er.readInt(tap[k]);
            for (int k = 0; k < 2; ++k) {
                erL = erDiffL[k].process(erL, erLenL[k], 0.55);
                erR = erDiffR[k].process(erR, erLenR[k], 0.55);
            }
            const double erS = f.er * 0.35;
            erL *= erS; erR *= erS;
            double xd = x;
            for (int k = 0; k < 4; ++k) xd = diff[k].process(xd, dLen[k], 0.62);

            std::array<double, N> v{}, y{};
            double sum = 0.0;
            for (int i = 0; i < N; ++i) {
                v[i] = dl[i].readHermite(len[i] - 1.0 + maxMod + lfo[i].next() * f.mod * maxMod);
                damp[i].setCutoff(f.dampHz, fs);
                y[i] = damp[i].process(v[i]) * g[i];
                sum += y[i];
            }
            const double hh = sum * (2.0 / N);  // Householder I - 2/N * 11^T
            const double feed = (xd + 0.5 * (erL + erR)) * 0.3;
            for (int i = 0; i < N; ++i) dl[i].push(softClip6dB(y[i] - hh + feed + noise.next()));
            l = erL + 0.3 * (v[0] - v[2] + v[4] - v[6]);
            r = erR + 0.3 * (v[1] - v[3] + v[5] - v[7]);
        }
    };

    std::array<SmoothedParam*, 7> params() noexcept { return {&pPre_, &pEr_, &pDecay_, &pDamp_, &pMod_, &pWidth_, &pMix_}; }

    double fs_ = 48000.0, step_ = 0.0;
    std::array<double, 2> send_{1.0, 0.0}, sendT_{1.0, 0.0};
    int active_ = 0;
    unsigned ctr_ = 0;
    std::atomic<bool> swapRequest_{false};
    SmoothedParam pPre_, pEr_, pDecay_, pDamp_, pMod_, pWidth_, pMix_;
    std::array<Stage, 2> stages_;
    CreamInput creamIn_;
    CreamOutput creamL_, creamR_;
};

}  // namespace sgdsp
