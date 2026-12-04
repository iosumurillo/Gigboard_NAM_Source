#ifndef HEADRUSH_DSP_BBD_DELAY_H
#define HEADRUSH_DSP_BBD_DELAY_H

#include "dsp_common.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace hr_dsp
{

/**
 * Calibrated physical & circuit specification for Memory BBD Analog Delay
 * (Boss DM-2 / EHX Deluxe Memory Man inspired):
 *   - Analog Compander: 2:1 compressor before delay loop + 1:2 expander at delay output
 *     (fast attack, 50 ms release) for percussive analog attack & clean tail floor
 *   - Clock-linked feedback anti-aliasing & warmth chain:
 *       1-pole 75 Hz sub-HPF -> +2.5 dB @ 400 Hz mid-bass warmth peak EQ ->
 *       4th-order Butterworth LPF (2 cascaded biquads: Q1=0.5412, Q2=1.3066) at 2.2..3.5 kHz
 *       -> warm asymmetric BBD saturation (repeats grow darker, thicker, more saturated)
 *   - Smoothed triangle LFO modulation (quadrature stereo BBD clock modulation)
 */
struct BbdDelaySpec
{
  float min_delay_ms = 32.0f;
  float max_delay_ms = 1520.0f; // fits cleanly inside 262144 buffer even at 96 kHz
  float right_clock_offset = 1.012f;
  float max_feedback = 0.90f;

  // Compander (NE570/SA571 style 2:1 / 1:2, 50 ms release)
  float comp_attack_ms = 2.5f;
  float comp_release_ms = 50.0f;
  float comp_threshold = 0.12f; // ~ -18.4 dBFS
  float exp_max_gain = 1.35f;
  float exp_min_gain = 0.65f;

  // BBD Loop Voicing & 4th-order Butterworth LPF (2.2 kHz DM-2 .. 3.5 kHz DMM)
  float loop_hpf_hz = 75.0f;
  float loop_mid_bump_hz = 400.0f;
  float loop_mid_bump_q = 0.90f;
  float loop_mid_bump_db = 2.50f;
  float lpf_dm2_hz = 2200.0f;
  float lpf_dmm_hz = 3500.0f;
  float bw4_q1 = 0.54119610f; // Butterworth 4th-order stage 1
  float bw4_q2 = 1.30656296f; // Butterworth 4th-order stage 2

  // Smoothed triangle LFO
  float min_lfo_hz = 0.05f;
  float max_lfo_hz = 6.00f;
  float max_lfo_depth_ms = 4.00f;

  // Warm BBD bucket saturation
  float sat_drive_min = 0.30f;
  float sat_drive_max = 0.75f;
  float sat_bias = 0.09f;
  float soft_limit_ceil = 0.94f;

  float param_smooth_hz = 18.0f;
  int32_t engage_ramp_samples = 64;
};

struct BbdDelayParams
{
  bool enable = true;
  float delay_ms = 300.0f;   // [32..1520 ms]
  float input_gain = 0.50f;  // [0..1] drives compander headroom & BBD saturation
  float feedback = 0.43f;    // [0..1] -> [0..0.98]
  float lfo_speed_hz = 0.70f;// [0.05..6.0 Hz]
  float lfo_depth = 0.25f;   // [0..1] -> [0..+-4.0 ms]
  float mix = 0.35f;         // [0..1]
  bool dark_dm2_mode = false;// false = 3.5 kHz DMM, true = 2.2 kHz DM-2 dark cushion
  bool trails = true;
};

struct BbdDelayInstance
{
  static constexpr size_t kDelayBufSize = 262144; // 2^18 power-of-2 ring buffer
  static constexpr size_t kDelayBufMask = kDelayBufSize - 1u;

  BbdDelaySpec spec{};

  float ring_l[kDelayBufSize]{};
  float ring_r[kDelayBufSize]{};
  size_t widx = 0;

  // Compander envelopes (L/R compressor & expander)
  float comp_env[kMaxChannels]{};
  float exp_env[kMaxChannels]{};

  // Feedback loop filters: 75 Hz HPF -> +2.5 dB @ 400 Hz -> 4th-order Butterworth LPF (2 biquads)
  OnePoleFilter loop_hpf[kMaxChannels]{};
  BiquadTdf2 loop_warmth[kMaxChannels]{};
  BiquadTdf2 loop_lpf1[kMaxChannels]{};
  BiquadTdf2 loop_lpf2[kMaxChannels]{};
  DcBlocker loop_dc[kMaxChannels]{};

  float fb_state_l = 0.0f;
  float fb_state_r = 0.0f;
  float lfo_phase = 0.0f;
  float cached_lpf_hz = -1.0f;

  // Smoothed parameters
  float delay_ms_cur = 300.0f;
  float gain_cur = 0.50f;
  float fb_cur = 0.43f;
  float lfo_depth_cur = 0.25f;
  float mix_cur = 0.35f;
  int32_t engage_counter = 0;
  bool params_initialized = false;
  bool was_active = false;
  float cached_fs = 0.0f;

  BbdDelayInstance() { reset(); }

  static inline float eval_smoothed_triangle(float phase01)
  {
    const float tri = 1.0f - 4.0f * std::fabs(phase01 - 0.5f);
    // Cubic softening avoids harsh velocity corners on analog triangle LFO
    return 1.35f * tri - 0.35f * tri * tri * tri;
  }

  void ensure_sample_rate(float fs)
  {
    if (std::fabs(fs - cached_fs) < 1.0f)
      return;
    cached_fs = std::max(fs, 8000.0f);
    for (size_t c = 0; c < kMaxChannels; ++c)
    {
      loop_hpf[c].set_hpf(cached_fs, spec.loop_hpf_hz);
      loop_warmth[c].set_peaking(cached_fs, spec.loop_mid_bump_hz, spec.loop_mid_bump_q, spec.loop_mid_bump_db);
      loop_dc[c].init(cached_fs, 12.0f);
    }
    cached_lpf_hz = -1.0f;
  }

  void reset()
  {
    widx = 0;
    fb_state_l = 0.0f;
    fb_state_r = 0.0f;
    lfo_phase = 0.0f;
    cached_lpf_hz = -1.0f;
    engage_counter = 0;
    params_initialized = false;
    was_active = false;
    cached_fs = 0.0f;
    for (size_t c = 0; c < kMaxChannels; ++c)
    {
      comp_env[c] = 0.0f;
      exp_env[c] = 0.0f;
      loop_hpf[c].reset();
      loop_warmth[c].reset();
      loop_lpf1[c].reset();
      loop_lpf2[c].reset();
      loop_dc[c].reset();
    }
    std::fill(ring_l, ring_l + kDelayBufSize, 0.0f);
    std::fill(ring_r, ring_r + kDelayBufSize, 0.0f);
  }

  void process_block(const float* in_l, const float* in_r, float* out_l, float* out_r, int32_t num_frames,
                     const BbdDelayParams& params, float fs, bool block_bypassed = false)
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

    const float delay_tgt_ms = std::clamp(params.delay_ms, spec.min_delay_ms, spec.max_delay_ms);
    const float gain_tgt = std::clamp(params.input_gain, 0.0f, 1.0f);
    const float fb_tgt = std::clamp(params.feedback, 0.0f, 1.0f) * spec.max_feedback;
    const float lfo_hz = std::clamp(params.lfo_speed_hz, spec.min_lfo_hz, spec.max_lfo_hz);
    const float lfo_depth_tgt = std::clamp(params.lfo_depth, 0.0f, 1.0f);
    const float mix_tgt = std::clamp(params.mix, 0.0f, 1.0f);

    if (!params_initialized)
    {
      delay_ms_cur = delay_tgt_ms;
      gain_cur = gain_tgt;
      fb_cur = fb_tgt;
      lfo_depth_cur = lfo_depth_tgt;
      mix_cur = mix_tgt;
      engage_counter = 0;
      params_initialized = true;
    }

    // 4th-order Butterworth LPF cutoff: 2.2 kHz (DM-2) .. 3.5 kHz (DMM), gently darkening on long delays
    const float base_lpf = params.dark_dm2_mode ? spec.lpf_dm2_hz : spec.lpf_dmm_hz;
    const float clock_norm = std::clamp((delay_ms_cur - 300.0f) / 1220.0f, 0.0f, 1.0f);
    const float lpf_hz = std::clamp(base_lpf * (1.0f - 0.16f * clock_norm), spec.lpf_dm2_hz * 0.85f, spec.lpf_dmm_hz);
    if (cached_lpf_hz < 0.0f || std::fabs(lpf_hz - cached_lpf_hz) > 12.0f)
    {
      for (size_t c = 0; c < kMaxChannels; ++c)
      {
        loop_lpf1[c].set_lpf(safe_fs, lpf_hz, spec.bw4_q1);
        loop_lpf2[c].set_lpf(safe_fs, lpf_hz, spec.bw4_q2);
      }
      cached_lpf_hz = lpf_hz;
    }

    const float smooth_a = 1.0f - std::exp(-2.0f * kPi * spec.param_smooth_hz / safe_fs);
    const float comp_att_a = 1.0f - std::exp(-1.0f / (0.001f * spec.comp_attack_ms * safe_fs));
    const float comp_rel_a = 1.0f - std::exp(-1.0f / (0.001f * spec.comp_release_ms * safe_fs));
    const float max_delay_samp = static_cast<float>(kDelayBufSize - 8u);
    const float sat_bias_t = fast_tanh(spec.sat_bias);

    for (int32_t i = 0; i < num_frames; ++i)
    {
      const float in0 = sanitize_sample(in_l[i]);
      const float in1 = stereo_in ? sanitize_sample(in_r[i]) : in0;

      // 1-pole control smoothing
      delay_ms_cur += smooth_a * (delay_tgt_ms - delay_ms_cur);
      gain_cur += smooth_a * (gain_tgt - gain_cur);
      fb_cur += smooth_a * (fb_tgt - fb_cur);
      lfo_depth_cur += smooth_a * (lfo_depth_tgt - lfo_depth_cur);
      mix_cur += smooth_a * (mix_tgt - mix_cur);

      // Input gain scaling (0.5x .. 1.6x) before BBD 2:1 compressor
      const float in_drive = 0.50f + 1.10f * gain_cur;
      const float pre[2] = {muted_by_bypass ? 0.0f : (in0 * in_drive), muted_by_bypass ? 0.0f : (in1 * in_drive)};

      // Stage A: 2:1 Compressor before entering the delay loop (fast attack, 50 ms release)
      float comp_in[2]{};
      for (size_t c = 0; c < kMaxChannels; ++c)
      {
        const float abs_x = std::fabs(pre[c]);
        const float ea = (abs_x > comp_env[c]) ? comp_att_a : comp_rel_a;
        comp_env[c] += ea * (abs_x - comp_env[c]);
        if (comp_env[c] < 1e-18f)
          comp_env[c] = 0.0f;
        const float comp_gain =
            (comp_env[c] > spec.comp_threshold) ? std::sqrt(spec.comp_threshold / comp_env[c]) : 1.0f;
        comp_in[c] = pre[c] * comp_gain;
      }

      // Smoothed triangle LFO (quadrature offset between L and R BBD clocks)
      float ph_r = lfo_phase + 0.25f;
      if (ph_r >= 1.0f)
        ph_r -= 1.0f;
      const float lfo_l = eval_smoothed_triangle(lfo_phase);
      const float lfo_r = eval_smoothed_triangle(ph_r);
      lfo_phase += lfo_hz * inv_fs;
      if (lfo_phase >= 1.0f)
        lfo_phase -= std::floor(lfo_phase);

      const float exc_ms = lfo_depth_cur * spec.max_lfo_depth_ms;
      const float d_samp_l = std::clamp((delay_ms_cur + exc_ms * lfo_l) * ms_to_samp, 4.0f, max_delay_samp);
      const float d_samp_r = std::clamp(
          (delay_ms_cur * spec.right_clock_offset + exc_ms * lfo_r) * ms_to_samp, 4.0f, max_delay_samp);

      // Write compressed input + warm dark feedback back into BBD loop
      widx = (widx + 1u) & kDelayBufMask;
      ring_l[widx] = comp_in[0] + fb_cur * fb_state_l;
      ring_r[widx] = comp_in[1] + fb_cur * fb_state_r;

      const float tap[2] = {
          delay_read_hermite(ring_l, kDelayBufMask, widx, d_samp_l),
          delay_read_hermite(ring_r, kDelayBufMask, widx, d_samp_r),
      };

      // Stage B: Loop anti-aliasing & warmth chain (75 Hz HPF -> +2.5 dB @ 400 Hz -> 4th-order BW LPF -> tanh sat)
      const float drive = spec.sat_drive_min + (spec.sat_drive_max - spec.sat_drive_min) * gain_cur;
      float filtered_fb[2]{};
      for (size_t c = 0; c < kMaxChannels; ++c)
      {
        const float hp = loop_hpf[c].tick_hpf(tap[c]);
        // Keep feedback loop unity-gain (no >0 dB peak boost inside loop -> prevents 400 Hz runaway/clipping)
        const float aa = loop_lpf2[c].tick(loop_lpf1[c].tick(hp));
        const float asym =
            (fast_tanh(aa * drive + spec.sat_bias) - sat_bias_t) / (drive * (1.0f - sat_bias_t * sat_bias_t));
        filtered_fb[c] = soft_limit(loop_dc[c].tick(asym), spec.soft_limit_ceil);
      }
      fb_state_l = filtered_fb[0];
      fb_state_r = filtered_fb[1];

      // Stage C: 1:2 Expander on delay output (matched 50 ms release -> percussive analog snap)
      float wet[2]{};
      for (size_t c = 0; c < kMaxChannels; ++c)
      {
        const float abs_y = std::fabs(filtered_fb[c]);
        const float ea = (abs_y > exp_env[c]) ? comp_att_a : comp_rel_a;
        exp_env[c] += ea * (abs_y - exp_env[c]);
        if (exp_env[c] < 1e-18f)
          exp_env[c] = 0.0f;
        const float exp_gain =
            std::clamp(exp_env[c] / std::max(1e-4f, spec.comp_threshold), spec.exp_min_gain, spec.exp_max_gain);
        wet[c] = filtered_fb[c] * exp_gain;
      }

      float dry_g = 1.0f, wet_g = 0.0f;
      rack_parallel_mix(mix_cur, dry_g, wet_g);
      float y_l = dry_g * in0 + wet_g * wet[0];
      float y_r = dry_g * in1 + wet_g * wet[1];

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

inline InstancePool<BbdDelayInstance, 4>& bbd_delay_pool()
{
  static InstancePool<BbdDelayInstance, 4> pool;
  return pool;
}

} // namespace hr_dsp

#endif // HEADRUSH_DSP_BBD_DELAY_H
