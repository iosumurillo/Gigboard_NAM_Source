#pragma once
// MercuryDynamicReverbEffect — MercuryX-style: variable diffusion, 8ch FDN with in-loop
// dual-grain pitch shifters, organic hybrid LFOs, envelope ducking / auto-swell.
#include "dsp_common.hpp"

namespace sgdsp {

class MercuryDynamicReverbEffect final : public IDspEffect {
public:
    void setParameters(float decaySec, float swellBloom, float modDepth, float pitchMix, int pitchInterval,
                       float highCutHz, float dynamics, float mix) noexcept {
        pDecay_.setTarget(std::clamp<double>(decaySec, 0.3, 30.0));
        pBloom_.setTarget(std::clamp<double>(swellBloom, 0.0, 1.0));
        pMod_.setTarget(std::clamp<double>(modDepth, 0.0, 1.0));
        pPitchMix_.setTarget(std::clamp<double>(pitchMix, 0.0, 1.0));
        interval_.store(pitchInterval >= 0 ? 12 : -12, std::memory_order_relaxed);
        pHiCut_.setTarget(std::clamp<double>(highCutHz, 800.0, 18000.0));
        pDyn_.setTarget(std::clamp<double>(dynamics, -1.0, 1.0));
        pMix_.setTarget(std::clamp<double>(mix, 0.0, 1.0));
    }

    void prepare(double sampleRate, int /*maxBlockSize*/) override {
        fs_ = sampleRate;
        for (auto* p : params()) p->prepare(fs_, 15.0);
        for (int k = 0; k < 6; ++k) { diffLen_[k] = msToSamples(kDiffMs[k], fs_); diff_[k].allocate(diffLen_[k] + 8); }
        maxMod_ = 0.0015 * fs_;
        for (int i = 0; i < N; ++i) {
            len_[i] = primeMs(kMs[i], fs_);
            dl_[i].allocate(len_[i] + static_cast<int>(2.0 * maxMod_) + 8);
        }
        for (auto& s : shifter_) s.prepare(fs_);
        for (int k = 0; k < 4; ++k) lfo_[k].prepare(fs_, kLfoHz[k], 0x1234567u * (k + 1) + 17u);
        attC_ = 1.0 - std::exp(-1.0 / (0.010 * fs_));
        relC_ = 1.0 - std::exp(-1.0 / (0.250 * fs_));
        fAttC_ = 1.0 - std::exp(-1.0 / (0.001 * fs_));
        fRelC_ = 1.0 - std::exp(-1.0 / (0.030 * fs_));
        sendC_ = 1.0 - std::exp(-1.0 / (0.005 * fs_));
        creamIn_.prepare(fs_); creamL_.prepare(fs_); creamR_.prepare(fs_);
        for (auto& f : shimmerLp_) f.setLowpass(fs_, 5200.0, 0.7071);
        reset();
    }

    void reset() noexcept override {
        pDecay_.snap(4.0); pBloom_.snap(0.5); pMod_.snap(0.4); pPitchMix_.snap(0.0);
        pHiCut_.snap(7000.0); pDyn_.snap(0.0); pMix_.snap(0.35);
        creamIn_.reset(); creamL_.reset(); creamR_.reset();
        for (auto& f : shimmerLp_) f.reset();
        for (auto& a : diff_) a.reset();
        for (int i = 0; i < N; ++i) { dl_[i].clear(); lpf_[i].reset(); }
        for (auto& s : shifter_) s.reset();
        for (int k = 0; k < 4; ++k) lfo_[k].reset(k * 0.25);
        env_ = envFast_ = 0.0; swellRamp_ = 1.0; armed_ = false; send_ = 1.0;
        ctr_ = 0;
        updateSlow();
    }

    void process(const float* inL, const float* inR, float* outL, float* outR, int n) noexcept override {
        ScopedDenormalGuard dg;
        const double ratio = interval_.load(std::memory_order_relaxed) > 0 ? 2.0 : 0.5;
        for (int i = 0; i < n; ++i) {
            const double decay = pDecay_.next(), bloom = pBloom_.next(), mod = pMod_.next();
            const double pmix = pPitchMix_.next(); pHiCut_.next();
            const double dyn = pDyn_.next(), mix = pMix_.next();
            if ((ctr_++ & 15) == 0) updateSlow();
            if ((ctr_ & 15) == 1) for (int c = 0; c < N; ++c) g_[c] = t60Gain(len_[c] + maxMod_, decay, fs_);

            const double dL = inL[i], dR = inR[i];
            const double m = 0.5 * (dL + dR);

            // ---- dynamics
            const double a = std::abs(m);
            env_ += (a > env_ ? attC_ : relC_) * (a - env_);
            envFast_ += (a > envFast_ ? fAttC_ : fRelC_) * (a - envFast_);
            const double level = std::clamp(env_ * 4.0, 0.0, 1.0);
            if (!armed_ && envFast_ > 2.0 * env_ + 1e-4) { armed_ = true; swellRamp_ = 0.0; }
            else if (armed_ && envFast_ < 1.2 * env_) armed_ = false;
            if (dyn > 0.0) swellRamp_ = std::min(1.0, swellRamp_ + 1.0 / ((0.05 + 1.95 * dyn) * fs_));
            double sendT = 1.0;
            if (dyn < 0.0) sendT = 1.0 - (-dyn) * 0.72 * level;
            else if (dyn > 0.0) sendT = (1.0 - 0.85 * dyn) + 0.85 * dyn * swellRamp_ * swellRamp_;
            send_ += sendC_ * (sendT - send_);

            // ---- diffusion
            const double gd = 0.35 + bloom * (0.78 - 0.35);
            double x = creamIn_.process(m * send_) + noise_.next();
            for (int k = 0; k < 6; ++k) x = diff_[k].process(x, diffLen_[k], gd);

            // ---- FDN
            std::array<double, N> v{}, w{};
            double lfoV[4];
            for (int k = 0; k < 4; ++k) lfoV[k] = lfo_[k].next();
            for (int c = 0; c < N; ++c) {
                const double lm = (c < 4) ? lfoV[c] : -lfoV[c - 4];
                v[c] = dl_[c].readHermite(len_[c] - 1.0 + maxMod_ + lm * mod * maxMod_);
            }
            for (int c = 0; c < 2; ++c) {
                const double sh = shimmerLp_[c].process(shifter_[c].process(v[c], ratio));
                v[c] = (1.0 - pmix) * v[c] + pmix * sh;
            }
            for (int c = 0; c < N; ++c) w[c] = lpf_[c].process(v[c]) * g_[c];
            hadamardInPlace(w);
            const double in = x * 0.4;
            for (int c = 0; c < N; ++c) dl_[c].push(softClip6dB(w[c] + in + noise_.next()));

            const double wL = creamL_.process(0.58 * (v[0] - v[2] + v[4] - v[6]));
            const double wR = creamR_.process(0.58 * (v[1] - v[3] + v[5] - v[7]));
            double dryG, wetG;
            rackParallelMix(mix, dryG, wetG);
            outL[i] = static_cast<float>(dL * dryG + wL * wetG);
            outR[i] = static_cast<float>(dR * dryG + wR * wetG);
        }
    }

private:
    static constexpr int N = 8;
    static constexpr std::array<double, N> kMs{50, 61, 73, 89, 103, 127, 151, 180};
    static constexpr std::array<double, 6> kDiffMs{4.1, 5.9, 7.3, 9.7, 12.3, 15.1};
    static constexpr std::array<double, 4> kLfoHz{0.13, 0.19, 0.27, 0.37};

    struct PitchShifter {  // dual-grain, Hann-windowed, 40 ms
        DelayLine buf;
        double W = 0.0, p = 0.0;
        void prepare(double fs) { W = 0.040 * fs; buf.allocate(static_cast<int>(W) + 16); }
        void reset() noexcept { buf.clear(); p = 0.0; }
        double process(double x, double ratio) noexcept {
            p += (1.0 - ratio) / W;
            while (p < 0.0) p += 1.0;
            while (p >= 1.0) p -= 1.0;
            const double p2 = p + 0.5 >= 1.0 ? p - 0.5 : p + 0.5;
            const double s1 = std::sin(kPi * p), s2 = std::sin(kPi * p2);
            const double y = buf.readHermite(2.0 + p * (W - 4.0)) * s1 * s1 +
                             buf.readHermite(2.0 + p2 * (W - 4.0)) * s2 * s2;
            buf.push(x);
            return y;
        }
    };

    struct HybridLFO {  // sine + 0.3 Hz low-passed noise
        SineLFO sine;
        OnePoleLP nlp;
        Xorshift32 rng;
        uint32_t seed = 1;
        void prepare(double fs, double hz, uint32_t sd) {
            sine.prepare(fs); sine.setRate(hz); nlp.setCutoff(0.3, fs); seed = sd ? sd : 1u;
        }
        void reset(double ph) noexcept { sine.reset(ph); nlp.reset(); rng.s = seed; }
        double next() noexcept {
            const double nz = std::clamp(nlp.process(rng.nextBipolar()) * 8.0, -1.0, 1.0);
            return 0.7 * sine.next() + 0.3 * nz;
        }
    };

    void updateSlow() noexcept { for (auto& f : lpf_) f.setLowpass(fs_, pHiCut_.current, 0.7071); }
    std::array<SmoothedParam*, 7> params() noexcept { return {&pDecay_, &pBloom_, &pMod_, &pPitchMix_, &pHiCut_, &pDyn_, &pMix_}; }

    double fs_ = 48000.0, maxMod_ = 0.0;
    unsigned ctr_ = 0;
    SmoothedParam pDecay_, pBloom_, pMod_, pPitchMix_, pHiCut_, pDyn_, pMix_;
    std::atomic<int> interval_{12};
    std::array<Allpass, 6> diff_;
    std::array<int, 6> diffLen_{};
    std::array<DelayLine, N> dl_;
    std::array<int, N> len_{};
    std::array<double, N> g_{};
    std::array<Biquad, N> lpf_;
    std::array<PitchShifter, 2> shifter_;
    std::array<Biquad, 2> shimmerLp_;
    CreamInput creamIn_;
    CreamOutput creamL_, creamR_;
    std::array<HybridLFO, 4> lfo_;
    DenormalNoise noise_;
    double attC_ = 0, relC_ = 0, fAttC_ = 0, fRelC_ = 0, sendC_ = 0;
    double env_ = 0, envFast_ = 0, swellRamp_ = 1, send_ = 1;
    bool armed_ = false;
};

}  // namespace sgdsp
