#ifndef HEADRUSH_DSP_CAB_ENHANCE_H
#define HEADRUSH_DSP_CAB_ENHANCE_H

#include "dsp_common.h"

namespace hr_dsp
{

struct CabEnhanceParams
{
  bool enable = true;
  float breakup = 0.22f;    // 0.0..1.0 speaker coil thermal compression + band-limited cone breakup
  float er_mix = 0.06f;     // 0.0..0.50 short stereo early reflections mix
  float er_size = 1.00f;    // 0.5..1.5 room reflection time scale
  bool polarity_180 = false;// discrete 0 deg / 180 deg phase flip
  float phase_deg = 0.0f;   // 0.0..180.0 continuous all-pass phase shift at pivot
  float phase_hz = 200.0f;  // 40.0..2000.0 pivot frequency (Hz)
  float delay_ms = 0.0f;    // 0.0..50.0 sub-sample alignment delay (ms)
  float analog_harmonics = 0.15f; // 0.0..1.0 subtle harmonic sheen
  float analog_sustain = 0.00f;   // 0.0..1.0 OFF by default -> preserves natural pick dynamics
  float analog_console = 0.12f;   // 0.0..1.0 light console warmth
  float presence_db = 0.8f;       // -3.0..4.5 dB subtle open 12" speaker presence @ 2.6 kHz (Q=0.70)
  float hicut_hz = 7500.0f;       // 0.0=off or 3500..12000 Hz gentle ultrasonic fizz roll-off
};

/**
 * Per-channel 2x cascaded 1st-order All-Pass phase rotator + polarity inverter.
 * Exact flat |H(w)| = 1.0 across all frequencies for phase_deg >= 2.0 deg,
 * smooth crossfade from 0..2 deg to avoid DC/Nyquist coefficient singularities.
 */
struct PhaseAlignChannel
{
  float ap1_z = 0.0f;
  float ap2_z = 0.0f;
  float c_cur = 0.0f;
  float ap_mix_cur = 0.0f;
  float pol_cur = 0.0f;
  bool initialized = false;

  void reset()
  {
    ap1_z = 0.0f;
    ap2_z = 0.0f;
    c_cur = 0.0f;
    ap_mix_cur = 0.0f;
    pol_cur = 0.0f;
    initialized = false;
  }

  static void compute_allpass_coeff(float fs, float phase_deg, float phase_hz, float& out_c, float& out_mix)
  {
    const float deg = std::clamp(phase_deg, 0.0f, 180.0f);
    if (deg < 0.05f)
    {
      out_c = 0.9f;
      out_mix = 0.0f;
      return;
    }
    const float f0 = std::clamp(phase_hz, 40.0f, std::min(2000.0f, fs * 0.40f));
    const float omega_c = 2.0f * kPi * f0 / fs;
    const float tan_half_wc = std::tan(0.5f * omega_c);
    // Clamp effective design angle slightly above 0 to keep alpha finite and well-conditioned.
    const float design_deg = std::clamp(deg, 2.0f, 180.0f);
    const float phi_quarter = 0.25f * (design_deg * (kPi / 180.0f));
    const float alpha = tan_half_wc / std::max(std::tan(phi_quarter), 1e-4f);
    out_c = std::clamp((alpha - 1.0f) / (alpha + 1.0f), -0.992f, 0.992f);
    out_mix = (deg < 2.0f) ? (deg * 0.5f) : 1.0f;
  }

  void process_block(float* buf, int32_t n, bool polarity_180, float phase_deg, float phase_hz, float fs)
  {
    if (!buf || n <= 0)
      return;

    const float pol_target = polarity_180 ? -1.0f : 1.0f;
    float c_target = 0.0f;
    float ap_mix_target = 0.0f;
    compute_allpass_coeff(fs, phase_deg, phase_hz, c_target, ap_mix_target);

    if (!initialized)
    {
      pol_cur = pol_target;
      c_cur = c_target;
      ap_mix_cur = ap_mix_target;
      initialized = true;
    }

    // Steady-state fast paths
    const bool pol_settled = (std::fabs(pol_target - pol_cur) < 1e-5f);
    const bool ap_off = (ap_mix_target < 1e-4f && ap_mix_cur < 1e-4f);
    if (pol_settled && ap_off)
    {
      if (pol_target < 0.0f)
        apply_gain_block(buf, n, -1.0f);
      return;
    }

    const float pol_step = 1.0f / std::max(0.002f * fs, 16.0f); // ~2 ms click-free polarity ramp
    const float c_slew = 0.015f;

    for (int32_t i = 0; i < n; ++i)
    {
      if (std::fabs(pol_target - pol_cur) <= pol_step)
        pol_cur = pol_target;
      else
        pol_cur += (pol_target > pol_cur) ? pol_step : -pol_step;

      c_cur += c_slew * (c_target - c_cur);
      ap_mix_cur += 0.02f * (ap_mix_target - ap_mix_cur);

      const float x = sanitize_sample(buf[i]) * pol_cur;
      if (ap_mix_cur > 1e-5f)
      {
        const float c = c_cur;
        const float y1 = c * x + ap1_z;
        ap1_z = x - c * y1;
        const float y2 = c * y1 + ap2_z;
        ap2_z = y1 - c * y2;
        if (std::fabs(ap1_z) < 1e-24f)
          ap1_z = 0.0f;
        if (std::fabs(ap2_z) < 1e-24f)
          ap2_z = 0.0f;
        buf[i] = x + ap_mix_cur * (y2 - x);
      }
      else
      {
        buf[i] = x;
      }
    }
  }
};

/**
 * Glitch-free fractional alignment delay (0.0..50.0 ms, 4-point Catmull-Rom interpolation)
 * using dual-tap cosine crossfading when delay_ms changes at runtime.
 */
struct AlignDelayChannel
{
  static constexpr size_t kBufSize = 8192; // power of 2; covers 50 ms even at 96 kHz
  static constexpr size_t kBufMask = kBufSize - 1;

  float ring[kBufSize]{};
  size_t widx = 0;
  float tap_a = 0.0f;
  float tap_b = 0.0f;
  float target_latched = 0.0f;
  int32_t xfade_pos = 0;
  int32_t xfade_len = 0;
  bool xfading = false;
  bool initialized = false;

  void reset()
  {
    std::fill(ring, ring + kBufSize, 0.0f);
    widx = 0;
    tap_a = 0.0f;
    tap_b = 0.0f;
    target_latched = 0.0f;
    xfade_pos = 0;
    xfading = false;
    initialized = false;
  }

  inline float read_cubic(float delay_samples) const
  {
    const float max_d = static_cast<float>(kBufSize - 4);
    const float d = std::clamp(delay_samples, 0.0f, max_d);
    const size_t i0 = static_cast<size_t>(d);
    const float frac = d - static_cast<float>(i0);

    const float ym1 = ring[(widx - i0 + 1) & kBufMask];
    const float y0 = ring[(widx - i0) & kBufMask];
    const float y1 = ring[(widx - i0 - 1) & kBufMask];
    const float y2 = ring[(widx - i0 - 2) & kBufMask];

    // 4-point Catmull-Rom spline
    const float c0 = y0;
    const float c1 = 0.5f * (y1 - ym1);
    const float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
    const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
    return ((c3 * frac + c2) * frac + c1) * frac + c0;
  }

  void process_block(float* buf, int32_t n, float delay_ms, float fs)
  {
    if (!buf || n <= 0)
      return;

    const float clamped_ms = std::clamp(delay_ms, 0.0f, 50.0f);
    const float max_s = static_cast<float>(kBufSize - 4);
    const float target_s = std::clamp(clamped_ms * 0.001f * fs, 0.0f, max_s);

    if (!initialized)
    {
      tap_a = target_s;
      tap_b = target_s;
      target_latched = target_s;
      xfading = false;
      xfade_len = std::max<int32_t>(static_cast<int32_t>(0.012f * fs), 128);
      initialized = true;
    }

    if (!xfading && std::fabs(target_s - tap_a) > 0.05f)
    {
      tap_b = target_s;
      target_latched = target_s;
      xfade_pos = 0;
      xfade_len = std::max<int32_t>(static_cast<int32_t>(0.012f * fs), 128);
      xfading = true;
    }
    else if (xfading)
    {
      target_latched = target_s;
    }

    // Zero-cost exact passthrough when delay is 0.0 ms and ring already settled
    if (!xfading && tap_a < 1e-4f)
    {
      for (int32_t i = 0; i < n; ++i)
      {
        widx = (widx + 1) & kBufMask;
        ring[widx] = sanitize_sample(buf[i]);
      }
      return;
    }

    for (int32_t i = 0; i < n; ++i)
    {
      widx = (widx + 1) & kBufMask;
      ring[widx] = sanitize_sample(buf[i]);

      if (!xfading)
      {
        buf[i] = read_cubic(tap_a);
      }
      else
      {
        const float a = read_cubic(tap_a);
        const float b = read_cubic(tap_b);
        const float t = static_cast<float>(xfade_pos) / static_cast<float>(xfade_len);
        const float w = 0.5f * (1.0f - std::cos(kPi * t)); // raised-cosine crossfade
        buf[i] = a + w * (b - a);
        ++xfade_pos;
        if (xfade_pos >= xfade_len)
        {
          tap_a = tap_b;
          xfading = false;
          if (std::fabs(target_latched - tap_a) > 0.05f)
          {
            tap_b = target_latched;
            xfade_pos = 0;
            xfading = true;
          }
        }
      }
    }
  }
};

/**
 * Single-channel global Analog Bloom stage:
 *   1. Parallel upward micro-sustain on decaying note tails (transient-preserving, noise-gated)
 *   2. 2x-oversampled band-limited 2f0/3f0 harmonic bloom (1.1 - 5.2 kHz exciter, rolled off >6.5 kHz)
 *   3. 2x-oversampled Console/Tape output transformer hysteresis & even/odd sheen
 */
struct AnalogBloomChannel
{
  PolyphaseHalfband2x os{};
  BiquadTdf2 bloom_hpf{};
  BiquadTdf2 bloom_lpf{};
  BiquadTdf2 bloom_post_hpf{};
  BiquadTdf2 bloom_post_lpf{};
  DcBlocker dc_post{};
  float env_fast = 0.0f;
  float env_slow = 0.0f;
  float fs_cached = 0.0f;

  void reset()
  {
    os.reset();
    bloom_hpf.reset();
    bloom_lpf.reset();
    bloom_post_hpf.reset();
    bloom_post_lpf.reset();
    dc_post.reset();
    env_fast = 0.0f;
    env_slow = 0.0f;
    fs_cached = 0.0f;
  }

  void ensure_filters(float fs)
  {
    if (std::fabs(fs - fs_cached) < 1.0f)
      return;
    const float os_fs = fs * 2.0f;
    bloom_hpf.set_hpf(os_fs, 1100.0f, 0.707f);
    bloom_lpf.set_lpf(os_fs, 5200.0f, 0.707f);
    bloom_post_hpf.set_hpf(os_fs, 800.0f, 0.707f);
    bloom_post_lpf.set_lpf(os_fs, 6500.0f, 0.707f);
    dc_post.init(fs, 15.0f);
    fs_cached = fs;
  }

  void process_block(float* buf, int32_t n, float harmonics, float sustain, float console, float fs)
  {
    if (!buf || n <= 0)
      return;
    if (harmonics <= 1e-4f && sustain <= 1e-4f && console <= 1e-4f)
      return;

    const float k_harm = std::clamp(harmonics, 0.0f, 1.0f);
    const float k_sust = std::clamp(sustain, 0.0f, 1.0f);
    const float k_cons = std::clamp(console, 0.0f, 1.0f);
    ensure_filters(fs);

    const float fast_atk = 1.0f - std::exp(-1.0f / (0.003f * fs));
    const float fast_rel = 1.0f - std::exp(-1.0f / (0.060f * fs));
    const float slow_atk = 1.0f - std::exp(-1.0f / (0.050f * fs));
    const float slow_rel = 1.0f - std::exp(-1.0f / (0.220f * fs));

    for (int32_t i = 0; i < n; ++i)
    {
      float x = sanitize_sample(buf[i]);
      const float ax = std::fabs(x);
      env_fast += ((ax > env_fast) ? fast_atk : fast_rel) * (ax - env_fast);
      env_slow += ((ax > env_slow) ? slow_atk : slow_rel) * (ax - env_slow);
      if (std::fabs(env_fast) < 1e-24f)
        env_fast = 0.0f;
      if (std::fabs(env_slow) < 1e-24f)
        env_slow = 0.0f;

      if (k_sust > 1e-4f)
      {
        const float gate = std::clamp((env_slow - 0.00125f) / (0.0040f - 0.00125f), 0.0f, 1.0f);
        const float tail_factor = std::clamp(env_slow / (env_fast + 1e-6f), 0.0f, 1.0f);
        const float tail_weight = (0.08f / (env_slow + 0.08f)) * (1.0f - std::min(env_slow / 0.45f, 1.0f));
        const float up_gain = 1.0f + k_sust * 1.40f * gate * tail_factor * tail_weight;
        x *= up_gain;
      }

      if (k_harm > 1e-4f || k_cons > 1e-4f)
      {
        auto tick_os = [&](float u) -> float
        {
          if (k_harm > 1e-4f)
          {
            const float b = bloom_lpf.tick(bloom_hpf.tick(u));
            const float b_even = (b * b) / (1.0f + 1.5f * std::fabs(b));
            const float b_odd = fast_tanh(b * 1.45f) - b * (1.0f / 1.45f);
            const float h = bloom_post_lpf.tick(bloom_post_hpf.tick(0.70f * b_even + 0.30f * b_odd));
            u += k_harm * 0.28f * h;
          }
          if (k_cons > 1e-4f)
          {
            const float drive_c = 1.0f + 0.45f * k_cons;
            const float asym_c = 0.045f * k_cons;
            const float y_tr = (fast_tanh(u * drive_c + asym_c) - fast_tanh(asym_c)) / drive_c;
            u += k_cons * 0.55f * (y_tr - u);
          }
          return u;
        };

        float os0 = 0.0f;
        float os1 = 0.0f;
        os.upsample(x, os0, os1);
        const float y = dc_post.tick(os.downsample(tick_os(os0), tick_os(os1)));
        buf[i] = clamp_unit_fast(y, 4.0f);
      }
      else
      {
        buf[i] = clamp_unit_fast(x, 4.0f);
      }
    }
  }
};

/**
 * Stereo Cab / IR post-enhancement processor:
 *   1. Voice-coil thermal RMS compression & band-limited cone breakup (360..5500 Hz)
 *   2. Global Analog Bloom (parallel upward sustain + 2x-oversampled harmonics + console)
 *   3. Short stereo Early Reflections (wood-damped, mono-compatible)
 *   4. Polarity flip (0/180 deg) + Continuous All-Pass phase alignment (0..180 deg)
 *   5. Sub-sample alignment delay (0.0..50.0 ms)
 */
struct CabPostStage
{
  // Stage 1: Speaker coil/cone dynamics
  BiquadTdf2 split_lp[kMaxChannels]{};
  BiquadTdf2 cone_lp[kMaxChannels]{};
  float coil_env[kMaxChannels]{};

  // Stage 2: Global Analog Bloom
  AnalogBloomChannel bloom_ch[kMaxChannels]{};

  // Stage 2.5: Subtle Open Speaker Presence (2.6 kHz, Q=0.70) + Gentle Ultrasonic Fizz Roll-Off
  // NOTE: All members MUST be zero-initialized so InstancePool<CabPostStage, 16> stays in .bss (NOBITS)!
  BiquadTdf2 voice_pres[kMaxChannels]{};
  BiquadTdf2 voice_hicut[kMaxChannels]{};
  float pres_db_cached = 0.0f;
  float hicut_hz_cached = 0.0f;
  bool voicing_configured = false;

  // Stage 3: Early reflections ring buffers (1024 samples = >21 ms @ 48 kHz)
  static constexpr size_t kErBufSize = 2048; // supports up to 96 kHz
  static constexpr size_t kErBufMask = kErBufSize - 1;
  float er_ring[kMaxChannels][kErBufSize]{};
  size_t er_widx = 0;
  BiquadTdf2 er_hpf[kMaxChannels]{};
  BiquadTdf2 er_lpf[kMaxChannels]{};
  float er_mix_cur = 0.0f;

  // Stages 4 & 5: Phase + Delay
  PhaseAlignChannel phase_ch[kMaxChannels]{};
  AlignDelayChannel delay_ch[kMaxChannels]{};

  float fs_cached = 0.0f;
  bool was_active = false;

  void reset()
  {
    for (size_t c = 0; c < kMaxChannels; ++c)
    {
      split_lp[c].reset();
      cone_lp[c].reset();
      coil_env[c] = 0.0f;
      bloom_ch[c].reset();
      voice_pres[c].reset();
      voice_hicut[c].reset();
      std::fill(er_ring[c], er_ring[c] + kErBufSize, 0.0f);
      er_hpf[c].reset();
      er_lpf[c].reset();
      phase_ch[c].reset();
      delay_ch[c].reset();
    }
    er_widx = 0;
    er_mix_cur = 0.0f;
    fs_cached = 0.0f;
    pres_db_cached = 0.0f;
    hicut_hz_cached = 0.0f;
    voicing_configured = false;
    was_active = false;
  }

  void ensure_filters(float fs)
  {
    if (std::fabs(fs - fs_cached) < 1.0f)
      return;
    for (size_t c = 0; c < kMaxChannels; ++c)
    {
      split_lp[c].set_lpf(fs, 360.0f, 0.707f);
      cone_lp[c].set_lpf(fs, 5500.0f, 0.707f);
      er_hpf[c].set_hpf(fs, 135.0f, 0.707f);
      er_lpf[c].set_lpf(fs, 4800.0f, 0.707f);
    }
    fs_cached = fs;
  }

  void ensure_voicing(float fs, float presence_db, float hicut_hz)
  {
    const float p_clamped = std::clamp(presence_db, -3.0f, 4.5f);
    if (!voicing_configured || std::fabs(p_clamped - pres_db_cached) > 0.02f)
    {
      for (size_t c = 0; c < kMaxChannels; ++c)
        voice_pres[c].set_peaking(fs, 2600.0f, 0.70f, p_clamped);
      pres_db_cached = p_clamped;
    }
    const float hc_clamped = (hicut_hz >= 3000.0f) ? std::clamp(hicut_hz, 3500.0f, std::min(12000.0f, 0.42f * fs)) : 0.0f;
    if (!voicing_configured || std::fabs(hc_clamped - hicut_hz_cached) > 5.0f)
    {
      if (hc_clamped >= 3500.0f)
      {
        for (size_t c = 0; c < kMaxChannels; ++c)
          voice_hicut[c].set_lpf(fs, hc_clamped, 0.7071f);
      }
      hicut_hz_cached = hc_clamped;
    }
    voicing_configured = true;
  }

  void process_breakup(float* buf, int32_t n, size_t ch, float breakup, float fs)
  {
    if (breakup <= 1e-4f)
      return;
    const float k = std::clamp(breakup, 0.0f, 1.0f);
    const float atk = 1.0f - std::exp(-1.0f / (0.020f * fs));
    const float rel = 1.0f - std::exp(-1.0f / (0.160f * fs));
    const float asym = 0.045f * k;
    const float drive = 1.0f + 0.25f * k;
    const float drive_inv = 1.0f / drive;
    float& env = coil_env[ch];

    for (int32_t i = 0; i < n; ++i)
    {
      const float x = sanitize_sample(buf[i]);
      const float ax = std::fabs(x);
      env += ((ax > env) ? atk : rel) * (ax - env);

      // Light progressive thermal coil excursion compression (~0..1.1 dB)
      const float comp = 1.0f / (1.0f + 0.14f * k * std::min(env * 1.4f, 1.5f));
      const float xc = x * comp;

      // Preserve low punch (<360 Hz) and air (>5.5 kHz) cleanly; shape only midrange cone band
      const float low = split_lp[ch].tick(xc);
      const float hi = xc - low;
      const float cone_mid = cone_lp[ch].tick(hi);
      const float air = hi - cone_mid;
      const float shaped_mid = (fast_tanh(cone_mid * drive + asym) - fast_tanh(asym)) * drive_inv;
      buf[i] = low + cone_mid + k * 0.35f * (shaped_mid - cone_mid) + air;
    }
  }

  void process_early_reflections(float** out, uint32_t num_ch, int32_t n, float er_mix, float er_size, float fs)
  {
    const float target_mix = std::clamp(er_mix, 0.0f, 0.50f);
    if (target_mix < 1e-4f && er_mix_cur < 1e-4f)
      return;

    static constexpr float kTapsMsL[4] = {1.9f, 4.3f, 7.9f, 12.1f};
    static constexpr float kTapsMsR[4] = {2.4f, 5.1f, 8.7f, 13.4f};
    static constexpr float kTapGains[4] = {0.46f, -0.38f, 0.30f, -0.22f};

    const float scale = std::clamp(er_size, 0.5f, 1.5f) * 0.001f * fs;
    size_t tap_l[4]{};
    size_t tap_r[4]{};
    for (int t = 0; t < 4; ++t)
    {
      tap_l[t] = std::clamp<size_t>(static_cast<size_t>(kTapsMsL[t] * scale), 1, kErBufSize - 2);
      tap_r[t] = std::clamp<size_t>(static_cast<size_t>(kTapsMsR[t] * scale), 1, kErBufSize - 2);
    }

    const float mix_slew = 0.005f;
    if (num_ch == 1)
    {
      float* ch0 = out[0];
      for (int32_t i = 0; i < n; ++i)
      {
        er_mix_cur += mix_slew * (target_mix - er_mix_cur);
        er_widx = (er_widx + 1) & kErBufMask;
        const float dry = sanitize_sample(ch0[i]);
        er_ring[0][er_widx] = er_lpf[0].tick(er_hpf[0].tick(dry));
        float sum = 0.0f;
        for (int t = 0; t < 4; ++t)
          sum += kTapGains[t] * er_ring[0][(er_widx - tap_l[t]) & kErBufMask];
        ch0[i] = dry + er_mix_cur * sum;
      }
      return;
    }

    float* ch0 = out[0];
    float* ch1 = out[1];
    for (int32_t i = 0; i < n; ++i)
    {
      er_mix_cur += mix_slew * (target_mix - er_mix_cur);
      er_widx = (er_widx + 1) & kErBufMask;
      const float d0 = sanitize_sample(ch0[i]);
      const float d1 = sanitize_sample(ch1[i]);
      er_ring[0][er_widx] = er_lpf[0].tick(er_hpf[0].tick(d0));
      er_ring[1][er_widx] = er_lpf[1].tick(er_hpf[1].tick(d1));

      float sum_l = 0.0f;
      float sum_r = 0.0f;
      for (int t = 0; t < 4; ++t)
      {
        sum_l += kTapGains[t] * er_ring[0][(er_widx - tap_l[t]) & kErBufMask];
        sum_r += kTapGains[t] * er_ring[1][(er_widx - tap_r[t]) & kErBufMask];
      }
      // Subtle L<->R room cross-reflection for width even when cab input is mono-summed
      const float er_l = 0.78f * sum_l + 0.22f * sum_r;
      const float er_r = 0.78f * sum_r + 0.22f * sum_l;
      ch0[i] = d0 + er_mix_cur * er_l;
      ch1[i] = d1 + er_mix_cur * er_r;
    }
  }

  void process_block(float** out, uint32_t num_ch, int32_t num_frames, const CabEnhanceParams& params, float fs,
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
    ensure_filters(fs);
    ensure_voicing(fs, params.presence_db, params.hicut_hz);

    const bool do_pres = (std::fabs(pres_db_cached) > 0.05f);
    const bool do_hicut = (hicut_hz_cached >= 3500.0f);

    for (uint32_t c = 0; c < num_ch; ++c)
    {
      if (out[c])
      {
        process_breakup(out[c], num_frames, c, params.breakup, fs);
        bloom_ch[c].process_block(out[c], num_frames, params.analog_harmonics, params.analog_sustain,
                                  params.analog_console, fs);
        if (do_pres || do_hicut)
        {
          float* b = out[c];
          for (int32_t i = 0; i < num_frames; ++i)
          {
            float y = b[i];
            if (do_pres)
              y = voice_pres[c].tick(y);
            if (do_hicut)
              y = voice_hicut[c].tick(y);
            b[i] = y;
          }
        }
      }
    }

    if ((num_ch == 1 && out[0]) || (num_ch >= 2 && out[0] && out[1]))
      process_early_reflections(out, num_ch, num_frames, params.er_mix, params.er_size, fs);

    for (uint32_t c = 0; c < num_ch; ++c)
    {
      if (!out[c])
        continue;
      phase_ch[c].process_block(out[c], num_frames, params.polarity_180, params.phase_deg, params.phase_hz, fs);
      delay_ch[c].process_block(out[c], num_frames, params.delay_ms, fs);
    }
  }
};

inline InstancePool<CabPostStage, 16>& cab_pool()
{
  static InstancePool<CabPostStage, 16> pool;
  return pool;
}

} // namespace hr_dsp

#endif // HEADRUSH_DSP_CAB_ENHANCE_H
