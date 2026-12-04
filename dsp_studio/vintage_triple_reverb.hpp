#pragma once
// VintageTripleReverbEffect — Golden Reverberator-style: Spring65 / Plate140 / Hall224.
#include "dsp_common.hpp"

namespace sgdsp {

class VintageTripleReverbEffect final : public IDspEffect {
public:
    void setParameters(int mode, float preDelayMs, float decaySec, float dampingHz, float modDepth, float mix) noexcept {
        mode_.store(std::clamp(mode, 0, 2), std::memory_order_relaxed);
        pPre_.setTarget(std::clamp<double>(preDelayMs, 0.0, 200.0));
        pDecay_.setTarget(std::clamp<double>(decaySec, 0.2, 12.0));
        pDamp_.setTarget(std::clamp<double>(dampingHz, 1000.0, 16000.0));
        pMod_.setTarget(std::clamp<double>(modDepth, 0.0, 1.0));
        pMix_.setTarget(std::clamp<double>(mix, 0.0, 1.0));
    }

    void prepare(double sampleRate, int /*maxBlockSize*/) override {
        fs_ = sampleRate;
        for (auto* p : params()) p->prepare(fs_, 15.0);
        preDelay_.allocate(msToSamples(210.0, fs_) + 8);
        spring_.prepare(fs_); plate_.prepare(fs_); hall_.prepare(fs_);
        creamIn_.prepare(fs_); creamL_.prepare(fs_); creamR_.prepare(fs_);
        fadeStep_ = 1.0 / (0.030 * fs_);
        reset();
    }

    void reset() noexcept override {
        pPre_.snap(10.0); pDecay_.snap(2.5); pDamp_.snap(7000.0); pMod_.snap(0.3); pMix_.snap(0.3);
        preDelay_.clear();
        creamIn_.reset(); creamL_.reset(); creamR_.reset();
        spring_.reset(); plate_.reset(); hall_.reset();
        activeMode_ = mode_.load(std::memory_order_relaxed);
        modeFade_ = 1.0;
        ctr_ = 0;
    }

    void process(const float* inL, const float* inR, float* outL, float* outR, int n) noexcept override {
        ScopedDenormalGuard dg;
        for (int i = 0; i < n; ++i) {
            const double pre = pPre_.next(), decay = pDecay_.next(), damp = pDamp_.next();
            const double mod = pMod_.next(), mix = pMix_.next();
            const bool slow = (ctr_++ & 15) == 0;

            const int req = mode_.load(std::memory_order_relaxed);
            if (req != activeMode_) {
                modeFade_ -= fadeStep_;
                if (modeFade_ <= 0.0) {
                    modeFade_ = 0.0;
                    activeMode_ = req;
                    if (req == 0) spring_.reset(); else if (req == 1) plate_.reset(); else hall_.reset();
                }
            } else {
                modeFade_ = std::min(1.0, modeFade_ + fadeStep_);
            }

            const double dL = inL[i], dR = inR[i];
            const double m = 0.5 * (dL + dR);
            const double extra = activeMode_ == 1 ? 0.5 : 0.0;  // Plate140 intrinsic <1 ms
            const double xr = preDelay_.readHermite(std::max(1.0, (pre + extra) * 0.001 * fs_));
            preDelay_.push(m);
            // Spring keeps its full-band "drip" transient; Plate/Hall get the creamy tank feed.
            const double xc = creamIn_.process(xr);
            const double x = activeMode_ == 0 ? xr : xc;

            double wL = 0.0, wR = 0.0;
            switch (activeMode_) {
                case 0: spring_.process(x, decay, damp, mod, slow, wL, wR); break;
                case 1: plate_.process(x, decay, damp, mod, slow, wL, wR); break;
                default: hall_.process(x, decay, damp, mod, slow, wL, wR); break;
            }
            wL = creamL_.process(wL * 1.15) * modeFade_; wR = creamR_.process(wR * 1.15) * modeFade_;
            const double dryG = (mix <= 0.5) ? 1.0 : std::cos((mix - 0.5) * kPi);
            const double wetG = std::sin(mix * 0.5 * kPi);
            outL[i] = static_cast<float>(dL * dryG + wL * wetG);
            outR[i] = static_cast<float>(dR * dryG + wR * wetG);
        }
    }

private:
    // ------------------------------------------------------------ Spring65
    struct SpringEngine {
        static constexpr int kAp = 24;
        static constexpr double kA = 0.68;
        double fs = 48000.0, maxMod = 0.0;
        std::array<double, kAp> x1{}, y1{};
        std::array<DelayLine, 2> dl;
        std::array<double, 2> len{};
        std::array<SineLFO, 2> lfo;
        std::array<Biquad, 2> hpf, lpf;
        std::array<OnePoleLP, 2> damp;
        std::array<double, 2> y{};
        DenormalNoise noise;

        void prepare(double sr) {
            fs = sr; maxMod = 0.0004 * fs;
            const double ms[2] = {37.0, 43.0}, hz[2] = {0.9, 1.13};
            for (int k = 0; k < 2; ++k) {
                len[k] = msToSamples(ms[k], fs);
                dl[k].allocate(static_cast<int>(len[k] + 2.0 * maxMod) + 8);
                lfo[k].prepare(fs); lfo[k].setRate(hz[k]);
                hpf[k].setHighpass(fs, 140.0, 0.7071);
                lpf[k].setLowpass(fs, 4200.0, 0.7071);
            }
        }
        void reset() noexcept {
            x1.fill(0.0); y1.fill(0.0); y.fill(0.0);
            for (int k = 0; k < 2; ++k) { dl[k].clear(); lfo[k].reset(k * 0.37); hpf[k].reset(); lpf[k].reset(); damp[k].reset(); }
        }
        void process(double in, double t60, double dampHz, double mod, bool, double& wl, double& wr) noexcept {
            double d = in;  // 24x first-order allpass dispersion (drip/chirp)
            for (int k = 0; k < kAp; ++k) {
                const double o = kA * d + x1[k] - kA * y1[k];
                x1[k] = d; y1[k] = o; d = o;
            }
            d *= 0.5;
            for (int k = 0; k < 2; ++k) {
                damp[k].setCutoff(dampHz, fs);
                y[k] = dl[k].readHermite(len[k] - 1.0 + maxMod + lfo[k].next() * mod * maxMod);
            }
            double push[2];
            for (int k = 0; k < 2; ++k) {
                const double src = y[1 - k];  // cross feedback
                double f = damp[1 - k].process(lpf[1 - k].process(hpf[1 - k].process(src)));
                f = std::tanh(1.2 * f) / 1.2;
                // Flat Butterworth LPF -> exact t60 decay (was * 0.83 which killed Spring65 tail to 0.2s!)
                f *= std::min(0.995, t60Gain(len[1 - k] + maxMod, t60, fs));
                push[k] = softClip6dB(d + f + noise.next());
            }
            dl[0].push(push[0]); dl[1].push(push[1]);
            wl = softClip6dB(y[0] * 1.6); wr = softClip6dB(y[1] * 1.6);
        }
    };

    // ------------------------------------------------------------ Plate140
    struct PlateEngine {
        static constexpr std::array<double, 4> kDiffMs{4.3, 3.1, 11.2, 8.1};
        double fs = 48000.0, maxMod = 0.0;
        std::array<Allpass, 4> diff;
        std::array<int, 4> diffLen{};
        std::array<Allpass, 2> ap;
        std::array<double, 2> apLen{};
        std::array<DelayLine, 2> dl;
        std::array<int, 2> len{};
        std::array<Biquad, 2> shelf, presence;
        std::array<SineLFO, 2> lfo;
        std::array<double, 2> fb{};
        std::array<int, 6> taps{};
        DenormalNoise noise;

        void prepare(double sr) {
            fs = sr; maxMod = 0.0005 * fs;
            for (int k = 0; k < 4; ++k) { diffLen[k] = msToSamples(kDiffMs[k], fs); diff[k].allocate(diffLen[k] + 8); }
            const double apMs[2] = {27.1, 33.7}, dMs[2] = {97.0, 113.0};
            for (int k = 0; k < 2; ++k) {
                apLen[k] = msToSamples(apMs[k], fs);
                ap[k].allocate(static_cast<int>(apLen[k] + 2.0 * maxMod) + 8);
                len[k] = msToSamples(dMs[k], fs); dl[k].allocate(len[k] + 8);
                lfo[k].prepare(fs); lfo[k].setRate(0.8);
                presence[k].setPeak(fs, 2500.0, 0.8, 1.5);
            }
            auto s = [&](double ms) { return msToSamples(ms, fs); };
            taps = {s(13.1), s(61.7), s(29.3), s(17.9), s(71.3), s(41.1)};
        }
        void reset() noexcept {
            for (auto& d : diff) d.reset();
            for (int k = 0; k < 2; ++k) { ap[k].reset(); dl[k].clear(); shelf[k].reset(); presence[k].reset(); lfo[k].reset(k * 0.25); fb[k] = 0.0; }
        }
        void process(double in, double t60, double dampHz, double mod, bool slow, double& wl, double& wr) noexcept {
            if (slow) for (auto& s : shelf) s.setHighShelf(fs, dampHz, 0.7071, -1.5);
            double v = in + noise.next();
            for (int k = 0; k < 4; ++k) v = diff[k].process(v, diffLen[k], 0.78);
            const double prev[2] = {fb[0], fb[1]};
            for (int k = 0; k < 2; ++k) {
                double s = v + prev[1 - k] + noise.next();
                s = ap[k].process(s, apLen[k] + maxMod + lfo[k].next() * mod * maxMod, -0.6);
                const double o = dl[k].readInt(len[k] - 1);
                dl[k].push(softClip6dB(s));
                const double g = t60Gain(apLen[k] + maxMod + len[k], t60, fs);
                fb[k] = softClip6dB(shelf[k].process(o) * g);
            }
            wl = softClip6dB(presence[0].process(1.15 * (dl[0].readInt(taps[0]) + dl[0].readInt(taps[1]) - dl[1].readInt(taps[2]))));
            wr = softClip6dB(presence[1].process(1.15 * (dl[1].readInt(taps[3]) + dl[1].readInt(taps[4]) - dl[0].readInt(taps[5]))));
        }
    };

    // ------------------------------------------------------------ Hall224
    struct HallEngine {
        static constexpr int N = 4;
        static constexpr std::array<double, N> kMs{71, 89, 107, 131};
        double fs = 48000.0, maxMod = 0.0;
        std::array<DelayLine, N> dl;
        std::array<int, N> len{};
        std::array<SineLFO, N> lfo;
        std::array<OnePoleLP, N> split, damp;
        std::array<Biquad, 2> conv2;   // 3rd-order Butterworth @ 8.5 kHz = biquad(Q=1) + one-pole
        std::array<OnePoleLP, 2> conv1;
        std::array<Allpass, 4> diff;
        std::array<int, 4> dLen{};
        DenormalNoise noise;

        void prepare(double sr) {
            fs = sr; maxMod = 0.001 * fs;
            static constexpr double kDiffMs[4] = {4.3, 6.1, 9.7, 13.9};
            for (int k = 0; k < 4; ++k) { dLen[k] = msToSamples(kDiffMs[k], fs); diff[k].allocate(dLen[k] + 8); }
            for (int i = 0; i < N; ++i) {
                len[i] = primeMs(kMs[i], fs);
                dl[i].allocate(len[i] + static_cast<int>(2.0 * maxMod) + 8);
                lfo[i].prepare(fs); lfo[i].setRate(0.4);
                split[i].setCutoff(600.0, fs);
            }
            for (int k = 0; k < 2; ++k) { conv2[k].setLowpass(fs, 8500.0, 1.0); conv1[k].setCutoff(8500.0, fs); }
        }
        void reset() noexcept {
            for (auto& d : diff) d.reset();
            for (int i = 0; i < N; ++i) { dl[i].clear(); lfo[i].reset(i * 0.25); split[i].reset(); damp[i].reset(); }
            for (int k = 0; k < 2; ++k) { conv2[k].reset(); conv1[k].reset(); }
        }
        void process(double in, double t60, double dampHz, double mod, bool, double& wl, double& wr) noexcept {
            for (int k = 0; k < 4; ++k) in = diff[k].process(in, dLen[k], 0.65);
            std::array<double, N> v{}, h{};
            for (int i = 0; i < N; ++i) {
                v[i] = dl[i].readHermite(len[i] - 1.0 + maxMod + lfo[i].next() * mod * maxMod);
                const double L = len[i] + maxMod;
                const double lo = split[i].process(v[i]), hi = v[i] - lo;
                damp[i].setCutoff(dampHz, fs);
                h[i] = damp[i].process(lo * t60Gain(L, 1.25 * t60, fs) + hi * t60Gain(L, t60, fs));
            }
            hadamardInPlace(h);
            for (int i = 0; i < N; ++i) dl[i].push(softClip6dB(h[i] + in * 0.5 + noise.next()));
            wl = softClip6dB(conv1[0].process(conv2[0].process(1.15 * (v[0] - v[2]))));
            wr = softClip6dB(conv1[1].process(conv2[1].process(1.15 * (v[1] - v[3]))));
        }
    };

    std::array<SmoothedParam*, 5> params() noexcept { return {&pPre_, &pDecay_, &pDamp_, &pMod_, &pMix_}; }

    double fs_ = 48000.0, modeFade_ = 1.0, fadeStep_ = 0.0;
    int activeMode_ = 1;
    unsigned ctr_ = 0;
    std::atomic<int> mode_{1};
    SmoothedParam pPre_, pDecay_, pDamp_, pMod_, pMix_;
    DelayLine preDelay_;
    CreamInput creamIn_;
    CreamOutput creamL_, creamR_;
    SpringEngine spring_;
    PlateEngine plate_;
    HallEngine hall_;
};

}  // namespace sgdsp
