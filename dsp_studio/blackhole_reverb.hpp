#pragma once
// BlackholeReverbEffect — Eventide Blackhole-style: extreme diffusion, 12ch orthogonal FDN
// (Hadamard blocks + Givens rotations), gravity (decay -> freeze / reverse swell), in-loop shelves.
#include "dsp_common.hpp"

namespace sgdsp {

class BlackholeReverbEffect final : public IDspEffect {
public:
    void setParameters(float preDelayMs, float gravity, float size, float modDepth, float modRate,
                       float lowLevelDb, float highLevelDb, float mix) noexcept {
        pPre_.setTarget(std::clamp<double>(preDelayMs, 0.0, 500.0));
        pGrav_.setTarget(std::clamp<double>(gravity, -1.0, 1.0));
        pSize_.setTarget(std::clamp<double>(size, 0.0, 1.0));
        pMod_.setTarget(std::clamp<double>(modDepth, 0.0, 1.0));
        pRate_.setTarget(std::clamp<double>(modRate, 0.05, 5.0));
        pLow_.setTarget(std::clamp<double>(lowLevelDb, -12.0, 12.0));
        pHigh_.setTarget(std::clamp<double>(highLevelDb, -12.0, 12.0));
        pMix_.setTarget(std::clamp<double>(mix, 0.0, 1.0));
    }

    void prepare(double sampleRate, int /*maxBlockSize*/) override {
        fs_ = sampleRate;
        for (auto* p : params()) p->prepare(fs_, 15.0);
        preDelay_.allocate(msToSamples(510.0, fs_) + 8);
        for (int k = 0; k < 6; ++k) { diffLen_[k] = msToSamples(kDiffMs[k], fs_); diff_[k].allocate(diffLen_[k] + 8); }
        maxMod_ = 0.002 * fs_;
        for (int i = 0; i < N; ++i) {
            baseLen_[i] = primeMs(kMs[i], fs_);
            dl_[i].allocate(baseLen_[i] + static_cast<int>(2.0 * maxMod_) + 16);
        }
        for (auto& l : lfo_) l.prepare(fs_);
        for (auto& d : damp_) d.setCutoff(5800.0, fs_);  // in-loop HF decay (was missing -> metallic/harsh tail)
        creamIn_.prepare(fs_); creamL_.prepare(fs_); creamR_.prepare(fs_);
        const double th[3] = {0.6155, 0.7854, 0.4636};
        for (int k = 0; k < 3; ++k) { gc_[k] = std::cos(th[k]); gs_[k] = std::sin(th[k]); }
        reset();
    }

    void reset() noexcept override {
        pPre_.snap(0.0); pGrav_.snap(0.5); pSize_.snap(0.7); pMod_.snap(0.3); pRate_.snap(0.4);
        pLow_.snap(0.0); pHigh_.snap(-2.0); pMix_.snap(0.5);
        preDelay_.clear();
        creamIn_.reset(); creamL_.reset(); creamR_.reset();
        for (auto& d : damp_) d.reset();
        for (auto& a : diff_) a.reset();
        for (int i = 0; i < N; ++i) { dl_[i].clear(); lowSh_[i].reset(); highSh_[i].reset(); }
        for (int k = 0; k < 6; ++k) lfo_[k].reset(k / 6.0);
        ctr_ = 0;
        updateSlow();
    }

    void process(const float* inL, const float* inR, float* outL, float* outR, int n) noexcept override {
        ScopedDenormalGuard dg;
        for (int i = 0; i < n; ++i) {
            const double pre = pPre_.next(), grav = pGrav_.next(), size = pSize_.next();
            const double mod = pMod_.next(); pRate_.next(); pLow_.next(); pHigh_.next();
            const double mix = pMix_.next();
            if ((ctr_++ & 15) == 0) updateSlow();

            const double dL = inL[i], dR = inR[i];
            const double m = 0.5 * (dL + dR);
            double x = creamIn_.process(preDelay_.readHermite(std::max(1.0, pre * 0.001 * fs_)));
            preDelay_.push(m);
            x += noise_.next();
            for (int k = 0; k < 6; ++k) x = diff_[k].process(x, diffLen_[k], 0.72);

            // ---- gravity -> decay
            const double scale = 0.3 + 0.7 * size;
            bool freeze = false;
            double t60 = 1.0, inGain = 1.0;
            if (grav >= 0.98) { freeze = true; inGain = std::max(0.0, 1.0 - (grav - 0.98) / 0.02); }
            else if (grav >= 0.0) t60 = std::pow(100.0, grav / 0.98);
            else t60 = 1.0 + 2.0 * (-grav);

            // ---- read tank
            std::array<double, N> L{}, v{}, x12{};
            double lfoV[6];
            for (int k = 0; k < 6; ++k) lfoV[k] = lfo_[k].next();
            for (int c = 0; c < N; ++c) {
                L[c] = baseLen_[c] * scale;
                const double lm = c < 6 ? lfoV[c] : -lfoV[c - 6];
                v[c] = dl_[c].readHermite(L[c] - 1.0 + maxMod_ + lm * mod * maxMod_);
                const double gD = freeze ? 0.9999 : t60Gain(L[c] + maxMod_, t60, fs_);
                const double sh = highSh_[c].process(lowSh_[c].process(v[c]));
                const double dmp = damp_[c].process(sh);
                x12[c] = (freeze ? sh : dmp) * (gD * eqComp_);  // Freeze must be lossless: skip HF damping
            }
            mix12(x12);
            const double feed = x * 0.3 * inGain;
            for (int c = 0; c < N; ++c) dl_[c].push(softClip6dB(x12[c] + feed + noise_.next()));

            // ---- gravity-weighted output taps (negative gravity = reverse swell)
            static constexpr double kF[4] = {0.23, 0.47, 0.71, 0.94};
            static constexpr double kWN[4] = {1.0, 0.7, 0.45, 0.25};
            static constexpr double kWR[4] = {0.25, 0.45, 0.7, 1.0};
            const double rev = grav < 0.0 ? -grav : 0.0;
            double w[4];
            for (int k = 0; k < 4; ++k) w[k] = (1.0 - rev) * kWN[k] + rev * kWR[k];
            double wL = 0.0, wR = 0.0;
            for (int c = 0; c < N; ++c) {
                double ts = 0.0;
                for (int k = 0; k < 4; ++k) ts += w[k] * dl_[c].readHermite(kF[k] * L[c]);
                const double sgn = ((c >> 1) & 1) ? -1.0 : 1.0;  // c%4 in {0,1} -> +, {2,3} -> -
                if (c & 1) wR += sgn * ts; else wL += sgn * ts;
            }
            wL = creamL_.process(wL * 0.36); wR = creamR_.process(wR * 0.36);
            // Dry-preserving ambient mix so Blackhole never swallows the dry guitar at 25..55% Mix
            const double dryG = (mix <= 0.5) ? 1.0 : std::cos((mix - 0.5) * kPi);
            const double wetG = std::sin(mix * 0.5 * kPi);
            outL[i] = static_cast<float>(dL * dryG + wL * wetG);
            outR[i] = static_cast<float>(dR * dryG + wR * wetG);
        }
    }

private:
    static constexpr int N = 12;
    static constexpr std::array<double, N> kMs{80, 97, 113, 131, 149, 167, 181, 199, 223, 241, 263, 290};
    static constexpr std::array<double, 6> kDiffMs{11, 17, 23, 29, 34, 39};

    void mix12(std::array<double, N>& x) const noexcept {
        for (int gIdx = 0; gIdx < 3; ++gIdx) {  // 3 Hadamard 4x4 blocks
            std::array<double, 4> b{x[4 * gIdx], x[4 * gIdx + 1], x[4 * gIdx + 2], x[4 * gIdx + 3]};
            hadamardInPlace(b);
            for (int j = 0; j < 4; ++j) x[4 * gIdx + j] = b[j];
        }
        auto rot = [](double& a, double& b, double c, double s) noexcept {
            const double na = c * a - s * b, nb = s * a + c * b; a = na; b = nb;
        };
        for (int j = 0; j < 4; ++j) {  // Givens rotations across blocks
            rot(x[j], x[4 + j], gc_[0], gs_[0]);
            rot(x[4 + j], x[8 + j], gc_[1], gs_[1]);
            rot(x[j], x[8 + j], gc_[2], gs_[2]);
        }
        std::array<double, N> y{};
        for (int c = 0; c < N; ++c) y[c] = x[(c + 5) % N];  // permutation
        x = y;
    }

    void updateSlow() noexcept {
        const double lo = pLow_.current * 0.1, hi = pHigh_.current * 0.1;  // per-pass = 1/10 knob
        for (int c = 0; c < N; ++c) {
            lowSh_[c].setLowShelf(fs_, 200.0, 0.7071, lo);
            highSh_[c].setHighShelf(fs_, 4500.0, 0.7071, hi);
        }
        eqComp_ = 1.0 / std::pow(10.0, std::max(0.0, std::max(lo, hi)) / 20.0);
        for (int k = 0; k < 6; ++k) lfo_[k].setRate(pRate_.current * (1.0 + 0.13 * k));
    }
    std::array<SmoothedParam*, 8> params() noexcept { return {&pPre_, &pGrav_, &pSize_, &pMod_, &pRate_, &pLow_, &pHigh_, &pMix_}; }

    double fs_ = 48000.0, maxMod_ = 0.0, eqComp_ = 1.0;
    unsigned ctr_ = 0;
    SmoothedParam pPre_, pGrav_, pSize_, pMod_, pRate_, pLow_, pHigh_, pMix_;
    DelayLine preDelay_;
    std::array<Allpass, 6> diff_;
    std::array<int, 6> diffLen_{};
    std::array<DelayLine, N> dl_;
    std::array<int, N> baseLen_{};
    std::array<Biquad, N> lowSh_, highSh_;
    std::array<OnePoleLP, N> damp_;
    CreamInput creamIn_;
    CreamOutput creamL_, creamR_;
    std::array<SineLFO, 6> lfo_;
    double gc_[3]{}, gs_[3]{};
    DenormalNoise noise_;
};

}  // namespace sgdsp
