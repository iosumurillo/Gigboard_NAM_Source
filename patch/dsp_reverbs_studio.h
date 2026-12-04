#pragma once
// HeadRush Gigboard Evil-ABI wrapper for the 5 studio-grade C++20 reverbs:
//   BigSky MX (DualHybridReverbEffect), MercuryX (MercuryDynamicReverbEffect),
//   Golden Verb (VintageTripleReverbEffect), Ventris Dual (DualSpilloverReverbEffect),
//   Blackhole (BlackholeReverbEffect).
// Drafted via z4-local-executor, audited & hardened for in-place/mono-in/trails/BSS safety.

#include <algorithm>
#include <cstring>

#include "../dsp_studio/ambient_clean_reverb.hpp"
#include "../dsp_studio/blackhole_reverb.hpp"
#include "../dsp_studio/dual_hybrid_reverb.hpp"
#include "../dsp_studio/dual_spillover_reverb.hpp"
#include "../dsp_studio/lead_solo_delay.hpp"
#include "../dsp_studio/mercury_dynamic_reverb.hpp"
#include "../dsp_studio/vintage_triple_reverb.hpp"
#include "dsp_common.h"

namespace hr_dsp {

template <typename FxT>
class ReverbInstanceBase {
public:
    static constexpr int kChunk = 1024;
    FxT fx_;
    double prepared_fs_ = 0.0;
    bool was_bypassed_ = true;
    int fade_pos_ = 64;
    float dry_l_[kChunk];
    float dry_r_[kChunk];
    float wet_l_[kChunk];
    float wet_r_[kChunk];
    float zero_[kChunk];

    // Non-constexpr user ctor keeps large static InstancePools in .bss (NOBITS), not .data.
    ReverbInstanceBase() {
        std::memset(dry_l_, 0, sizeof(dry_l_));
        std::memset(dry_r_, 0, sizeof(dry_r_));
        std::memset(wet_l_, 0, sizeof(wet_l_));
        std::memset(wet_r_, 0, sizeof(wet_r_));
        std::memset(zero_, 0, sizeof(zero_));
    }

    void ensure_prepared(double fs) noexcept {
        if (prepared_fs_ <= 0.0) {
            fx_.prepare(fs, kChunk);
            prepared_fs_ = fs;
        }
    }

    void prewarm(double fs = 48000.0) {
        ensure_prepared(fs);
    }

    void reset() noexcept {
        if (prepared_fs_ > 0.0) fx_.reset();
        was_bypassed_ = true;
        fade_pos_ = 64;
    }

    void process_common(const float* in_l, const float* in_r, float* out_l, float* out_r,
                        int num_frames, double fs, bool bypassed, bool trails) noexcept {
        if (num_frames <= 0 || !in_l || !out_l) return;

        if (prepared_fs_ <= 0.0) {
            fx_.prepare(fs, kChunk);
            prepared_fs_ = fs;
        }

        if (bypassed && !trails) {
            was_bypassed_ = true;
            copy_bypass_passthrough(in_l, in_r, out_l, out_r, num_frames, in_r != nullptr, out_r != nullptr);
            return;
        }

        int rem = num_frames;
        for (int off = 0; rem > 0; off += kChunk) {
            const int c = std::min(rem, kChunk);
            std::memcpy(dry_l_, in_l + off, static_cast<size_t>(c) * sizeof(float));
            std::memcpy(dry_r_, (in_r ? in_r : in_l) + off, static_cast<size_t>(c) * sizeof(float));

            if (bypassed && trails) {
                was_bypassed_ = true;
                fx_.process(zero_, zero_, wet_l_, wet_r_, c);
                for (int i = 0; i < c; ++i) {
                    out_l[off + i] = sanitize_sample(dry_l_[i] + wet_l_[i]);
                    if (out_r) out_r[off + i] = sanitize_sample(dry_r_[i] + wet_r_[i]);
                }
            } else {
                if (was_bypassed_) {
                    was_bypassed_ = false;
                    fade_pos_ = 0;
                }
                fx_.process(dry_l_, dry_r_, wet_l_, wet_r_, c);
                for (int i = 0; i < c; ++i) {
                    if (fade_pos_ < 64) {
                        const float f = static_cast<float>(fade_pos_) * (1.0f / 64.0f);
                        out_l[off + i] = sanitize_sample(dry_l_[i] * (1.0f - f) + wet_l_[i] * f);
                        if (out_r) out_r[off + i] = sanitize_sample(dry_r_[i] * (1.0f - f) + wet_r_[i] * f);
                        ++fade_pos_;
                    } else {
                        out_l[off + i] = sanitize_sample(wet_l_[i]);
                        if (out_r) out_r[off + i] = sanitize_sample(wet_r_[i]);
                    }
                }
            }
            rem -= c;
        }
    }
};

struct BigSkyMxParams {
    float preDelayMs = 20.0f;
    float decayA = 3.0f;
    float decayB = 5.0f;
    float dampingHz = 6000.0f;
    float toneHz = 9000.0f;
    float modDepth = 0.45f;
    float balanceAB = 0.5f;
    float mix = 0.35f;
    int routingMode = 0;
    bool trails = true;
};

class BigSkyMxInstance : public ReverbInstanceBase<sgdsp::DualHybridReverbEffect> {
public:
    BigSkyMxInstance() {}
    void process_block(const float* in_l, const float* in_r, float* out_l, float* out_r,
                       int num_frames, double fs, bool bypassed, const BigSkyMxParams& p) noexcept {
        ensure_prepared(fs);
        fx_.setParameters(p.preDelayMs, p.decayA, p.decayB, p.dampingHz, p.toneHz,
                          p.modDepth, p.balanceAB, p.mix, p.routingMode);
        process_common(in_l, in_r, out_l, out_r, num_frames, fs, bypassed, p.trails);
    }
};

struct MercuryXParams {
    float decaySec = 4.0f;
    float swellBloom = 0.5f;
    float modDepth = 0.4f;
    float pitchMix = 0.0f;
    int pitchInterval = 12;
    float highCutHz = 7000.0f;
    float dynamics = 0.0f;
    float mix = 0.35f;
    bool trails = true;
};

class MercuryXInstance : public ReverbInstanceBase<sgdsp::MercuryDynamicReverbEffect> {
public:
    MercuryXInstance() {}
    void process_block(const float* in_l, const float* in_r, float* out_l, float* out_r,
                       int num_frames, double fs, bool bypassed, const MercuryXParams& p) noexcept {
        ensure_prepared(fs);
        fx_.setParameters(p.decaySec, p.swellBloom, p.modDepth, p.pitchMix,
                          p.pitchInterval, p.highCutHz, p.dynamics, p.mix);
        process_common(in_l, in_r, out_l, out_r, num_frames, fs, bypassed, p.trails);
    }
};

struct GoldenVerbParams {
    int mode = 1;
    float preDelayMs = 10.0f;
    float decaySec = 2.5f;
    float dampingHz = 7000.0f;
    float modDepth = 0.3f;
    float mix = 0.30f;
    bool trails = true;
};

class GoldenVerbInstance : public ReverbInstanceBase<sgdsp::VintageTripleReverbEffect> {
public:
    GoldenVerbInstance() {}
    void process_block(const float* in_l, const float* in_r, float* out_l, float* out_r,
                       int num_frames, double fs, bool bypassed, const GoldenVerbParams& p) noexcept {
        ensure_prepared(fs);
        fx_.setParameters(p.mode, p.preDelayMs, p.decaySec, p.dampingHz, p.modDepth, p.mix);
        process_common(in_l, in_r, out_l, out_r, num_frames, fs, bypassed, p.trails);
    }
};

struct VentrisDualParams {
    float preDelayMs = 15.0f;
    float erLevel = 0.5f;
    float decaySec = 3.0f;
    float dampingHz = 6500.0f;
    float modDepth = 0.4f;
    float stereoWidth = 1.0f;
    float mix = 0.35f;
    bool swap_toggle = false;
    bool trails = true;
};

class VentrisDualInstance : public ReverbInstanceBase<sgdsp::DualSpilloverReverbEffect> {
public:
    VentrisDualInstance() : last_swap_toggle_(false) {}
    void process_block(const float* in_l, const float* in_r, float* out_l, float* out_r,
                       int num_frames, double fs, bool bypassed, const VentrisDualParams& p) noexcept {
        ensure_prepared(fs);
        fx_.setParameters(p.preDelayMs, p.erLevel, p.decaySec, p.dampingHz,
                          p.modDepth, p.stereoWidth, p.mix);
        if (p.swap_toggle != last_swap_toggle_) {
            fx_.triggerSpilloverSwap();
            last_swap_toggle_ = p.swap_toggle;
        }
        process_common(in_l, in_r, out_l, out_r, num_frames, fs, bypassed, p.trails);
    }

private:
    bool last_swap_toggle_;
};

struct BlackholeParams {
    float preDelayMs = 0.0f;
    float gravity = 0.5f;
    float size = 0.7f;
    float modDepth = 0.3f;
    float modRate = 0.4f;
    float lowLevelDb = 0.0f;
    float highLevelDb = -2.0f;
    float mix = 0.50f;
    bool trails = true;
};

class BlackholeInstance : public ReverbInstanceBase<sgdsp::BlackholeReverbEffect> {
public:
    BlackholeInstance() {}
    void process_block(const float* in_l, const float* in_r, float* out_l, float* out_r,
                       int num_frames, double fs, bool bypassed, const BlackholeParams& p) noexcept {
        ensure_prepared(fs);
        fx_.setParameters(p.preDelayMs, p.gravity, p.size, p.modDepth, p.modRate,
                          p.lowLevelDb, p.highLevelDb, p.mix);
        process_common(in_l, in_r, out_l, out_r, num_frames, fs, bypassed, p.trails);
    }
};

class LeadStudioInstance : public ReverbInstanceBase<sgdsp::LeadSoloDelayEffect> {
public:
    LeadStudioInstance() {}
    void process_block(const float* in_l, const float* in_r, float* out_l, float* out_r,
                       int num_frames, double fs, bool bypassed,
                       const sgdsp::LeadSoloDelayEffect::Parameters& p, bool trails) noexcept {
        ensure_prepared(fs);
        fx_.setParameters(p);
        process_common(in_l, in_r, out_l, out_r, num_frames, fs, bypassed, trails);
    }
};

class AmbientCleanInstance : public ReverbInstanceBase<sgdsp::AmbientCleanReverbEffect> {
public:
    AmbientCleanInstance() {}
    void process_block(const float* in_l, const float* in_r, float* out_l, float* out_r,
                       int num_frames, double fs, bool bypassed,
                       const sgdsp::AmbientCleanReverbEffect::Parameters& p, bool trails) noexcept {
        ensure_prepared(fs);
        fx_.setParameters(p);
        process_common(in_l, in_r, out_l, out_r, num_frames, fs, bypassed, trails);
    }
};

inline InstancePool<BigSkyMxInstance, 4>& bigsky_mx_pool() {
    static InstancePool<BigSkyMxInstance, 4> pool;
    return pool;
}
inline InstancePool<MercuryXInstance, 4>& mercuryx_pool() {
    static InstancePool<MercuryXInstance, 4> pool;
    return pool;
}
inline InstancePool<GoldenVerbInstance, 4>& golden_verb_pool() {
    static InstancePool<GoldenVerbInstance, 4> pool;
    return pool;
}
inline InstancePool<VentrisDualInstance, 4>& ventris_dual_pool() {
    static InstancePool<VentrisDualInstance, 4> pool;
    return pool;
}
inline InstancePool<BlackholeInstance, 4>& blackhole_pool() {
    static InstancePool<BlackholeInstance, 4> pool;
    return pool;
}
inline InstancePool<LeadStudioInstance, 4>& lead_studio_pool() {
    static InstancePool<LeadStudioInstance, 4> pool;
    return pool;
}
inline InstancePool<AmbientCleanInstance, 4>& ambient_clean_pool() {
    static InstancePool<AmbientCleanInstance, 4> pool;
    return pool;
}

inline void prewarm_reverb_pools(double fs = 48000.0) {
    for (auto& s : bigsky_mx_pool().slots) s.state.prewarm(fs);
    for (auto& s : mercuryx_pool().slots) s.state.prewarm(fs);
    for (auto& s : golden_verb_pool().slots) s.state.prewarm(fs);
    for (auto& s : ventris_dual_pool().slots) s.state.prewarm(fs);
    for (auto& s : blackhole_pool().slots) s.state.prewarm(fs);
    for (auto& s : lead_studio_pool().slots) s.state.prewarm(fs);
    for (auto& s : ambient_clean_pool().slots) s.state.prewarm(fs);
}

}  // namespace hr_dsp
