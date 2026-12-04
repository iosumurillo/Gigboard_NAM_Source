#ifndef HEADRUSH_DSP_DELAY_2290_H
#define HEADRUSH_DSP_DELAY_2290_H

#include "dsp_common.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace hr_dsp
{

/**
 * Calibrated physical specification for 2290 Dynamic Stereo Delay
 * (TC Electronic 2290 studio rack inspired):
 *   - Two independent Hermite-interpolated stereo delay lines (L & R)
 *   - Dual & Ping-Pong modes with independent R/L rhythmic ratio
 *   - Signature 2290 Phase Inversion Trick: polarity inverted (-1.0) on Right channel
 *     wet output for enveloping wide stereo image and non-masking mono sum
 *   - Quadrature sine modulation (0.2..3.0 Hz) + soft feedback BPF (90 Hz HPF / 6.5 kHz LPF)
 *   - Dynamic Ducking: fast 5 ms attack / 80..400 ms release envelope follower on Dry Input,
 *     attenuating Wet output dynamically by 0..-18 dB
 */
struct Delay2290Spec
{
  float min_delay_ms = 1.0f;
  float max_delay_ms = 2600.0f; // fits safely in 262144 buffer even at 96 kHz
  float min_ratio = 0.25f;
  float max_ratio = 1.50f;
  float max_feedback = 0.95f;

  // Internal sine modulation
  float min_mod_hz = 0.20f;
  float max_mod_hz = 3.00f;
  float max_mod_depth_ms = 4.50f;

  // Feedback bandpass limits
  float default_hpf_hz = 90.0f;
  float default_lpf_hz = 6500.0f;

  // Dynamic ducking envelope follower
  float duck_attack_ms = 5.0f;
  float duck_min_release_ms = 80.0f;
  float duck_max_release_ms = 400.0f;
  float duck_thresh = 0.020f; // ~ -34 dBFS floor gate
  float duck_ref = 0.350f;    // ~ -9 dBFS full duck reference
  float duck_max_db = 18.0f;  // up to -18 dB wet attenuation

  float param_smooth_hz = 20.0f;
  int32_t engage_ramp_samples = 64;
};

struct Delay2290Params
{
  bool enable = true;
  float delay_ms = 375.0f;    // Master / Left delay time (ms)
  bool ping_pong = true;      // false = Dual Stereo, true = Ping-Pong
  float feedback = 0.42f;     // [0..1]
  float ratio = 0.75f;        // R/L subdivision ratio (0.75 = dotted 8th vs quarter, 0.5 = 8th, 1.0 = equal)
  float mod_depth = 0.30f;    // [0..1] (0..+-4.5 ms)
  float mod_rate_hz = 0.85f;  // [0.20..3.00 Hz]
  float lo_cut_hz = 90.0f;    // Feedback HPF [20..1200 Hz]
  float hi_cut_hz = 6500.0f;  // Feedback LPF [1500..16000 Hz]
  float ducking = 0.55f;      // [0..1] -> [0..-18 dB] dynamic attenuation
  float release_ms = 180.0f;  // [80..400 ms] ducking release time
  float mix = 0.40f;          // [0..1]
  bool trails = true;         // Keep tails ringing when bypassed
};

struct Delay2290Instance
{
  static constexpr size_t kDelayBufSize = 262144; // 2^18 floats per channel
  static constexpr size_t kDelayBufMask = kDelayBufSize - 1u;

  Delay2290Spec spec{};

  float ring_l[kDelayBufSize]{};
  float ring_r[kDelayBufSize]{};
  size_t widx = 0;

  // Feedback bandpass filters + states
  BiquadTdf2 fb_hpf[kMaxChannels]{};
  BiquadTdf2 fb_lpf[kMaxChannels]{};
  DcBlocker fb_dc[kMaxChannels]{};
  float fb_state_l = 0.0f;
  float fb_state_r = 0.0f;

  // Modulation & Ducking state
  float mod_phase = 0.0f;
  float dry_env = 0.0f;
  float cached_hpf_hz = -1.0f;
  float cached_lpf_hz = -1.0f;

  // Smoothed parameters
  float delay_ms_cur = 375.0f;
  float ratio_cur = 0.75f;
  float fb_cur = 0.42f;
  float mod_depth_cur = 0.30f;
  float duck_cur = 0.55f;
  float mix_cur = 0.40f;
  int32_t engage_counter = 0;
  bool params_initialized = false;
  bool was_active = false;
  float cached_fs = 0.0f;

  Delay2290Instance() { reset(); }

  void ensure_sample_rate(float fs)
  {
    if (std::fabs(fs - cached_fs) < 1.0f)
      return;
    cached_fs = std::max(fs, 8000.0f);
    for (size_t c = 0; c < kMaxChannels; ++c)
      fb_dc[c].init(cached_fs, 12.0f);
    cached_hpf_hz = -1.0f;
    cached_lpf_hz = -1.0f;
  }

  void reset()
  {
    widx = 0;
    fb_state_l = 0.0f;
    fb_state_r = 0.0f;
    mod_phase = 0.0f;
    dry_env = 0.0f;
    cached_hpf_hz = -1.0f;
    cached_lpf_hz = -1.0f;
    engage_counter = 0;
    params_initialized = false;
    was_active = false;
    cached_fs = 0.0f;
    for (size_t c = 0; c < kMaxChannels; ++c)
    {
      fb_hpf[c].reset();
      fb_lpf[c].reset();
      fb_dc[c].reset();
    }
    std::fill(ring_l, ring_l + kDelayBufSize, 0.0f);
    std::fill(ring_r, ring_r + kDelayBufSize, 0.0f);
  }

  void process_block(const float* in_l, const float* in_r, float* out_l, float* out_r, int32_t num_frames,
                     const Delay2290Params& params, float fs, bool block_bypassed = false)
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
    const float max_delay_ms_safe = std::min(spec.max_delay_ms, static_cast<float>(kDelayBufSize - 16u) / ms_to_samp);

    const float ratio_tgt = std::clamp(params.ratio, spec.min_ratio, spec.max_ratio);
    // Keep both delay_L and delay_R (= delay_L * ratio) strictly within max_delay_ms_safe
    const float max_l_ms = max_delay_ms_safe / std::max(1.0f, ratio_tgt);
    const float delay_tgt_ms = std::clamp(params.delay_ms, spec.min_delay_ms, max_l_ms);
    const float fb_tgt = std::clamp(params.feedback, 0.0f, 1.0f) * spec.max_feedback;
    const float mod_depth_tgt = std::clamp(params.mod_depth, 0.0f, 1.0f);
    const float mod_rate_hz = std::clamp(params.mod_rate_hz, spec.min_mod_hz, spec.max_mod_hz);
    const float duck_tgt = std::clamp(params.ducking, 0.0f, 1.0f);
    const float rel_ms = std::clamp(params.release_ms, spec.duck_min_release_ms, spec.duck_max_release_ms);
    const float mix_tgt = std::clamp(params.mix, 0.0f, 1.0f);

    const float hpf_hz = std::clamp(params.lo_cut_hz, 20.0f, 1500.0f);
    const float lpf_hz = std::clamp(params.hi_cut_hz, std::max(hpf_hz + 200.0f, 1200.0f), 18000.0f);
    if (cached_hpf_hz < 0.0f || std::fabs(hpf_hz - cached_hpf_hz) > 5.0f)
    {
      for (size_t c = 0; c < kMaxChannels; ++c)
        fb_hpf[c].set_hpf(safe_fs, hpf_hz, 0.7071f);
      cached_hpf_hz = hpf_hz;
    }
    if (cached_lpf_hz < 0.0f || std::fabs(lpf_hz - cached_lpf_hz) > 25.0f)
    {
      for (size_t c = 0; c < kMaxChannels; ++c)
        fb_lpf[c].set_lpf(safe_fs, lpf_hz, 0.7071f);
      cached_lpf_hz = lpf_hz;
    }

    if (!params_initialized)
    {
      delay_ms_cur = delay_tgt_ms;
      ratio_cur = ratio_tgt;
      fb_cur = fb_tgt;
      mod_depth_cur = mod_depth_tgt;
      duck_cur = duck_tgt;
      mix_cur = mix_tgt;
      engage_counter = 0;
      params_initialized = true;
    }

    const float smooth_a = 1.0f - std::exp(-2.0f * kPi * spec.param_smooth_hz / safe_fs);
    const float duck_att_a = 1.0f - std::exp(-1.0f / (0.001f * spec.duck_attack_ms * safe_fs));
    const float duck_rel_a = 1.0f - std::exp(-1.0f / (0.001f * rel_ms * safe_fs));
    const float max_delay_samp = static_cast<float>(kDelayBufSize - 8u);
    const float inv_duck_span = 1.0f / std::max(1e-4f, spec.duck_ref - spec.duck_thresh);

    for (int32_t i = 0; i < num_frames; ++i)
    {
      const float in0 = sanitize_sample(in_l[i]);
      const float in1 = stereo_in ? sanitize_sample(in_r[i]) : in0;

      // 1-pole control smoothing
      delay_ms_cur += smooth_a * (delay_tgt_ms - delay_ms_cur);
      ratio_cur += smooth_a * (ratio_tgt - ratio_cur);
      fb_cur += smooth_a * (fb_tgt - fb_cur);
      mod_depth_cur += smooth_a * (mod_depth_tgt - mod_depth_cur);
      duck_cur += smooth_a * (duck_tgt - duck_cur);
      mix_cur += smooth_a * (mix_tgt - mix_cur);

      // Dry-input envelope follower (5 ms attack, 80..400 ms release)
      const float dry_abs = muted_by_bypass ? 0.0f : std::max(std::fabs(in0), std::fabs(in1));
      const float env_a = (dry_abs > dry_env) ? duck_att_a : duck_rel_a;
      dry_env += env_a * (dry_abs - dry_env);
      if (dry_env < 1e-18f)
        dry_env = 0.0f;

      const float env_norm = std::clamp((dry_env - spec.duck_thresh) * inv_duck_span, 0.0f, 1.0f);
      // Dynamic attenuation 0 dB .. -18 dB (ln(10)/20 * 18 = 2.0723266)
      const float duck_db = spec.duck_max_db * duck_cur * env_norm;
      const float duck_gain = (duck_db > 1e-4f) ? std::exp(-0.1151292546f * duck_db) : 1.0f;

      // Quadrature sine modulation for L & R lines (0.2..3.0 Hz)
      const float lfo_l = std::sin(2.0f * kPi * mod_phase);
      const float lfo_r = std::cos(2.0f * kPi * mod_phase);
      mod_phase += mod_rate_hz * inv_fs;
      if (mod_phase >= 1.0f)
        mod_phase -= std::floor(mod_phase);

      const float mod_exc_ms = mod_depth_cur * spec.max_mod_depth_ms;
      const float d_samp_l = std::clamp((delay_ms_cur + mod_exc_ms * lfo_l) * ms_to_samp, 2.0f, max_delay_samp);
      const float d_samp_r =
          std::clamp((delay_ms_cur * ratio_cur + mod_exc_ms * lfo_r) * ms_to_samp, 2.0f, max_delay_samp);

      // Advance write pointer & write Dual or Ping-Pong inputs + filtered feedback
      widx = (widx + 1u) & kDelayBufMask;
      if (params.ping_pong)
      {
        const float mono_feed = muted_by_bypass ? 0.0f : 0.5f * (in0 + in1);
        ring_l[widx] = mono_feed + fb_cur * fb_state_r;
        ring_r[widx] = fb_cur * fb_state_l;
      }
      else
      {
        const float feed_l = muted_by_bypass ? 0.0f : in0;
        const float feed_r = muted_by_bypass ? 0.0f : in1;
        ring_l[widx] = feed_l + fb_cur * fb_state_l;
        ring_r[widx] = feed_r + fb_cur * fb_state_r;
      }

      // Read Hermite taps
      const float tap_l = delay_read_hermite(ring_l, kDelayBufMask, widx, d_samp_l);
      const float tap_r = delay_read_hermite(ring_r, kDelayBufMask, widx, d_samp_r);

      // Soft feedback BPF (90 Hz HPF, 6.5 kHz LPF) + protective soft-limiter
      fb_state_l = soft_limit(fb_dc[0].tick(fb_lpf[0].tick(fb_hpf[0].tick(tap_l))), 1.5f);
      fb_state_r = soft_limit(fb_dc[1].tick(fb_lpf[1].tick(fb_hpf[1].tick(tap_r))), 1.5f);

      // Signature 2290 Phase Inversion Trick: invert Right wet output (-1.0)
      const float wet_l = tap_l * duck_gain;
      const float wet_r = -tap_r * duck_gain;

      float dry_g = 1.0f, wet_g = 0.0f;
      rack_parallel_mix(mix_cur, dry_g, wet_g);
      float y_l = dry_g * in0 + wet_g * wet_l;
      float y_r = dry_g * in1 + wet_g * wet_r;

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

inline InstancePool<Delay2290Instance, 4>& delay_2290_pool()
{
  static InstancePool<Delay2290Instance, 4> pool;
  return pool;
}

} // namespace hr_dsp

#endif // HEADRUSH_DSP_DELAY_2290_H
