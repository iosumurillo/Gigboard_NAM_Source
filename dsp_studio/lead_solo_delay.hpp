#pragma once
// Modern Studio Rack Lead / Solo Delay (Petrucci / Lukather / Andy Timmons inspired)
// Dual-tap stereo/ping-pong + transparent wet-return dynamic ducking +
// 2nd-order Butterworth Lo/Hi Cut feedback shaping + quadrature pitch-drift chorus +
// subtle 2-stage allpass halo smear + dry-preserving mix.
#include "dsp_common.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace sgdsp {

class LeadSoloDelayEffect : public IDspEffect {
public:
    struct Parameters {
        double delayMs = 420.0;        // [40 .. 1500] ms primary delay
        bool pingPong = true;          // true = Ping-Pong L->R->L, false = Dual-Stereo parallel
        double feedback = 0.42;        // [0.0 .. 0.92]
        double ratio = 0.75;           // [0.50 .. 1.00] right-tap ratio (0.75 = dotted-8th)
        double modDepth = 0.28;        // [0.0 .. 1.0] -> 0 .. 2.2 ms quadrature chorus drift
        double loCutHz = 180.0;        // [60 .. 800] Hz 2nd-order Butterworth HPF
        double hiCutHz = 3800.0;       // [1500 .. 10000] Hz 2nd-order Butterworth LPF
        double ducking = 0.45;         // [0.0 .. 1.0] -> 0 .. -15 dB smooth wet-return ducking
        double haloSmear = 0.25;       // [0.0 .. 1.0] -> 0 .. 45% 2-stage allpass tail cushion
        double duckReleaseMs = 180.0;  // [80 .. 450] ms release time
        double mix = 0.32;             // [0.0 .. 1.0] dry-preserving mix
    };

    void prepare(double sampleRate, int /*maxBlockSize*/) override {
        fs_ = std::max(8000.0, sampleRate);
        maxDelaySamples_ = static_cast<int>(1.60 * fs_) + 32;
        dlL_.allocate(maxDelaySamples_);
        dlR_.allocate(maxDelaySamples_);

        for (int k = 0; k < 2; ++k) {
            apLenL_[k] = msToSamples(kApMsL[k], fs_);
            apLenR_[k] = msToSamples(kApMsR[k], fs_);
            apL_[k].allocate(apLenL_[k] + 8);
            apR_[k].allocate(apLenR_[k] + 8);
        }

        lfoL_.prepare(fs_);
        lfoR_.prepare(fs_);
        lfoL_.setRate(0.55);
        lfoR_.setRate(0.55);

        for (auto* p : params()) p->prepare(fs_, 18.0);
        pDelay_.snap(420.0);
        pFbk_.snap(0.42);
        pRatio_.snap(0.75);
        pMod_.snap(0.28);
        pLo_.snap(180.0);
        pHi_.snap(3800.0);
        pDuck_.snap(0.45);
        pHalo_.snap(0.25);
        pRel_.snap(180.0);
        pMix_.snap(0.32);
        pingPong_.store(true, std::memory_order_relaxed);

        creamIn_.prepare(fs_);
        creamOutL_.prepare(fs_);
        creamOutR_.prepare(fs_);
        reset();
    }

    void setParameters(const Parameters& p) noexcept {
        pDelay_.setTarget(std::clamp(p.delayMs, 40.0, 1500.0));
        pingPong_.store(p.pingPong, std::memory_order_relaxed);
        pFbk_.setTarget(std::clamp(p.feedback, 0.0, 0.92));
        pRatio_.setTarget(std::clamp(p.ratio, 0.50, 1.00));
        pMod_.setTarget(std::clamp(p.modDepth, 0.0, 1.0));
        pLo_.setTarget(std::clamp(p.loCutHz, 60.0, 800.0));
        pHi_.setTarget(std::clamp(p.hiCutHz, 1500.0, 10000.0));
        pDuck_.setTarget(std::clamp(p.ducking, 0.0, 1.0));
        pHalo_.setTarget(std::clamp(p.haloSmear, 0.0, 1.0));
        pRel_.setTarget(std::clamp(p.duckReleaseMs, 80.0, 450.0));
        pMix_.setTarget(std::clamp(p.mix, 0.0, 1.0));
    }

    void reset() noexcept override {
        dlL_.clear();
        dlR_.clear();
        for (int k = 0; k < 2; ++k) {
            apL_[k].reset();
            apR_[k].reset();
        }
        hpL_.reset();
        hpR_.reset();
        lpL_.reset();
        lpR_.reset();
        lfoL_.reset(0.0);
        lfoR_.reset(0.25);
        env_ = 0.0;
        duckGain_ = 1.0;
        ctr_ = 0;
        creamIn_.reset();
        creamOutL_.reset();
        creamOutR_.reset();
        updateSlow();
    }

    void process(const float* inL, const float* inR, float* outL, float* outR,
                 int numSamples) noexcept override {
        ScopedDenormalGuard guard;
        const bool pp = pingPong_.load(std::memory_order_relaxed);
        const double maxTap = static_cast<double>(maxDelaySamples_ - 16);
        const double maxModSamp = 0.0022 * fs_;

        for (int i = 0; i < numSamples; ++i) {
            if ((ctr_++ & 31u) == 0u) updateSlow();

            const double delayMs = pDelay_.next();
            const double fbk = pFbk_.next();
            const double ratio = pRatio_.next();
            const double mod = pMod_.next();
            const double duck = pDuck_.next();
            const double halo = pHalo_.next();
            const double mix = pMix_.next();
            (void)pLo_.next();
            (void)pHi_.next();
            (void)pRel_.next();

            const double dL = inL[i];
            const double dR = inR ? inR[i] : dL;

            // Transparent program-dependent dynamic ducking on dry guitar sidechain
            const double peakIn = std::max(std::abs(dL), std::abs(dR));
            const double ec = (peakIn > env_) ? attCoeff_ : relCoeff_;
            env_ += ec * (peakIn - env_);
            const double lvl = std::min(1.0, env_ / 0.10);  // -20 dBFS knee
            const double targetDb = -15.0 * duck * lvl;
            const double targetGain = std::pow(10.0, targetDb / 20.0);
            duckGain_ += 0.004 * (targetGain - duckGain_);

            // Quadrature pitch-drift chorus modulation on read taps
            const double modL = lfoL_.next() * mod * maxModSamp;
            const double modR = lfoR_.next() * mod * maxModSamp;
            const double tL = std::clamp(delayMs * 0.001 * fs_ + modL, 8.0, maxTap);
            const double effRatio = (!pp && ratio > 0.96) ? 1.012 : ratio;
            const double tR = std::clamp(delayMs * effRatio * 0.001 * fs_ + modR, 8.0, maxTap);

            const double tapL = dlL_.readHermite(tL);
            const double tapR = dlR_.readHermite(tR);

            // Studio analog-voiced feedback loop (HPF -> LPF)
            const double fbL = lpL_.process(hpL_.process(tapL));
            const double fbR = lpR_.process(hpR_.process(tapR));

            if (pp) {
                const double monoIn = creamIn_.process(0.5 * (dL + dR));
                dlL_.push(softClip6dB(monoIn + fbk * fbR + noise_.next()));
                dlR_.push(softClip6dB(fbk * fbL + noise_.next()));
            } else {
                const double inMonoDiff = creamIn_.process(0.5 * (dL + dR)) - 0.5 * (dL + dR);
                dlL_.push(softClip6dB(dL + inMonoDiff + fbk * fbL + noise_.next()));
                dlR_.push(softClip6dB(dR + inMonoDiff + fbk * fbR + noise_.next()));
            }

            // Optional 2-stage allpass halo smear for creamy lead cushion
            double smL = fbL, smR = fbR;
            for (int k = 0; k < 2; ++k) {
                smL = apL_[k].process(smL, apLenL_[k], 0.52);
                smR = apR_[k].process(smR, apLenR_[k], 0.52);
            }
            const double haloAmt = 0.45 * halo;
            const double retL = (1.0 - haloAmt) * fbL + haloAmt * smL;
            const double retR = (1.0 - haloAmt) * fbR + haloAmt * smR;

            const double wL = creamOutL_.process(retL * duckGain_);
            const double wR = creamOutR_.process(retR * duckGain_);

            // Dry-preserving mix law: 100% pure solo tone up to Mix = 50%
            const double dryG = (mix <= 0.5) ? 1.0 : std::cos((mix - 0.5) * kPi);
            const double wetG = std::sin(mix * 0.5 * kPi);
            outL[i] = static_cast<float>(dL * dryG + wL * wetG);
            outR[i] = static_cast<float>(dR * dryG + wR * wetG);
        }
    }

private:
    static constexpr std::array<double, 2> kApMsL{7.3, 13.1};
    static constexpr std::array<double, 2> kApMsR{8.9, 15.7};

    void updateSlow() noexcept {
        hpL_.setHighpass(fs_, pLo_.current, 0.7071);
        hpR_.setHighpass(fs_, pLo_.current, 0.7071);
        lpL_.setLowpass(fs_, pHi_.current, 0.7071);
        lpR_.setLowpass(fs_, pHi_.current, 0.7071);
        attCoeff_ = 1.0 - std::exp(-1.0 / (0.004 * fs_));
        relCoeff_ = 1.0 - std::exp(-1.0 / (std::max(0.05, pRel_.current * 0.001) * fs_));
    }

    std::array<SmoothedParam*, 10> params() noexcept {
        return {&pDelay_, &pFbk_, &pRatio_, &pMod_, &pLo_, &pHi_, &pDuck_, &pHalo_, &pRel_, &pMix_};
    }

    double fs_ = 48000.0;
    int maxDelaySamples_ = 76832;
    double attCoeff_ = 0.005, relCoeff_ = 0.0001;
    double env_ = 0.0, duckGain_ = 1.0;
    unsigned ctr_ = 0;
    std::atomic<bool> pingPong_{true};

    SmoothedParam pDelay_, pFbk_, pRatio_, pMod_, pLo_, pHi_, pDuck_, pHalo_, pRel_, pMix_;
    DelayLine dlL_, dlR_;
    std::array<Allpass, 2> apL_, apR_;
    std::array<int, 2> apLenL_{}, apLenR_{};
    Biquad hpL_, hpR_, lpL_, lpR_;
    SineLFO lfoL_, lfoR_;
    CreamInput creamIn_;
    CreamOutput creamOutL_, creamOutR_;
    DenormalNoise noise_;
};

}  // namespace sgdsp
