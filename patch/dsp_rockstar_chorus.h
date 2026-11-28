#ifndef HEADRUSH_DSP_ROCKSTAR_CHORUS_H
#define HEADRUSH_DSP_ROCKSTAR_CHORUS_H

#include "dsp_common.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace hr_dsp
{

/**
 * Calibrated physical & circuit specification for the RockStar 80s Stereo Rack Chorus
 * (Roland Dimension D + Tri-Stereo Chorus hybrid):
 *   - 3 parallel modulated MN3007 BBD delay lines (Left, Center, Right)
 *   - Center voice summed at -3 dB (-0.7071) with inverted phase for wide stereo + mono compatibility
 *   - 3 hybrid sine/smoothed-triangle LFOs staggered at exact 120 deg (2*pi/3) + +-0.05 Hz random drift
 *   - 4-point Lagrange cubic delay interpolation (5..15 ms base, +-3.0 ms excursion)
 *   - Compander emulation: Pre-LPF 7 kHz + Pre-Emphasis (+6 dB @ 2 kHz) -> De-Emphasis (-6 dB @ 2 kHz)
 *     + Post-LPF 6.5 kHz + asymmetric MN3007 tanh soft-clipper
 *   - Hyper-80s Wet post-processing: 120 Hz HPF on wet only + 1st-order All-Pass phase widener
 *   - 1-pole smoothed controls: Rate (0.1..5.0 Hz), Depth (0..1), Dimension (<=15% cross-fb), Mix (0..1)
 */
struct RockStarChorusSpec
{
  // Rate bounds (Hz)
  float min_rate_hz = 0.10f;
  float max_rate_hz = 5.00f;

  // 3 parallel base delays in [5 .. 15] ms (Left, Center, Right)
  std::array<float, 3> voice_base_delay_ms = {7.30f, 10.70f, 13.90f};
  float max_mod_depth_ms = 3.00f;

  // Exact 120 deg (2*pi/3) LFO staggering + +-0.05 Hz random frequency drift
  std::array<float, 3> lfo_init_phases = {0.0f, 1.0f / 3.0f, 2.0f / 3.0f};
  float lfo_drift_max_hz = 0.05f;
  float lfo_drift_bw_hz = 0.20f;

  // MN3007 compander & BBD anti-aliasing / reconstruction filters
  float pre_lpf_hz = 7000.0f;
  float compander_shelf_hz = 2000.0f;
  float compander_gain_db = 6.0f;
  float post_lpf_hz = 6500.0f;

  // Asymmetric MN3007 soft-clipper
  float bbd_sat_drive = 1.25f;
  float bbd_sat_bias = 0.08f;

  // Hyper-80s wet post-processing
  float wet_hpf_hz = 120.0f;
  float allpass_widener_hz = 650.0f;

  // Center voice (-3 dB phase-inverted) & Dimension cross-coupling (feedback capped at 15%)
  float center_inv_gain = 0.70710678f;
  float max_cross_feedback = 0.15f;
  float max_dimension_cross_mix = 0.28f;
  float wet_trim = 0.85f;

  // Parameter smoothing (Hz) & clickless bypass ramp (samples)
  float param_smooth_hz = 25.0f;
  int32_t engage_ramp_samples = 64;
};

struct RockStarChorusParams
{
  bool enable = true;
  float rate = 0.35f;      // 0.0..1.0 normalized (0.10..5.00 Hz)
  float depth = 0.60f;     // 0.0..1.0 (0..+-3.0 ms)
  float dimension = 0.50f; // 0.0..1.0 (stereo cross-blend + <=15% L/R cross-feedback)
  float mix = 0.50f;       // 0.0..1.0 (0%=Dry, 50%=classic 80s chorus, 100%=pure wet)
};

namespace rs_detail
{

inline float read_delay_lagrange4(const float* buf, size_t mask, size_t write_idx, float delay_samples)
{
  const float clamped = std::max(2.0f, delay_samples);
  const size_t int_d = static_cast<size_t>(clamped);
  const float t = clamped - static_cast<float>(int_d);

  const float xm1 = buf[(write_idx - int_d + 1u) & mask];
  const float x0 = buf[(write_idx - int_d) & mask];
  const float x1 = buf[(write_idx - int_d - 1u) & mask];
  const float x2 = buf[(write_idx - int_d - 2u) & mask];

  const float tm1 = t - 1.0f;
  const float tm2 = t - 2.0f;
  const float tp1 = t + 1.0f;

  const float c_m1 = (-t * tm1 * tm2) * (1.0f / 6.0f);
  const float c_0 = (tp1 * tm1 * tm2) * 0.5f;
  const float c_1 = (-tp1 * t * tm2) * 0.5f;
  const float c_2 = (tp1 * t * tm1) * (1.0f / 6.0f);
  return c_m1 * xm1 + c_0 * x0 + c_1 * x1 + c_2 * x2;
}

inline float eval_hybrid_lfo(float phase01)
{
  // Smooth hybrid sine + cosine-smoothed triangle in [-1, +1]
  const float s = std::sin(2.0f * kPi * phase01);
  const float tri = 1.0f - 4.0f * std::fabs(phase01 - 0.5f);
  // Soften triangle apex via mild cubic curve
  const float tri_soft = 1.5f * tri - 0.5f * tri * tri * tri;
  return 0.60f * s + 0.40f * tri_soft;
}

inline void compute_rockstar_mix(float mix01, float& out_dry, float& out_wet)
{
  // At Mix=0.5: dry=0.707, wet=0.707 (classic 50/50 80s rack chorus); 0->dry, 1->pure wet
  const float angle = std::clamp(mix01, 0.0f, 1.0f) * (0.5f * kPi);
  out_dry = std::cos(angle);
  out_wet = std::sin(angle);
}

inline uint32_t xorshift32(uint32_t& state)
{
  state ^= state << 13;
  state ^= state >> 17;
  state ^= state << 5;
  return state;
}

inline float uniform_bipolar(uint32_t& state)
{
  // Map top 24 bits to [-1.0, +1.0] without UB
  const uint32_t u = xorshift32(state) >> 8;
  return (static_cast<float>(u) * (1.0f / 8388608.0f)) - 1.0f;
}

} // namespace rs_detail

struct RockStarChorusInstance
{
  static constexpr size_t kNumLines = 3; // 0: Left, 1: Center, 2: Right
  static constexpr size_t kDelayBufSize = 4096;
  static constexpr size_t kDelayBufMask = kDelayBufSize - 1u;

  RockStarChorusSpec spec{};

  // 3 BBD delay lines
  float delay_ring[kNumLines][kDelayBufSize]{};
  size_t widx = 0;

  // Per-line pre/post BBD & compander filters
  BiquadTdf2 pre_lpf[kNumLines]{};
  BiquadTdf2 pre_emph[kNumLines]{};
  BiquadTdf2 de_emph[kNumLines]{};
  BiquadTdf2 post_lpf[kNumLines]{};
  DcBlocker line_dc[kNumLines]{};

  // Wet-only 120 Hz HPF on L/R output + 1st-order All-Pass phase widener on R
  BiquadTdf2 wet_hpf[kMaxChannels]{};
  float ap_coeff = 0.0f;
  float ap_x1 = 0.0f;
  float ap_y1 = 0.0f;

  // Cross-feedback memory (out_R -> delay_L, out_L -> delay_R)
  float fb_l = 0.0f;
  float fb_r = 0.0f;

  // 3 LFO phases (120 deg apart) + smoothed random frequency drift
  std::array<float, kNumLines> lfo_phase{0.0f, 1.0f / 3.0f, 2.0f / 3.0f};
  std::array<float, kNumLines> drift_hz{};
  std::array<uint32_t, kNumLines> rng_state{0x13579BDFu, 0x2468ACE1u, 0x9E3779B9u};

  // 1-pole smoothed parameters & engage state
  float rate_hz_cur = 0.45f;
  float depth_ms_cur = 1.80f;
  float dim01_cur = 0.50f;
  float mix01_cur = 0.50f;
  int32_t engage_counter = 0;
  bool params_initialized = false;
  bool was_active = false;
  float cached_fs = 0.0f;

  void ensure_sample_rate(float fs)
  {
    if (std::fabs(fs - cached_fs) < 1.0f)
      return;
    cached_fs = std::max(fs, 8000.0f);

    for (size_t v = 0; v < kNumLines; ++v)
    {
      pre_lpf[v].set_lpf(cached_fs, spec.pre_lpf_hz, 0.7071f);
      pre_emph[v].set_high_shelf(cached_fs, spec.compander_shelf_hz, 0.7071f, +spec.compander_gain_db);
      de_emph[v].set_high_shelf(cached_fs, spec.compander_shelf_hz, 0.7071f, -spec.compander_gain_db);
      post_lpf[v].set_lpf(cached_fs, spec.post_lpf_hz, 0.7071f);
      line_dc[v].init(cached_fs, 15.0f);
    }
    for (size_t c = 0; c < kMaxChannels; ++c)
      wet_hpf[c].set_hpf(cached_fs, spec.wet_hpf_hz, 0.7071f);

    const float t_ap = std::tan(kPi * std::clamp(spec.allpass_widener_hz, 40.0f, cached_fs * 0.4f) / cached_fs);
    ap_coeff = (t_ap - 1.0f) / (t_ap + 1.0f);
  }

  void reset()
  {
    widx = 0;
    ap_x1 = 0.0f;
    ap_y1 = 0.0f;
    fb_l = 0.0f;
    fb_r = 0.0f;
    lfo_phase = spec.lfo_init_phases;
    drift_hz = {0.0f, 0.0f, 0.0f};
    rng_state = {0x13579BDFu, 0x2468ACE1u, 0x9E3779B9u};
    engage_counter = 0;
    params_initialized = false;
    was_active = false;
    cached_fs = 0.0f;

    for (size_t v = 0; v < kNumLines; ++v)
    {
      std::fill(delay_ring[v], delay_ring[v] + kDelayBufSize, 0.0f);
      pre_lpf[v].reset();
      pre_emph[v].reset();
      de_emph[v].reset();
      post_lpf[v].reset();
      line_dc[v].reset();
    }
    for (size_t c = 0; c < kMaxChannels; ++c)
      wet_hpf[c].reset();
  }

  void process_block(const float* in_l, const float* in_r, float* out_l, float* out_r, int32_t num_frames,
                     const RockStarChorusParams& params, float fs, bool block_bypassed = false)
  {
    if (!in_l || !out_l || num_frames <= 0)
      return;

    const bool stereo_in = (in_r != nullptr && in_r != in_l);
    const bool stereo_out = (out_r != nullptr && out_r != out_l);

    if (block_bypassed || !params.enable)
    {
      if (out_l != in_l)
      {
        for (int32_t i = 0; i < num_frames; ++i)
          out_l[i] = in_l[i];
      }
      if (stereo_out)
      {
        const float* src_r = stereo_in ? in_r : in_l;
        if (out_r != src_r)
        {
          for (int32_t i = 0; i < num_frames; ++i)
            out_r[i] = src_r[i];
        }
      }
      if (was_active)
        reset();
      return;
    }

    was_active = true;
    ensure_sample_rate(fs);
    const float safe_fs = cached_fs;
    const float inv_fs = 1.0f / safe_fs;
    const float ms_to_samples = 0.001f * safe_fs;

    const float rate01 = std::clamp(params.rate, 0.0f, 1.0f);
    const float depth01 = std::clamp(params.depth, 0.0f, 1.0f);
    const float dim01_tgt = std::clamp(params.dimension, 0.0f, 1.0f);
    const float mix01_tgt = std::clamp(params.mix, 0.0f, 1.0f);

    const float rate_hz_tgt = spec.min_rate_hz * std::pow(spec.max_rate_hz / spec.min_rate_hz, rate01);
    const float depth_ms_tgt = depth01 * spec.max_mod_depth_ms;

    if (!params_initialized)
    {
      rate_hz_cur = rate_hz_tgt;
      depth_ms_cur = depth_ms_tgt;
      dim01_cur = dim01_tgt;
      mix01_cur = mix01_tgt;
      engage_counter = 0;
      params_initialized = true;
    }

    const float smooth_a = 1.0f - std::exp(-2.0f * kPi * spec.param_smooth_hz / safe_fs);
    const float drift_a = 1.0f - std::exp(-2.0f * kPi * spec.lfo_drift_bw_hz / safe_fs);
    const float max_delay_samp = static_cast<float>(kDelayBufSize - 8u);
    const float bias_offset = fast_tanh(spec.bbd_sat_drive * spec.bbd_sat_bias);
    const float inv_bbd_drive = 1.0f / spec.bbd_sat_drive;

    std::array<float, kNumLines> base_delay_samples{};
    for (size_t v = 0; v < kNumLines; ++v)
      base_delay_samples[v] = spec.voice_base_delay_ms[v] * ms_to_samples;

    for (int32_t i = 0; i < num_frames; ++i)
    {
      // Read inputs before overwriting in case buffers alias in-place
      const float in0 = sanitize_sample(in_l[i]);
      const float in1 = stereo_in ? sanitize_sample(in_r[i]) : in0;
      const float in_c = 0.5f * (in0 + in1);

      // 1-pole control smoothing
      rate_hz_cur += smooth_a * (rate_hz_tgt - rate_hz_cur);
      depth_ms_cur += smooth_a * (depth_ms_tgt - depth_ms_cur);
      dim01_cur += smooth_a * (dim01_tgt - dim01_cur);
      mix01_cur += smooth_a * (mix01_tgt - mix01_cur);

      const float excursion_samples = depth_ms_cur * ms_to_samples;
      const float cross_fb = spec.max_cross_feedback * dim01_cur; // strictly <= 0.15
      const float cross_mix = spec.max_dimension_cross_mix * dim01_cur;

      // Cross-feedback injection: R feeds L, L feeds R
      const std::array<float, kNumLines> line_in = {
          in0 + cross_fb * fb_r,
          in_c,
          in1 + cross_fb * fb_l,
      };

      widx = (widx + 1u) & kDelayBufMask;

      std::array<float, kNumLines> voice_out{};
      for (size_t v = 0; v < kNumLines; ++v)
      {
        // Random +-0.05 Hz frequency drift per LFO
        const float target_drift = spec.lfo_drift_max_hz * rs_detail::uniform_bipolar(rng_state[v]);
        drift_hz[v] += drift_a * (target_drift - drift_hz[v]);
        const float lfo_freq = std::max(0.05f, rate_hz_cur + drift_hz[v]);

        const float mod = rs_detail::eval_hybrid_lfo(lfo_phase[v]);
        lfo_phase[v] += lfo_freq * inv_fs;
        if (lfo_phase[v] >= 1.0f)
          lfo_phase[v] -= std::floor(lfo_phase[v]);

        // Pre-BBD: 7 kHz LPF + +6 dB @ 2 kHz high-shelf pre-emphasis
        const float pre_sig = pre_emph[v].tick(pre_lpf[v].tick(line_in[v]));
        delay_ring[v][widx] = pre_sig;

        // 4-point Lagrange interpolated modulated tap
        const float d_samp = std::clamp(base_delay_samples[v] + excursion_samples * mod, 2.0f, max_delay_samp);
        const float raw_tap = rs_detail::read_delay_lagrange4(delay_ring[v], kDelayBufMask, widx, d_samp);

        // Post-BBD: -6 dB @ 2 kHz de-emphasis + 6.5 kHz reconstruction LPF + asymmetric tanh soft-clipper
        const float de_sig = post_lpf[v].tick(de_emph[v].tick(raw_tap));
        const float clip_sig =
            (fast_tanh(spec.bbd_sat_drive * (de_sig + spec.bbd_sat_bias)) - bias_offset) * inv_bbd_drive;
        voice_out[v] = line_dc[v].tick(clip_sig);
      }

      // Cross-feedback state stays softly bounded via voice outputs
      fb_l = voice_out[0];
      fb_r = voice_out[2];

      // Tri-Chorus Stereo Matrix: Center (-3 dB phase-inverted) + Dimension stereo cross-blend
      const float c_inv = -spec.center_inv_gain * voice_out[1];
      const float tri_l = (voice_out[0] + c_inv + cross_mix * voice_out[2]) * spec.wet_trim;
      const float tri_r = (voice_out[2] + c_inv + cross_mix * voice_out[0]) * spec.wet_trim;

      // Hyper-80s Wet Post-Processing: 120 Hz HPF (Wet only) + 1st-order All-Pass widener on Right
      const float wet_l = wet_hpf[0].tick(tri_l);
      const float wet_r_hpf = wet_hpf[1].tick(tri_r);
      float wet_r = ap_coeff * wet_r_hpf + ap_x1 - ap_coeff * ap_y1;
      if (std::fabs(wet_r) < 1e-24f)
        wet_r = 0.0f;
      ap_x1 = wet_r_hpf;
      ap_y1 = wet_r;

      float dry_gain = 1.0f;
      float wet_gain = 0.0f;
      rs_detail::compute_rockstar_mix(mix01_cur, dry_gain, wet_gain);

      float y_l = dry_gain * in0 + wet_gain * wet_l;
      float y_r = dry_gain * in1 + wet_gain * wet_r;

      if (engage_counter < spec.engage_ramp_samples)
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

inline InstancePool<RockStarChorusInstance, 8>& rockstar_chorus_pool()
{
  static InstancePool<RockStarChorusInstance, 8> pool;
  return pool;
}

} // namespace hr_dsp

#endif // HEADRUSH_DSP_ROCKSTAR_CHORUS_H
