#ifndef HEADRUSH_DSP_WAKE_CHORUS_H
#define HEADRUSH_DSP_WAKE_CHORUS_H

#include "dsp_common.h"

#include <array>
#include <cmath>
#include <cstdint>

namespace hr_dsp
{

/**
 * Calibrated physical & voicing specification for the Catalinbread Wake Chorus:
 *   - 8-voice quadrature-phase chorus (Rate, Depth, Mix -> pure vibrato at Mix=1.0)
 *   - Independent clean polyphonic parallel sub-octave (-1 oct, Octave control)
 */
struct WakeChorusSpec
{
  // LFO rate bounds (Hz)
  float min_rate_hz = 0.08f;
  float max_rate_hz = 5.50f;

  // 8-voice staggered base delays (ms) to eliminate static comb peaks (80s/90s rack spread)
  std::array<float, 8> voice_base_delay_ms = {5.3f, 7.1f, 8.9f, 10.7f, 12.6f, 14.3f, 16.1f, 18.2f};

  // Max peak LFO excursion around each voice center delay (ms) at Depth = 1.0
  float max_mod_depth_ms = 3.60f;
  float min_mod_depth_ms = 0.15f;

  // BBD-inspired chorus branch tonal conditioning (Hz)
  float chorus_hpf_hz = 95.0f;
  float chorus_lpf_hz = 6200.0f;
  float chorus_wet_trim = 1.25f;

  // Parallel polyphonic sub-octave (-12 st) WOLA grain tuning
  float sub_grain_ms = 34.0f;
  float sub_safety_delay_samples = 16.0f;
  float sub_pre_lpf_hz = 2600.0f;
  float sub_post_hpf_hz = 32.0f;
  float sub_post_lpf_hz = 1850.0f;
  float sub_max_gain = 1.10f;

  // Control smoothing cutoff (Hz) for zipper-free real-time knob turns
  float param_smooth_hz = 30.0f;
};

struct WakeChorusParams
{
  bool enable = true;
  float rate = 0.35f;   // 0.0..1.0
  float depth = 0.50f;  // 0.0..1.0
  float mix = 0.50f;    // 0.0..1.0 (at ~1.0, dry chorus path fades out -> pure 8-voice vibrato)
  float octave = 0.0f;  // 0.0..1.0 independent parallel clean polyphonic sub-octave (-1 oct)
  float sync_hz = 0.0f; // > 0 overrides free-running Rate when tempo sync is active
};

namespace detail
{

inline float read_delay_hermite(const float* buf, size_t mask, size_t write_idx, float delay_samples)
{
  const float clamped = std::max(1.0f, delay_samples);
  const size_t int_d = static_cast<size_t>(clamped);
  const float t = clamped - static_cast<float>(int_d);

  const float xm1 = buf[(write_idx - int_d + 1u) & mask];
  const float x0 = buf[(write_idx - int_d) & mask];
  const float x1 = buf[(write_idx - int_d - 1u) & mask];
  const float x2 = buf[(write_idx - int_d - 2u) & mask];

  const float c0 = x0;
  const float c1 = 0.5f * (x1 - xm1);
  const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
  const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
  return ((c3 * t + c2) * t + c1) * t + c0;
}

inline void compute_mix_gains(float mix01, float& out_dry, float& out_wet)
{
  const float m = std::clamp(mix01, 0.0f, 1.0f);
  // Subtle dry dip past 50% arriving at pure 8-voice vibrato (dry=0) at Mix=1.0
  if (m <= 0.5f)
  {
    out_dry = 1.0f;
    out_wet = m * 2.0f * 0.72f;
  }
  else
  {
    const float u = (m - 0.5f) * 2.0f; // 0..1
    const float angle = 0.5f * kPi * u;
    out_dry = std::cos(angle);
    out_wet = 0.72f + 0.28f * std::sin(angle);
  }
}

} // namespace detail

struct WakeChorusInstance
{
  static constexpr size_t kNumVoices = 8;
  static constexpr size_t kDelayBufSize = 4096;
  static constexpr size_t kDelayBufMask = kDelayBufSize - 1u;

  WakeChorusSpec spec{};

  // Shared 8-voice quadrature LFO state (phasor rotation avoids per-sample sin/cos calls)
  float lfo_cos = 1.0f;
  float lfo_sin = 0.0f;
  std::array<float, kNumVoices> phase_cos_l{};
  std::array<float, kNumVoices> phase_sin_l{};
  std::array<float, kNumVoices> phase_cos_r{};
  std::array<float, kNumVoices> phase_sin_r{};
  std::array<float, kNumVoices> pan_weight_l{};
  std::array<float, kNumVoices> pan_weight_r{};
  bool trig_tables_init = false;

  // Per-channel chorus ring buffers and BBD conditioning filters
  float chorus_ring[kMaxChannels][kDelayBufSize]{};
  size_t chorus_widx = 0;
  BiquadTdf2 chorus_hpf[kMaxChannels]{};
  BiquadTdf2 chorus_lpf[kMaxChannels]{};
  DcBlocker chorus_dc[kMaxChannels]{};

  // Per-channel polyphonic -1 oct WOLA ring buffers (phase-locked across stereo channels)
  float sub_ring[kMaxChannels][kDelayBufSize]{};
  size_t sub_widx = 0;
  float sub_grain_phase = 0.0f;
  BiquadTdf2 sub_pre_lpf[kMaxChannels]{};
  BiquadTdf2 sub_post_hpf[kMaxChannels]{};
  BiquadTdf2 sub_post_lpf[kMaxChannels]{};
  DcBlocker sub_dc[kMaxChannels]{};

  // Smoothed parameters & sample-rate tracking
  float rate_hz_cur = 0.5f;
  float depth01_cur = 0.5f;
  float mix01_cur = 0.5f;
  float oct01_cur = 0.0f;
  bool params_initialized = false;
  bool was_active = false;
  float cached_fs = 0.0f;

  void init_trig_tables()
  {
    if (trig_tables_init)
      return;
    // Left channel: 8 evenly spaced phases (0 .. 7*pi/4); Right channel: shifted +pi/8 (22.5 deg)
    // Pan weights alternate left/right emphasis while keeping exact unity per-channel sum (sum = 8.0)
    static constexpr float kAlternatingBias[kNumVoices] = {
        1.18f, 0.82f, 1.18f, 0.82f, 1.18f, 0.82f, 1.18f, 0.82f};
    for (size_t v = 0; v < kNumVoices; ++v)
    {
      const float phi_l = static_cast<float>(v) * (0.25f * kPi);
      const float phi_r = phi_l + (0.125f * kPi);
      phase_cos_l[v] = std::cos(phi_l);
      phase_sin_l[v] = std::sin(phi_l);
      phase_cos_r[v] = std::cos(phi_r);
      phase_sin_r[v] = std::sin(phi_r);
      pan_weight_l[v] = kAlternatingBias[v] / static_cast<float>(kNumVoices);
      pan_weight_r[v] = kAlternatingBias[kNumVoices - 1u - v] / static_cast<float>(kNumVoices);
    }
    trig_tables_init = true;
  }

  void ensure_sample_rate(float fs)
  {
    init_trig_tables();
    if (std::fabs(fs - cached_fs) < 1.0f)
      return;
    cached_fs = std::max(fs, 8000.0f);
    for (size_t c = 0; c < kMaxChannels; ++c)
    {
      chorus_hpf[c].set_hpf(cached_fs, spec.chorus_hpf_hz, 0.7071f);
      chorus_lpf[c].set_lpf(cached_fs, spec.chorus_lpf_hz, 0.65f);
      chorus_dc[c].init(cached_fs, 15.0f);

      sub_pre_lpf[c].set_lpf(cached_fs, spec.sub_pre_lpf_hz, 0.7071f);
      sub_post_hpf[c].set_hpf(cached_fs, spec.sub_post_hpf_hz, 0.7071f);
      sub_post_lpf[c].set_lpf(cached_fs, spec.sub_post_lpf_hz, 0.65f);
      sub_dc[c].init(cached_fs, 15.0f);
    }
  }

  void reset()
  {
    lfo_cos = 1.0f;
    lfo_sin = 0.0f;
    chorus_widx = 0;
    sub_widx = 0;
    sub_grain_phase = 0.0f;
    params_initialized = false;
    was_active = false;
    cached_fs = 0.0f;

    for (size_t c = 0; c < kMaxChannels; ++c)
    {
      std::fill(chorus_ring[c], chorus_ring[c] + kDelayBufSize, 0.0f);
      std::fill(sub_ring[c], sub_ring[c] + kDelayBufSize, 0.0f);
      chorus_hpf[c].reset();
      chorus_lpf[c].reset();
      chorus_dc[c].reset();
      sub_pre_lpf[c].reset();
      sub_post_hpf[c].reset();
      sub_post_lpf[c].reset();
      sub_dc[c].reset();
    }
  }

  void process_block(float** out, uint32_t num_ch, int32_t num_frames, const WakeChorusParams& params, float fs,
                     bool block_bypassed = false)
  {
    if (!out || num_ch == 0 || num_frames <= 0)
      return;
    if (num_ch > kMaxChannels)
      num_ch = kMaxChannels;

    if (block_bypassed || !params.enable)
    {
      if (was_active)
        reset();
      return;
    }

    was_active = true;
    ensure_sample_rate(fs);
    const float safe_fs = cached_fs;
    const float ms_to_samples = 0.001f * safe_fs;

    const float rate01 = std::clamp(params.rate, 0.0f, 1.0f);
    const float depth01_tgt = std::clamp(params.depth, 0.0f, 1.0f);
    const float mix01_tgt = std::clamp(params.mix, 0.0f, 1.0f);
    const float oct01_tgt = std::clamp(params.octave, 0.0f, 1.0f);
    const float rate_hz_tgt = (params.sync_hz > 0.01f)
                                  ? std::clamp(params.sync_hz, spec.min_rate_hz, spec.max_rate_hz * 2.0f)
                                  : spec.min_rate_hz * std::pow(spec.max_rate_hz / spec.min_rate_hz, rate01);

    if (!params_initialized)
    {
      rate_hz_cur = rate_hz_tgt;
      depth01_cur = depth01_tgt;
      mix01_cur = mix01_tgt;
      oct01_cur = oct01_tgt;
      params_initialized = true;
    }

    const float smooth_a = 1.0f - std::exp(-2.0f * kPi * spec.param_smooth_hz / safe_fs);
    const float grain_len = std::clamp(spec.sub_grain_ms * ms_to_samples, 128.0f,
                                       static_cast<float>(kDelayBufSize) - 64.0f);
    const float grain_phase_inc = 1.0f / grain_len;
    const float max_chorus_delay = static_cast<float>(kDelayBufSize - 8u);

    float voice_center_samples[kNumVoices]{};
    for (size_t v = 0; v < kNumVoices; ++v)
      voice_center_samples[v] = spec.voice_base_delay_ms[v] * ms_to_samples;

    // Renormalize phasor amplitude once per block to prevent floating-point drift
    const float phasor_norm = 1.0f / std::max(std::sqrt(lfo_cos * lfo_cos + lfo_sin * lfo_sin), 1e-6f);
    lfo_cos *= phasor_norm;
    lfo_sin *= phasor_norm;

    const bool stereo = (num_ch >= 2 && out[0] && out[1]);
    float* ch0 = out[0];
    float* ch1 = stereo ? out[1] : nullptr;
    if (!ch0)
      return;

    for (int32_t i = 0; i < num_frames; ++i)
    {
      rate_hz_cur += smooth_a * (rate_hz_tgt - rate_hz_cur);
      depth01_cur += smooth_a * (depth01_tgt - depth01_cur);
      mix01_cur += smooth_a * (mix01_tgt - mix01_cur);
      oct01_cur += smooth_a * (oct01_tgt - oct01_cur);

      // Advance quadrature LFO via rotation
      const float omega = 2.0f * kPi * rate_hz_cur / safe_fs;
      const float rot_c = std::cos(omega);
      const float rot_s = std::sin(omega);
      const float next_c = lfo_cos * rot_c - lfo_sin * rot_s;
      const float next_s = lfo_sin * rot_c + lfo_cos * rot_s;
      lfo_cos = next_c;
      lfo_sin = next_s;

      // Nonlinear depth taper matches analog BBD feel across knob sweep
      const float depth_shaped = 0.20f * depth01_cur + 0.80f * depth01_cur * depth01_cur;
      const float excursion_ms =
          spec.min_mod_depth_ms + (spec.max_mod_depth_ms - spec.min_mod_depth_ms) * depth_shaped;
      const float excursion_samples = excursion_ms * ms_to_samples;

      chorus_widx = (chorus_widx + 1u) & kDelayBufMask;
      sub_widx = (sub_widx + 1u) & kDelayBufMask;

      // Dual-grain WOLA phase (A & B exact 180-deg out of phase, constant COLA gain = 1.0)
      const float p_a = sub_grain_phase;
      const float p_b = (p_a >= 0.5f) ? (p_a - 0.5f) : (p_a + 0.5f);
      sub_grain_phase += grain_phase_inc;
      if (sub_grain_phase >= 1.0f)
        sub_grain_phase -= 1.0f;

      const float d_a = spec.sub_safety_delay_samples + 0.5f * p_a * grain_len;
      const float d_b = spec.sub_safety_delay_samples + 0.5f * p_b * grain_len;
      const float win_a = 0.5f * (1.0f - std::cos(2.0f * kPi * p_a));
      const float win_b = 1.0f - win_a;

      float dry_gain = 1.0f;
      float wet_gain = 0.0f;
      detail::compute_mix_gains(mix01_cur, dry_gain, wet_gain);
      const float sub_gain = spec.sub_max_gain * (0.35f * oct01_cur + 0.65f * oct01_cur * oct01_cur);

      // Process Channel 0 (Left / Mono)
      const float in0 = sanitize_sample(ch0[i]);
      chorus_ring[0][chorus_widx] = chorus_hpf[0].tick(in0);
      sub_ring[0][sub_widx] = sub_pre_lpf[0].tick(in0);

      float wet0 = 0.0f;
      for (size_t v = 0; v < kNumVoices; ++v)
      {
        const float mod = lfo_sin * phase_cos_l[v] + lfo_cos * phase_sin_l[v];
        const float d = std::clamp(voice_center_samples[v] + excursion_samples * mod, 2.0f, max_chorus_delay);
        const float w = stereo ? pan_weight_l[v] : (1.0f / static_cast<float>(kNumVoices));
        wet0 += w * detail::read_delay_hermite(chorus_ring[0], kDelayBufMask, chorus_widx, d);
      }
      wet0 = chorus_dc[0].tick(chorus_lpf[0].tick(wet0)) * spec.chorus_wet_trim;

      float sub0 = 0.0f;
      if (sub_gain > 1e-5f)
      {
        const float g_a = detail::read_delay_hermite(sub_ring[0], kDelayBufMask, sub_widx, d_a);
        const float g_b = detail::read_delay_hermite(sub_ring[0], kDelayBufMask, sub_widx, d_b);
        sub0 = sub_dc[0].tick(sub_post_lpf[0].tick(sub_post_hpf[0].tick(win_a * g_a + win_b * g_b)));
      }
      ch0[i] = clamp_unit_fast(dry_gain * in0 + wet_gain * wet0 + sub_gain * sub0, 4.0f);

      if (stereo)
      {
        const float in1 = sanitize_sample(ch1[i]);
        chorus_ring[1][chorus_widx] = chorus_hpf[1].tick(in1);
        sub_ring[1][sub_widx] = sub_pre_lpf[1].tick(in1);

        float wet1 = 0.0f;
        for (size_t v = 0; v < kNumVoices; ++v)
        {
          const float mod = lfo_sin * phase_cos_r[v] + lfo_cos * phase_sin_r[v];
          const float d = std::clamp(voice_center_samples[v] + excursion_samples * mod, 2.0f, max_chorus_delay);
          wet1 += pan_weight_r[v] * detail::read_delay_hermite(chorus_ring[1], kDelayBufMask, chorus_widx, d);
        }
        wet1 = chorus_dc[1].tick(chorus_lpf[1].tick(wet1)) * spec.chorus_wet_trim;

        float sub1 = 0.0f;
        if (sub_gain > 1e-5f)
        {
          const float g_a = detail::read_delay_hermite(sub_ring[1], kDelayBufMask, sub_widx, d_a);
          const float g_b = detail::read_delay_hermite(sub_ring[1], kDelayBufMask, sub_widx, d_b);
          sub1 = sub_dc[1].tick(sub_post_lpf[1].tick(sub_post_hpf[1].tick(win_a * g_a + win_b * g_b)));
        }
        ch1[i] = clamp_unit_fast(dry_gain * in1 + wet_gain * wet1 + sub_gain * sub1, 4.0f);
      }
    }
  }
};

inline InstancePool<WakeChorusInstance, 8>& wake_chorus_pool()
{
  static InstancePool<WakeChorusInstance, 8> pool;
  return pool;
}

} // namespace hr_dsp

#endif // HEADRUSH_DSP_WAKE_CHORUS_H
