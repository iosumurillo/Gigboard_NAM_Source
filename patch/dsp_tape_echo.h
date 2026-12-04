#ifndef HEADRUSH_DSP_TAPE_ECHO_H
#define HEADRUSH_DSP_TAPE_ECHO_H

#include "dsp_common.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace hr_dsp
{

/**
 * Calibrated physical specification for Space Tape (Stereo Multi-Head Tape Echo):
 *   - Shared circular magnetic tape buffer with 4-point cubic Hermite interpolation
 *   - 3 independent rhythmic read heads relative to Head 1:
 *       Head 1 = 1.0x (pan -0.4), Head 2 = 1.5x dotted-8th (pan +0.4), Head 3 = 2.0x (center)
 *     7 switchable head combinations normalized for consistent loudness
 *   - Transport mechanics:
 *       Wow (0.6..1.5 Hz slow motor sine/tri + random drift),
 *       Flutter (6..12 Hz fast roller micro-sine),
 *       Crinkle (low-pass filtered random tape-crease micro-impulses)
 *   - Magnetic feedback chain (before re-recording onto tape):
 *       1-pole 110 Hz HPF -> 2nd-order resonant LPF (Q=0.85, 1.8..5.5 kHz Tape Age)
 *       -> DC-corrected asymmetric tanh hysteresis + smooth soft-limiter (warm 110% self-oscillation)
 */
struct TapeEchoSpec
{
  static constexpr size_t kNumHeads = 3;
  std::array<float, kNumHeads> head_ratios = {1.0f, 1.5f, 2.0f};
  std::array<float, kNumHeads> head_pans = {-0.40f, +0.40f, 0.0f};

  float min_delay_ms = 20.0f;
  float max_head1_delay_ms = 1200.0f; // Head 3 (2.0x) <= 2400 ms (fits 262144 buffer @ 96 kHz)
  float max_feedback = 0.92f;         // Musical long repeats without runaway distortion

  // Transport mechanics
  float wow_min_hz = 0.60f;
  float wow_max_hz = 1.50f;
  float wow_drift_max_hz = 0.14f;
  float wow_drift_bw_hz = 0.25f;
  float max_wow_ms = 2.40f;

  float flutter_min_hz = 6.0f;
  float flutter_max_hz = 12.0f;
  float max_flutter_ms = 0.35f;

  float crinkle_lpf_hz = 14.0f;
  float crinkle_max_ms = 0.55f;

  // Magnetic feedback chain
  float fb_hpf_hz = 110.0f;
  float fb_lpf_min_hz = 1800.0f; // Warm aged tape (tape_age = 1.0)
  float fb_lpf_max_hz = 5500.0f; // Fresh tape (tape_age = 0.0)
  float fb_lpf_q = 0.85f;        // Subtle head-bump resonance
  float sat_drive_min = 0.35f;
  float sat_drive_max = 0.80f;
  float sat_bias = 0.14f;        // Asymmetric even-harmonic magnetic hysteresis
  float soft_limit_ceil = 0.92f; // Guarantees bounded warm self-oscillation

  float wet_trim = 1.45f;
  float param_smooth_hz = 18.0f;
  int32_t engage_ramp_samples = 64;
};

struct TapeEchoParams
{
  bool enable = true;
  float delay_ms = 300.0f;   // Head 1 base delay [20..1200 ms] (if >1200, scaled/clamped)
  float feedback = 0.45f;    // [0..1] -> mapped [0..1.10]
  float tape_age = 0.35f;    // [0..1] -> 5.5 kHz down to 1.8 kHz LPF + hysteresis drive
  float mix = 0.35f;         // [0..1] wet/dry balance
  float heads = 0.50f;       // [0..1] selects 7 head combinations (1..7 bitmask)
  float wow_flutter = 0.35f; // [0..1] transport modulation depth
  bool crinkle = false;      // Extra worn tape crease micro-impulses
  bool trails = false;       // Bypass keeps tape loop decaying cleanly
};

struct TapeEchoInstance
{
  static constexpr size_t kNumHeads = TapeEchoSpec::kNumHeads;
  static constexpr size_t kDelayBufSize = 262144; // 2^18 floats (~2.73s @ 96k, ~5.46s @ 48k)
  static constexpr size_t kDelayBufMask = kDelayBufSize - 1u;

  TapeEchoSpec spec{};

  float tape_ring[kDelayBufSize]{};
  size_t widx = 0;

  // Per-head constant-power stereo pan weights
  std::array<float, kNumHeads> head_gain_l{};
  std::array<float, kNumHeads> head_gain_r{};
  bool pan_init = false;

  // Transport oscillators + crinkle generator
  float wow_phase = 0.0f;
  float flutter_phase = 0.27f;
  float wow_drift_hz = 0.0f;
  OnePoleFilter crinkle_filter{};
  float crinkle_val = 0.0f;
  uint32_t rng_state = 0x51A7E01u;

  // Magnetic feedback chain
  OnePoleFilter fb_hpf{};
  BiquadTdf2 fb_lpf{};
  DcBlocker fb_dc{};
  float fb_state = 0.0f;
  float cached_lpf_hz = -1.0f;

  // Smoothed parameters
  float delay_ms_cur = 300.0f;
  float fb_cur = 0.45f;
  float age_cur = 0.35f;
  float mix_cur = 0.35f;
  float wow_cur = 0.35f;
  int32_t engage_counter = 0;
  bool params_initialized = false;
  bool was_active = false;
  float cached_fs = 0.0f;

  TapeEchoInstance() { reset(); }

  void init_pans()
  {
    if (pan_init)
      return;
    for (size_t h = 0; h < kNumHeads; ++h)
      compute_pan_gains(spec.head_pans[h], head_gain_l[h], head_gain_r[h]);
    pan_init = true;
  }

  void ensure_sample_rate(float fs)
  {
    if (std::fabs(fs - cached_fs) < 1.0f)
      return;
    cached_fs = std::max(fs, 8000.0f);
    init_pans();
    fb_hpf.set_hpf(cached_fs, spec.fb_hpf_hz);
    fb_dc.init(cached_fs, 12.0f);
    crinkle_filter.set_lpf(cached_fs, spec.crinkle_lpf_hz);
    cached_lpf_hz = -1.0f; // force biquad coefficient update
  }

  void reset()
  {
    widx = 0;
    wow_phase = 0.0f;
    flutter_phase = 0.27f;
    wow_drift_hz = 0.0f;
    crinkle_val = 0.0f;
    rng_state = 0x51A7E01u;
    fb_state = 0.0f;
    cached_lpf_hz = -1.0f;
    engage_counter = 0;
    params_initialized = false;
    was_active = false;
    cached_fs = 0.0f;
    fb_hpf.reset();
    fb_lpf.reset();
    fb_dc.reset();
    crinkle_filter.reset();
    std::fill(tape_ring, tape_ring + kDelayBufSize, 0.0f);
  }

  static uint32_t decode_head_mask(float heads01)
  {
    // 7 musical RE-201 combinations: H1, H2, H3, H1+H2, H1+H3, H2+H3, H1+H2+H3
    static constexpr uint32_t kMasks[7] = {1u, 2u, 4u, 3u, 5u, 6u, 7u};
    const int idx = std::clamp(static_cast<int>(std::lround(std::clamp(heads01, 0.0f, 1.0f) * 6.0f)), 0, 6);
    return kMasks[idx];
  }

  void process_block(const float* in_l, const float* in_r, float* out_l, float* out_r, int32_t num_frames,
                     const TapeEchoParams& params, float fs, bool block_bypassed = false)
  {
    if (!in_l || !out_l || num_frames <= 0)
      return;

    const bool stereo_in = (in_r != nullptr && in_r != in_l);
    const bool stereo_out = (out_r != nullptr && out_r != out_l);
    const bool muted_by_bypass = (block_bypassed || !params.enable);

    if (muted_by_bypass && (!params.trails || !was_active))
    {
      copy_bypass_passthrough(in_l, in_r, out_l, out_r, num_frames, stereo_in, stereo_out);
      if (was_active)
        reset();
      return;
    }

    was_active = true;
    ensure_sample_rate(fs);
    const float safe_fs = cached_fs;
    const float inv_fs = 1.0f / safe_fs;
    const float ms_to_samp = 0.001f * safe_fs;

    const float delay_tgt_ms = std::clamp(params.delay_ms, spec.min_delay_ms, spec.max_head1_delay_ms);
    const float fb_tgt = std::clamp(params.feedback, 0.0f, 1.0f) * spec.max_feedback;
    const float age_tgt = std::clamp(params.tape_age, 0.0f, 1.0f);
    const float mix_tgt = std::clamp(params.mix, 0.0f, 1.0f);
    const float wow_tgt = std::clamp(params.wow_flutter, 0.0f, 1.0f);
    const uint32_t head_mask = decode_head_mask(params.heads);

    int active_heads = 0;
    for (size_t h = 0; h < kNumHeads; ++h)
    {
      if ((head_mask & (1u << h)) != 0u)
        ++active_heads;
    }
    const float head_norm = (active_heads > 1) ? (1.0f / std::sqrt(static_cast<float>(active_heads))) : 1.0f;

    if (!params_initialized)
    {
      delay_ms_cur = delay_tgt_ms;
      fb_cur = fb_tgt;
      age_cur = age_tgt;
      mix_cur = mix_tgt;
      wow_cur = wow_tgt;
      engage_counter = 0;
      params_initialized = true;
    }

    const float smooth_a = 1.0f - std::exp(-2.0f * kPi * spec.param_smooth_hz / safe_fs);
    const float drift_a = 1.0f - std::exp(-2.0f * kPi * spec.wow_drift_bw_hz / safe_fs);
    const float crinkle_prob = params.crinkle ? (35.0f * inv_fs) : (16.0f * inv_fs);
    const float crinkle_scale = spec.crinkle_max_ms * (params.crinkle ? 1.65f : 0.75f);
    const float max_delay_samp = static_cast<float>(kDelayBufSize - 8u);

    // Update Tape Age 2nd-order resonant LPF once per block when changed noticeably
    const float lpf_hz = spec.fb_lpf_max_hz - (spec.fb_lpf_max_hz - spec.fb_lpf_min_hz) * age_cur;
    if (cached_lpf_hz < 0.0f || std::fabs(lpf_hz - cached_lpf_hz) > 8.0f)
    {
      fb_lpf.set_lpf(safe_fs, lpf_hz, spec.fb_lpf_q);
      cached_lpf_hz = lpf_hz;
    }

    for (int32_t i = 0; i < num_frames; ++i)
    {
      const float in0 = sanitize_sample(in_l[i]);
      const float in1 = stereo_in ? sanitize_sample(in_r[i]) : in0;
      const float mono_in = muted_by_bypass ? 0.0f : (stereo_in ? 0.5f * (in0 + in1) : in0);

      // 1-pole smoothing
      delay_ms_cur += smooth_a * (delay_tgt_ms - delay_ms_cur);
      fb_cur += smooth_a * (fb_tgt - fb_cur);
      age_cur += smooth_a * (age_tgt - age_cur);
      mix_cur += smooth_a * (mix_tgt - mix_cur);
      wow_cur += smooth_a * (wow_tgt - wow_cur);

      // Transport Wow + Flutter + Crinkle
      const float target_drift = spec.wow_drift_max_hz * uniform_bipolar(rng_state);
      wow_drift_hz += drift_a * (target_drift - wow_drift_hz);
      const float wow_hz = std::max(0.25f, (spec.wow_min_hz + (spec.wow_max_hz - spec.wow_min_hz) * wow_cur) + wow_drift_hz);
      const float flutter_hz = spec.flutter_min_hz + (spec.flutter_max_hz - spec.flutter_min_hz) * wow_cur;

      const float wow_tri = 1.0f - 4.0f * std::fabs(wow_phase - 0.5f);
      const float wow_sig = 0.65f * std::sin(2.0f * kPi * wow_phase) + 0.35f * wow_tri;
      const float flutter_sig = std::sin(2.0f * kPi * flutter_phase);

      wow_phase += wow_hz * inv_fs;
      if (wow_phase >= 1.0f)
        wow_phase -= std::floor(wow_phase);
      flutter_phase += flutter_hz * inv_fs;
      if (flutter_phase >= 1.0f)
        flutter_phase -= std::floor(flutter_phase);

      // Random crinkle micro-impulses filtered by 1-pole LPF
      const float u01 = 0.5f * (uniform_bipolar(rng_state) + 1.0f);
      float impulse = 0.0f;
      if (u01 < crinkle_prob)
        impulse = uniform_bipolar(rng_state) * 3.5f;
      crinkle_val = crinkle_filter.tick_lpf(impulse);

      const float mod_ms =
          wow_cur * (spec.max_wow_ms * wow_sig + spec.max_flutter_ms * flutter_sig) +
          (0.25f + 0.75f * wow_cur) * (crinkle_scale * crinkle_val);

      // Advance write pointer & write mono input + conditioned magnetic feedback
      widx = (widx + 1u) & kDelayBufMask;
      tape_ring[widx] = mono_in + fb_cur * fb_state;

      // Read 3 rhythmic heads with Hermite cubic interpolation & equal-power pan
      float sum_l = 0.0f;
      float sum_r = 0.0f;
      float fb_raw = 0.0f;
      for (size_t h = 0; h < kNumHeads; ++h)
      {
        if ((head_mask & (1u << h)) == 0u)
          continue;
        // Slight per-head modulation phase weight preserves natural tape flutter spread
        const float head_mod = mod_ms * (1.0f + 0.12f * static_cast<float>(h));
        const float d_samp =
            std::clamp((delay_ms_cur * spec.head_ratios[h] + head_mod) * ms_to_samp, 4.0f, max_delay_samp);
        const float tap = delay_read_hermite(tape_ring, kDelayBufMask, widx, d_samp);
        sum_l += head_gain_l[h] * tap;
        sum_r += head_gain_r[h] * tap;
        fb_raw += tap;
      }

      const float wet_l = sum_l * head_norm * spec.wet_trim;
      const float wet_r = sum_r * head_norm * spec.wet_trim;

      // Magnetic Feedback Chain (unity-normalized across active heads so multi-head never blows up):
      // 1) 1-pole HPF @ 110 Hz -> 2) 2nd-order resonant LPF (Q=0.85, 1.8..5.5 kHz) ->
      // 3) Gentle asymmetric hysteresis saturation + high-headroom soft-limiter
      const float fb_head_norm = (active_heads > 1) ? (1.0f / static_cast<float>(active_heads)) : 1.0f;
      const float hp_fb = fb_hpf.tick_hpf(fb_raw * fb_head_norm);
      const float lp_fb = fb_lpf.tick(hp_fb);
      const float drive = spec.sat_drive_min + (spec.sat_drive_max - spec.sat_drive_min) * age_cur;
      const float bias_t = fast_tanh(spec.sat_bias);
      const float asym =
          (fast_tanh(lp_fb * drive + spec.sat_bias) - bias_t) / (drive * (1.0f - bias_t * bias_t));
      fb_state = soft_limit(fb_dc.tick(asym), spec.soft_limit_ceil);

      float dry_gain = 1.0f, wet_gain = 0.0f;
      if (muted_by_bypass) { dry_gain = 1.0f; wet_gain = std::sin(std::min(mix_cur, 0.5f) * kPi); }
      else { rack_parallel_mix(mix_cur, dry_gain, wet_gain); }
      float y_l = dry_gain * in0 + wet_gain * wet_l;
      float y_r = dry_gain * in1 + wet_gain * wet_r;

      if (!muted_by_bypass && engage_counter < spec.engage_ramp_samples)
      {
        const float alpha = static_cast<float>(engage_counter + 1) / static_cast<float>(spec.engage_ramp_samples);
        y_l = in0 + alpha * (y_l - in0);
        y_r = in1 + alpha * (y_r - in1);
        ++engage_counter;
      }

      if (stereo_out)
      {
        out_l[i] = clamp_unit_fast(y_l, 4.0f);
        out_r[i] = clamp_unit_fast(y_r, 4.0f);
      }
      else
      {
        out_l[i] = clamp_unit_fast(0.5f * (y_l + y_r), 4.0f);
      }
    }
  }
};

inline InstancePool<TapeEchoInstance, 4>& tape_echo_pool()
{
  static InstancePool<TapeEchoInstance, 4> pool;
  return pool;
}

} // namespace hr_dsp

#endif // HEADRUSH_DSP_TAPE_ECHO_H
