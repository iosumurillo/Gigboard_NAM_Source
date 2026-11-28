#ifndef HEADRUSH_DSP_WAKE_CHORUS_H
#define HEADRUSH_DSP_WAKE_CHORUS_H

#include "dsp_common.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace hr_dsp
{

/**
 * Calibrated physical & voicing specification for the Catalinbread Wake Chorus:
 *   - Mono/Stereo input -> True Stereo output
 *   - Shared single circular delay line with cubic Hermite interpolation & 8 taps
 *   - Non-uniform prime/golden-spaced base delays (6 ms .. 28 ms) to avoid static comb filtering
 *   - 4 non-integer-ratio sine-triangle hybrid LFOs driving +1 / -1 polarity pairs
 *   - Constant-power stereo panning across [-1.0 .. +1.0]
 *   - Parallel -1 octave polyphonic sub-octave generator conditioned at 60 Hz .. 800 Hz
 *   - BBD analog chorus bus conditioning (100 Hz HPF + 5.8 kHz LPF + mild tanh warmth)
 */
struct WakeChorusSpec
{
  // Master LFO rate bounds (Hz)
  float min_rate_hz = 0.15f;
  float max_rate_hz = 6.00f;

  // Non-uniform prime/golden base delays across 6..28 ms (eliminates metallic comb resonances)
  std::array<float, 8> voice_base_delay_ms = {6.13f, 8.27f, 10.91f, 13.73f, 16.97f, 20.53f, 24.11f, 27.97f};

  // 4 independent non-integer-ratio LFOs (liquid swarm without seasick pitch wobble)
  std::array<float, 4> lfo_ratios = {1.00f, 1.13f, 1.29f, 1.47f};
  std::array<float, 4> lfo_init_phases = {0.00f, 0.23f, 0.51f, 0.77f};

  // Voice LFO routing (paired +1 / -1 polarity across LFOs 0..3) and stereo pans [-1 .. +1]
  std::array<uint8_t, 8> voice_lfo_idx = {0u, 1u, 2u, 3u, 3u, 2u, 1u, 0u};
  std::array<float, 8> voice_lfo_pol = {+1.0f, +1.0f, +1.0f, +1.0f, -1.0f, -1.0f, -1.0f, -1.0f};
  std::array<float, 8> voice_pan = {-1.00f, +0.70f, -0.40f, +0.15f, -0.15f, +0.40f, -0.70f, +1.00f};

  // Excursion bounds (ms): 0.0 ms at Depth=0 .. +-3.5 ms at Depth=1
  float max_mod_depth_ms = 3.50f;
  float voice_norm = 0.42f;

  // Chorus bus BBD/analog conditioning (Hz) + gentle tape/analog tanh saturation
  float chorus_hpf_hz = 100.0f;
  float chorus_lpf_hz = 5800.0f;
  float chorus_sat_drive = 1.20f;

  // Parallel analog flip-flop sub-octave (-1 oct) + 350 Hz resonant LPF + 60..800 Hz conditioning
  float sub_pre_lpf_hz = 420.0f;
  float sub_flip_lpf_hz = 350.0f;
  float sub_flip_lpf_q = 1.15f;
  float sub_post_hpf_hz = 60.0f;
  float sub_post_lpf_hz = 800.0f;
  float sub_env_attack_ms = 4.0f;
  float sub_env_release_ms = 85.0f;
  float sub_hysteresis = 0.002f;
  float sub_sat_drive = 1.35f;
  float sub_max_gain = 1.15f;
  float sub_to_chorus_inject = 0.20f;

  // 1-pole control smoothing (Hz) and clickless bypass engage ramp (samples)
  float param_smooth_hz = 25.0f;
  int32_t engage_ramp_samples = 64;
};

struct WakeChorusParams
{
  bool enable = true;
  float rate = 0.35f;   // 0.0..1.0 normalized (mapped to 0.15..6.0 Hz)
  float depth = 0.50f;  // 0.0..1.0 (0.0..+-3.5 ms)
  float octave = 0.0f;  // 0.0..1.0 sub-octave blend into effect bus
  float mix = 0.50f;    // 0.0..1.0 (0%=Dry, 100%=Wet pure vibrato/ensemble + Octave)
  float sync_hz = 0.0f; // > 0 overrides normalized Rate when explicit Hz is requested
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

inline void compute_wake_mix_gains(float mix01, float& out_dry, float& out_wet)
{
  // Equal-power Dry/Wet balance: 0% -> (1, 0), 50% -> (0.707, 0.707), 100% -> (0, 1)
  const float angle = std::clamp(mix01, 0.0f, 1.0f) * (0.5f * kPi);
  out_dry = std::cos(angle);
  out_wet = std::sin(angle);
}

inline float eval_hybrid_tri_sine(float phase01)
{
  // Smoothed sine-triangle hybrid in [-1, +1] with rounded turnarounds and rich sweep linearity
  const float tri = 1.0f - 4.0f * std::fabs(phase01 - 0.5f);
  return 0.65f * std::sin(2.0f * kPi * phase01) + 0.35f * tri;
}

} // namespace detail

struct WakeChorusInstance
{
  static constexpr size_t kNumVoices = 8;
  static constexpr size_t kNumLfos = 4;
  static constexpr size_t kDelayBufSize = 8192;
  static constexpr size_t kDelayBufMask = kDelayBufSize - 1u;

  WakeChorusSpec spec{};

  // 4 independent staggered LFO phases in [0, 1)
  std::array<float, kNumLfos> lfo_phase{0.00f, 0.23f, 0.51f, 0.77f};

  // Constant-power L/R pan weights per voice
  std::array<float, kNumVoices> voice_gain_l{};
  std::array<float, kNumVoices> voice_gain_r{};
  bool pan_tables_init = false;

  // Single shared high-res circular delay buffer for the 8 modulated taps
  float chorus_ring[kDelayBufSize]{};
  size_t chorus_widx = 0;

  // Stereo BBD/analog chorus bus conditioning (HPF 100 Hz -> LPF 5.8 kHz -> tanh -> DC blocker)
  BiquadTdf2 chorus_hpf[kMaxChannels]{};
  BiquadTdf2 chorus_lpf[kMaxChannels]{};
  DcBlocker chorus_dc[kMaxChannels]{};

  // Parallel -1 octave analog flip-flop divider + 350 Hz resonant LPF + envelope tracking (60..800 Hz)
  float sub_flip_state = 1.0f;
  bool sub_schmitt_high = false;
  float sub_env = 0.0f;
  BiquadTdf2 sub_pre_lpf{};
  BiquadTdf2 sub_flip_lpf{};
  BiquadTdf2 sub_post_hpf{};
  BiquadTdf2 sub_post_lpf{};
  DcBlocker sub_dc{};

  // Smoothed parameters, engage ramp & sample-rate tracking
  float rate_hz_cur = 0.5f;
  float depth_ms_cur = 1.75f;
  float mix01_cur = 0.5f;
  float oct01_cur = 0.0f;
  int32_t engage_counter = 0;
  bool params_initialized = false;
  bool was_active = false;
  float cached_fs = 0.0f;

  void init_pan_tables()
  {
    if (pan_tables_init)
      return;
    for (size_t v = 0; v < kNumVoices; ++v)
    {
      const float p = std::clamp(spec.voice_pan[v], -1.0f, 1.0f);
      const float theta = (p + 1.0f) * (0.25f * kPi);
      voice_gain_l[v] = std::cos(theta) * spec.voice_norm;
      voice_gain_r[v] = std::sin(theta) * spec.voice_norm;
    }
    pan_tables_init = true;
  }

  void ensure_sample_rate(float fs)
  {
    init_pan_tables();
    if (std::fabs(fs - cached_fs) < 1.0f)
      return;
    cached_fs = std::max(fs, 8000.0f);
    for (size_t c = 0; c < kMaxChannels; ++c)
    {
      chorus_hpf[c].set_hpf(cached_fs, spec.chorus_hpf_hz, 0.7071f);
      chorus_lpf[c].set_lpf(cached_fs, spec.chorus_lpf_hz, 0.7071f);
      chorus_dc[c].init(cached_fs, 15.0f);
    }
    sub_pre_lpf.set_lpf(cached_fs, spec.sub_pre_lpf_hz, 0.7071f);
    sub_flip_lpf.set_lpf(cached_fs, spec.sub_flip_lpf_hz, spec.sub_flip_lpf_q);
    sub_post_hpf.set_hpf(cached_fs, spec.sub_post_hpf_hz, 0.7071f);
    sub_post_lpf.set_lpf(cached_fs, spec.sub_post_lpf_hz, 0.7071f);
    sub_dc.init(cached_fs, 15.0f);
  }

  void reset()
  {
    lfo_phase = spec.lfo_init_phases;
    chorus_widx = 0;
    sub_flip_state = 1.0f;
    sub_schmitt_high = false;
    sub_env = 0.0f;
    engage_counter = 0;
    params_initialized = false;
    was_active = false;
    cached_fs = 0.0f;

    std::fill(chorus_ring, chorus_ring + kDelayBufSize, 0.0f);
    for (size_t c = 0; c < kMaxChannels; ++c)
    {
      chorus_hpf[c].reset();
      chorus_lpf[c].reset();
      chorus_dc[c].reset();
    }
    sub_pre_lpf.reset();
    sub_flip_lpf.reset();
    sub_post_hpf.reset();
    sub_post_lpf.reset();
    sub_dc.reset();
  }

  void process_block(const float* in_l, const float* in_r, float* out_l, float* out_r, int32_t num_frames,
                     const WakeChorusParams& params, float fs, bool block_bypassed = false)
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
    const float ms_to_samples = 0.001f * safe_fs;

    const float rate01 = std::clamp(params.rate, 0.0f, 1.0f);
    const float depth01 = std::clamp(params.depth, 0.0f, 1.0f);
    const float oct01_tgt = std::clamp(params.octave, 0.0f, 1.0f);
    const float mix01_tgt = std::clamp(params.mix, 0.0f, 1.0f);

    const float rate_hz_tgt =
        (params.sync_hz > 0.01f)
            ? std::clamp(params.sync_hz, spec.min_rate_hz, spec.max_rate_hz * 2.0f)
            : spec.min_rate_hz * std::pow(spec.max_rate_hz / spec.min_rate_hz, rate01);
    const float depth_ms_tgt = depth01 * spec.max_mod_depth_ms;

    if (!params_initialized)
    {
      rate_hz_cur = rate_hz_tgt;
      depth_ms_cur = depth_ms_tgt;
      oct01_cur = oct01_tgt;
      mix01_cur = mix01_tgt;
      engage_counter = 0;
      params_initialized = true;
    }

    const float smooth_a = 1.0f - std::exp(-2.0f * kPi * spec.param_smooth_hz / safe_fs);
    const float inv_fs = 1.0f / safe_fs;
    const float sub_att_a = 1.0f - std::exp(-1.0f / (0.001f * spec.sub_env_attack_ms * safe_fs));
    const float sub_rel_a = 1.0f - std::exp(-1.0f / (0.001f * spec.sub_env_release_ms * safe_fs));
    const float max_chorus_delay = static_cast<float>(kDelayBufSize - 8u);
    const float inv_chorus_sat = 1.0f / spec.chorus_sat_drive;
    const float inv_sub_sat = 1.0f / spec.sub_sat_drive;

    std::array<float, kNumVoices> voice_center_samples{};
    for (size_t v = 0; v < kNumVoices; ++v)
      voice_center_samples[v] = spec.voice_base_delay_ms[v] * ms_to_samples;

    for (int32_t i = 0; i < num_frames; ++i)
    {
      // Read inputs first to support in-place processing (out_l == in_l, out_r == in_r)
      const float in0 = sanitize_sample(in_l[i]);
      const float in1 = stereo_in ? sanitize_sample(in_r[i]) : in0;
      const float mono_in = stereo_in ? (0.5f * (in0 + in1)) : in0;

      // 1-pole parameter smoothing
      rate_hz_cur += smooth_a * (rate_hz_tgt - rate_hz_cur);
      depth_ms_cur += smooth_a * (depth_ms_tgt - depth_ms_cur);
      oct01_cur += smooth_a * (oct01_tgt - oct01_cur);
      mix01_cur += smooth_a * (mix01_tgt - mix01_cur);

      // Advance 4 independent non-integer-ratio LFOs
      std::array<float, kNumLfos> lfo_val{};
      for (size_t l = 0; l < kNumLfos; ++l)
      {
        lfo_val[l] = detail::eval_hybrid_tri_sine(lfo_phase[l]);
        lfo_phase[l] += (rate_hz_cur * spec.lfo_ratios[l]) * inv_fs;
        if (lfo_phase[l] >= 1.0f)
          lfo_phase[l] -= std::floor(lfo_phase[l]);
      }

      const float excursion_samples = depth_ms_cur * ms_to_samples;

      chorus_widx = (chorus_widx + 1u) & kDelayBufMask;

      // Step 2: Parallel analog flip-flop -1 octave divider + 350 Hz resonant LPF + envelope tracking
      const float sub_pre = sub_pre_lpf.tick(mono_in);
      const float rect_abs = std::fabs(sub_pre);
      // Track RMS-equivalent envelope cleanly (~pi/2 * mean(|x|) scales square wave -> fundamental)
      const float env_a = (rect_abs > sub_env) ? sub_att_a : sub_rel_a;
      sub_env += env_a * (rect_abs - sub_env);
      const float hyst = std::max(spec.sub_hysteresis, 0.12f * sub_env);
      if (!sub_schmitt_high && sub_pre > hyst)
      {
        sub_schmitt_high = true;
        sub_flip_state = -sub_flip_state;
      }
      else if (sub_schmitt_high && sub_pre < -hyst)
      {
        sub_schmitt_high = false;
      }

      const float sub_gain = spec.sub_max_gain * oct01_cur;
      // Keep filters primed seamlessly; mix according to sub_gain
      const float sub_res = sub_flip_lpf.tick(sub_flip_state * (1.25f * sub_env));
      float sub_bus = 0.0f;
      if (sub_gain > 1e-5f)
      {
        const float sub_sat = fast_tanh(spec.sub_sat_drive * sub_res) * inv_sub_sat;
        sub_bus = sub_gain * sub_dc.tick(sub_post_lpf.tick(sub_post_hpf.tick(sub_sat)));
      }

      // Write mono input + subtle conditioned sub-octave injection into single shared circular buffer
      chorus_ring[chorus_widx] = mono_in + spec.sub_to_chorus_inject * sub_bus;

      // Step 1: Read 8 independent Hermite-interpolated taps and pan with constant-power law
      float sum_l = 0.0f;
      float sum_r = 0.0f;
      for (size_t v = 0; v < kNumVoices; ++v)
      {
        const float mod = spec.voice_lfo_pol[v] * lfo_val[spec.voice_lfo_idx[v]];
        const float delay_samp =
            std::clamp(voice_center_samples[v] + excursion_samples * mod, 2.0f, max_chorus_delay);
        const float tap = detail::read_delay_hermite(chorus_ring, kDelayBufMask, chorus_widx, delay_samp);
        sum_l += voice_gain_l[v] * tap;
        sum_r += voice_gain_r[v] * tap;
      }

      // Step 3: BBD/Analog chorus bus conditioning (100 Hz HPF -> 5.8 kHz LPF -> mild tanh saturation -> DC)
      const float filt_l = chorus_dc[0].tick(chorus_lpf[0].tick(chorus_hpf[0].tick(sum_l)));
      const float filt_r = chorus_dc[1].tick(chorus_lpf[1].tick(chorus_hpf[1].tick(sum_r)));
      const float chorus_l = fast_tanh(spec.chorus_sat_drive * filt_l) * inv_chorus_sat;
      const float chorus_r = fast_tanh(spec.chorus_sat_drive * filt_r) * inv_chorus_sat;

      // Combine 8-voice wet chorus sum + conditioned parallel sub-octave
      const float wet_l = chorus_l + sub_bus;
      const float wet_r = chorus_r + sub_bus;

      // Step 4: Equal-power Dry/Wet balance (Mix=0% -> pure Dry, Mix=100% -> pure Wet/vibrato)
      float dry_gain = 1.0f;
      float wet_gain = 0.0f;
      detail::compute_wake_mix_gains(mix01_cur, dry_gain, wet_gain);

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

  // Convenience overload matching float** bus signature
  void process_block(float** out, uint32_t num_ch, int32_t num_frames, const WakeChorusParams& params, float fs,
                     bool block_bypassed = false)
  {
    if (!out || num_ch == 0 || !out[0])
      return;
    float* out_l = out[0];
    float* out_r = (num_ch >= 2 && out[1] && out[1] != out[0]) ? out[1] : nullptr;
    process_block(out_l, out_r, out_l, out_r, num_frames, params, fs, block_bypassed);
  }
};

inline InstancePool<WakeChorusInstance, 8>& wake_chorus_pool()
{
  static InstancePool<WakeChorusInstance, 8> pool;
  return pool;
}

} // namespace hr_dsp

#endif // HEADRUSH_DSP_WAKE_CHORUS_H
