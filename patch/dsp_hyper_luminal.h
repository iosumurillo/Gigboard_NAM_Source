#ifndef HEADRUSH_DSP_HYPER_LUMINAL_H
#define HEADRUSH_DSP_HYPER_LUMINAL_H

#include "dsp_common.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace hr_dsp
{

/**
 * Calibrated physical & circuit specification for Hyper Luminal
 * (Darkglass Hyper Luminal inspired hybrid stereo studio compressor):
 *   - SC HPF: 1st-order sidechain HPF (20..200 Hz, default 100 Hz)
 *   - Mode 0 (BUS): SSL G-Bus Feed-Forward VCA, ~10 ms RMS window, 2 dB knee,
 *                   10..30 ms attack, dual-RC Auto-Release, 2:1 / 4:1 / 10:1 / 20:1
 *   - Mode 1 (FET): Urei 1176 Feed-Back Peak, 0.05..0.8 ms attack, 50..800 ms release,
 *                   4:1 / 8:1 / 12:1 / ALL (British Mode asymmetric knee + even-harmonic VCA sat)
 *   - Mode 2 (SYM): Darkglass Super Symmetry Feed-Forward 70% RMS / 30% Peak hybrid,
 *                   8 dB wide soft-knee, +1 dB @ 250 Hz low-shelf + 12.5 kHz gentle LPF on wet path
 *   - Coupled Auto-Makeup Gain + Pre-Output Parallel Blend (0% = Clean Boost) + -12..+18 dB Output
 */
struct HyperLuminalSpec
{
  // Compression threshold & auto-makeup
  float max_thresh_drop_db = 36.0f; // 0 dB .. -36 dB
  float makeup_scale = 0.48f;       // perceived-level auto-makeup scaling
  float max_makeup_db = 16.0f;

  // Output gain range
  float min_output_db = -12.0f;
  float max_output_db = 18.0f;

  // Sidechain HPF bounds
  float sc_hpf_min_hz = 20.0f;
  float sc_hpf_max_hz = 200.0f;

  // Mode 0: BUS (SSL G-Bus)
  float bus_rms_window_ms = 10.0f;
  float bus_knee_db = 2.0f;
  float bus_attack_min_ms = 10.0f;
  float bus_attack_max_ms = 30.0f;
  float bus_fast_rel_min_ms = 80.0f;
  float bus_fast_rel_max_ms = 250.0f;
  float bus_slow_rel_min_ms = 350.0f;
  float bus_slow_rel_max_ms = 1200.0f;
  float bus_slow_charge_ms = 120.0f;

  // Mode 1: FET (1176 + ALL British)
  float fet_attack_min_ms = 0.05f;
  float fet_attack_max_ms = 0.80f;
  float fet_rel_min_ms = 50.0f;
  float fet_rel_max_ms = 800.0f;
  float fet_normal_knee_db = 3.0f;
  float fet_all_knee_db = 12.0f;
  float fet_all_sat_drive = 1.25f;
  float fet_all_sat_bias = 0.10f;
  float fet_dc_block_hz = 10.0f;

  // Mode 2: SYM (Super Symmetry)
  float sym_rms_weight = 0.70f;
  float sym_peak_weight = 0.30f;
  float sym_knee_db = 8.0f;
  float sym_attack_min_ms = 1.5f;
  float sym_attack_max_ms = 18.0f;
  float sym_rel_min_ms = 40.0f;
  float sym_rel_max_ms = 450.0f;
  float sym_low_shelf_hz = 250.0f;
  float sym_low_shelf_db = 1.0f;
  float sym_high_cut_hz = 12500.0f;

  float param_smooth_hz = 30.0f;
  int32_t engage_ramp_samples = 64;
};

struct HyperLuminalParams
{
  bool enable = true;
  int mode = 2;              // 0=BUS, 1=FET, 2=SYM
  float compression = 0.50f; // [0..1] threshold 0..-36 dB + Auto-Makeup
  float time = 0.45f;        // [0..1] macro Attack & Release scale
  int ratio_step = 1;        // 0..3 selector (step 3 in FET = ALL British Mode)
  float blend = 1.00f;       // [0..1] pre-Output parallel mix (0 = clean boost)
  float output_db = 0.0f;    // [-12..+18 dB] post-blend master output
  float sc_hpf_hz = 100.0f;  // [20..200 Hz] 1st-order sidechain HPF
};

struct HyperLuminalDSP
{
  HyperLuminalSpec spec{};

  float fs = 48000.0f;
  bool prepared = false;
  bool prev_enable = false;

  // Smoothed parameters
  float comp_s = 0.50f;
  float blend_s = 1.00f;
  float output_lin_s = 1.0f;
  float makeup_lin_s = 1.0f;
  float wet_engage_s = 1.0f;
  float last_sc_hpf_hz = -1.0f;

  // Stereo-linked sidechain HPF
  OnePoleFilter sc_hpf_l{};
  OnePoleFilter sc_hpf_r{};

  // Envelope / GR detector states
  float rms_sq = 0.0f;
  float peak_fast_lin = 0.0f;
  float gr_fast_db = 0.0f;
  float gr_slow_db = 0.0f;
  float gr_fet_db = 0.0f;
  float gr_sym_db = 0.0f;

  // Feed-back post-GR memory (FET topology)
  float prev_fb_l = 0.0f;
  float prev_fb_r = 0.0f;

  // FET ALL DC blocker ( removes tiny asymmetric tanh DC bias)
  OnePoleFilter fet_dc_l{};
  OnePoleFilter fet_dc_r{};

  // SYM wet-path subtle coloration (+1 dB <=250 Hz, 12.5 kHz LPF)
  BiquadTdf2 sym_shelf_l{};
  BiquadTdf2 sym_shelf_r{};
  OnePoleFilter sym_lpf_l{};
  OnePoleFilter sym_lpf_r{};

  static inline float db_to_lin(float db)
  {
    return std::pow(10.0f, db * 0.05f);
  }

  static inline float lin_to_db(float x)
  {
    const float mag = std::max(std::fabs(x), 1e-6f);
    return 20.0f * std::log10(mag);
  }

  static inline float time_coeff(float fs_hz, float ms)
  {
    const float sec = std::max(ms * 0.001f, 0.00002f);
    return 1.0f - std::exp(-1.0f / (sec * std::max(fs_hz, 8000.0f)));
  }

  static inline float ratio_for(int mode, int step)
  {
    static constexpr float kBusRatios[4] = {2.0f, 4.0f, 10.0f, 20.0f};
    static constexpr float kFetRatios[4] = {4.0f, 8.0f, 12.0f, 20.0f};
    static constexpr float kSymRatios[4] = {2.0f, 4.0f, 8.0f, 20.0f};
    const int s = std::clamp(step, 0, 3);
    if (mode == 0)
      return kBusRatios[s];
    if (mode == 1)
      return kFetRatios[s];
    return kSymRatios[s];
  }

  static inline float gain_computer_db(float level_db, float thresh_db, float ratio, float knee_db, bool british_all)
  {
    if (ratio <= 1.001f)
      return 0.0f;

    const float slope = 1.0f - (1.0f / ratio);

    if (british_all)
    {
      // Asymmetric British "All-Buttons-In" curve: gentle 2:1 grab 8 dB early -> fierce 20:1 clamp above threshold
      const float over = level_db - thresh_db;
      const float early = level_db - (thresh_db - 8.0f);
      if (early <= 0.0f)
        return 0.0f;
      if (over <= 0.0f)
      {
        const float norm = early / 8.0f;
        return 2.5f * norm * norm;
      }
      return 2.5f + slope * over;
    }

    const float half_k = 0.5f * std::max(knee_db, 0.0f);
    const float x = level_db - thresh_db;
    if (x <= -half_k)
      return 0.0f;
    if (half_k > 0.001f && x < half_k)
    {
      const float t = x + half_k;
      return slope * (t * t) / (2.0f * knee_db);
    }
    return slope * x;
  }

  inline float vca_saturate_fet_all(float x) const
  {
    const float d = spec.fet_all_sat_drive;
    const float b = spec.fet_all_sat_bias;
    const float k0 = fast_tanh(b * d);
    const float norm = 1.0f / std::max(d * (1.0f - k0 * k0), 0.1f);
    return (fast_tanh((x + b) * d) - k0) * norm;
  }

  void configure_filters(float sample_rate, float sc_hpf_hz)
  {
    sc_hpf_l.set_hpf(sample_rate, sc_hpf_hz);
    sc_hpf_r.set_hpf(sample_rate, sc_hpf_hz);
    fet_dc_l.set_hpf(sample_rate, spec.fet_dc_block_hz);
    fet_dc_r.set_hpf(sample_rate, spec.fet_dc_block_hz);
    sym_shelf_l.set_low_shelf(sample_rate, spec.sym_low_shelf_hz, 0.7071f, spec.sym_low_shelf_db);
    sym_shelf_r.set_low_shelf(sample_rate, spec.sym_low_shelf_hz, 0.7071f, spec.sym_low_shelf_db);
    sym_lpf_l.set_lpf(sample_rate, spec.sym_high_cut_hz);
    sym_lpf_r.set_lpf(sample_rate, spec.sym_high_cut_hz);
    last_sc_hpf_hz = sc_hpf_hz;
  }

  void reset()
  {
    prepared = false;
    prev_enable = false;
    comp_s = 0.50f;
    blend_s = 1.00f;
    output_lin_s = 1.0f;
    makeup_lin_s = 1.0f;
    wet_engage_s = 0.0f;
    last_sc_hpf_hz = -1.0f;
    sc_hpf_l.reset();
    sc_hpf_r.reset();
    rms_sq = 0.0f;
    peak_fast_lin = 0.0f;
    gr_fast_db = 0.0f;
    gr_slow_db = 0.0f;
    gr_fet_db = 0.0f;
    gr_sym_db = 0.0f;
    prev_fb_l = 0.0f;
    prev_fb_r = 0.0f;
    fet_dc_l.reset();
    fet_dc_r.reset();
    sym_shelf_l.reset();
    sym_shelf_r.reset();
    sym_lpf_l.reset();
    sym_lpf_r.reset();
  }

  void prepare(float sample_rate, const HyperLuminalParams& p)
  {
    const float clamped_fs = std::clamp(sample_rate, 8000.0f, 192000.0f);
    if (prepared && std::fabs(clamped_fs - fs) < 1.0f)
      return;

    fs = clamped_fs;
    comp_s = std::clamp(p.compression, 0.0f, 1.0f);
    blend_s = std::clamp(p.blend, 0.0f, 1.0f);
    output_lin_s = db_to_lin(std::clamp(p.output_db, spec.min_output_db, spec.max_output_db));
    makeup_lin_s = 1.0f;
    wet_engage_s = p.enable ? 1.0f : 0.0f;
    prev_enable = p.enable;

    sc_hpf_l.reset();
    sc_hpf_r.reset();
    fet_dc_l.reset();
    fet_dc_r.reset();
    sym_shelf_l.reset();
    sym_shelf_r.reset();
    sym_lpf_l.reset();
    sym_lpf_r.reset();

    rms_sq = 0.0f;
    peak_fast_lin = 0.0f;
    gr_fast_db = 0.0f;
    gr_slow_db = 0.0f;
    gr_fet_db = 0.0f;
    gr_sym_db = 0.0f;
    prev_fb_l = 0.0f;
    prev_fb_r = 0.0f;

    configure_filters(fs, std::clamp(p.sc_hpf_hz, spec.sc_hpf_min_hz, spec.sc_hpf_max_hz));
    prepared = true;
  }

  void process_block(const float* in_l, const float* in_r, float* out_l, float* out_r,
                     int32_t num_frames, bool stereo_in, bool stereo_out,
                     float sample_rate, const HyperLuminalParams& params)
  {
    if (!in_l || !out_l || num_frames <= 0)
      return;

    if (!prepared || std::fabs(sample_rate - fs) > 1.0f)
      prepare(sample_rate, params);

    if (!params.enable)
    {
      prev_enable = false;
      wet_engage_s = 0.0f;
      rms_sq = 0.0f;
      peak_fast_lin = 0.0f;
      gr_fast_db = 0.0f;
      gr_slow_db = 0.0f;
      gr_fet_db = 0.0f;
      gr_sym_db = 0.0f;
      prev_fb_l = 0.0f;
      prev_fb_r = 0.0f;
      copy_bypass_passthrough(in_l, in_r, out_l, out_r, num_frames, stereo_in, stereo_out);
      return;
    }

    if (!prev_enable)
    {
      prev_enable = true;
      wet_engage_s = 0.0f;
      prev_fb_l = 0.0f;
      prev_fb_r = 0.0f;
    }

    const int mode = std::clamp(params.mode, 0, 2);
    const int ratio_step = std::clamp(params.ratio_step, 0, 3);
    const bool british_all = (mode == 1 && ratio_step == 3);
    const float ratio = ratio_for(mode, ratio_step);

    const float comp_tgt = std::clamp(params.compression, 0.0f, 1.0f);
    const float time_t = std::clamp(params.time, 0.0f, 1.0f);
    const float blend_tgt = std::clamp(params.blend, 0.0f, 1.0f);
    const float out_db_tgt = std::clamp(params.output_db, spec.min_output_db, spec.max_output_db);
    const float out_lin_tgt = db_to_lin(out_db_tgt);
    const float sc_hpf_tgt = std::clamp(params.sc_hpf_hz, spec.sc_hpf_min_hz, spec.sc_hpf_max_hz);

    if (std::fabs(sc_hpf_tgt - last_sc_hpf_hz) > 0.25f)
    {
      sc_hpf_l.set_hpf(fs, sc_hpf_tgt);
      sc_hpf_r.set_hpf(fs, sc_hpf_tgt);
      last_sc_hpf_hz = sc_hpf_tgt;
    }

    // Time constants for the active topology
    const float p_smooth = 1.0f - std::exp(-2.0f * kPi * spec.param_smooth_hz / fs);
    const float engage_step = 1.0f / static_cast<float>(std::max<int32_t>(spec.engage_ramp_samples, 1));
    const float rms_alpha = time_coeff(fs, spec.bus_rms_window_ms);
    const float sym_peak_rel = time_coeff(fs, 12.0f);

    float atk_alpha = 0.0f;
    float rel_fast_alpha = 0.0f;
    float rel_slow_alpha = 0.0f;
    float slow_charge_alpha = 0.0f;

    if (mode == 0)
    {
      const float atk_ms = spec.bus_attack_min_ms + time_t * (spec.bus_attack_max_ms - spec.bus_attack_min_ms);
      const float rfast_ms = spec.bus_fast_rel_min_ms + time_t * (spec.bus_fast_rel_max_ms - spec.bus_fast_rel_min_ms);
      const float rslow_ms = spec.bus_slow_rel_min_ms + time_t * (spec.bus_slow_rel_max_ms - spec.bus_slow_rel_min_ms);
      atk_alpha = time_coeff(fs, atk_ms);
      rel_fast_alpha = time_coeff(fs, rfast_ms);
      rel_slow_alpha = time_coeff(fs, rslow_ms);
      slow_charge_alpha = time_coeff(fs, spec.bus_slow_charge_ms);
    }
    else if (mode == 1)
    {
      const float atk_ms =
          spec.fet_attack_min_ms * std::exp(time_t * std::log(spec.fet_attack_max_ms / spec.fet_attack_min_ms));
      const float rel_ms =
          spec.fet_rel_min_ms * std::exp(time_t * std::log(spec.fet_rel_max_ms / spec.fet_rel_min_ms));
      atk_alpha = time_coeff(fs, atk_ms);
      rel_fast_alpha = time_coeff(fs, rel_ms);
    }
    else
    {
      const float atk_ms = spec.sym_attack_min_ms + time_t * (spec.sym_attack_max_ms - spec.sym_attack_min_ms);
      const float rel_ms = spec.sym_rel_min_ms + time_t * (spec.sym_rel_max_ms - spec.sym_rel_min_ms);
      atk_alpha = time_coeff(fs, atk_ms);
      rel_fast_alpha = time_coeff(fs, rel_ms);
    }

    const float ratio_comp_factor = 1.0f - (1.0f / ratio);

    for (int32_t i = 0; i < num_frames; ++i)
    {
      const float dry_l = sanitize_sample(in_l[i]);
      const float dry_r = stereo_in ? sanitize_sample(in_r[i]) : dry_l;

      comp_s += p_smooth * (comp_tgt - comp_s);
      blend_s += p_smooth * (blend_tgt - blend_s);
      output_lin_s += p_smooth * (out_lin_tgt - output_lin_s);
      wet_engage_s = std::min(1.0f, wet_engage_s + engage_step);

      const float drop_db = spec.max_thresh_drop_db * comp_s;
      const float thresh_db = -drop_db;
      const float makeup_db_tgt = std::min(spec.max_makeup_db, spec.makeup_scale * drop_db * ratio_comp_factor);
      const float makeup_lin_tgt = db_to_lin(makeup_db_tgt);
      makeup_lin_s += p_smooth * (makeup_lin_tgt - makeup_lin_s);

      // Select sidechain tap: Feed-Back for FET (post-VCA prev sample), Feed-Forward for BUS & SYM
      const float raw_sc_l = (mode == 1) ? prev_fb_l : dry_l;
      const float raw_sc_r = (mode == 1) ? prev_fb_r : dry_r;

      // Condition sidechain through 1st-order SC_HPF (avoids bass pumping)
      const float sc_l = sc_hpf_l.tick_hpf(raw_sc_l);
      const float sc_r = sc_hpf_r.tick_hpf(raw_sc_r);

      const float peak_lr = std::max(std::fabs(sc_l), std::fabs(sc_r));
      const float sq_lr = 0.5f * (sc_l * sc_l + sc_r * sc_r);
      rms_sq += rms_alpha * (sq_lr - rms_sq);
      if (rms_sq < 1e-18f)
        rms_sq = 0.0f;
      const float rms_lin = std::sqrt(rms_sq);

      float gr_db = 0.0f;

      if (mode == 0)
      {
        // Mode 0: BUS (SSL G-Bus Feed-Forward RMS + dual-RC Auto-Release)
        const float level_db = lin_to_db(rms_lin);
        const float target_gr = gain_computer_db(level_db, thresh_db, ratio, spec.bus_knee_db, false);

        const float cf = (target_gr > gr_fast_db) ? atk_alpha : rel_fast_alpha;
        gr_fast_db += cf * (target_gr - gr_fast_db);

        const float cs = (target_gr > gr_slow_db) ? slow_charge_alpha : rel_slow_alpha;
        gr_slow_db += cs * (target_gr - gr_slow_db);

        gr_db = std::max(gr_fast_db, gr_slow_db);
      }
      else if (mode == 1)
      {
        // Mode 1: FET (1176 Feed-Back ultra-fast Peak)
        // Map feedback ratio slightly tighter so post-GR equilibrium yields 4:1..20:1 perceived transfer
        const float fb_thresh_db = thresh_db + 2.0f * comp_s;
        const float level_db = lin_to_db(peak_lr);
        const float target_gr =
            gain_computer_db(level_db, fb_thresh_db, ratio, spec.fet_normal_knee_db, british_all);

        const float c = (target_gr > gr_fet_db) ? atk_alpha : rel_fast_alpha;
        gr_fet_db += c * (target_gr - gr_fet_db);
        gr_db = gr_fet_db;
      }
      else
      {
        // Mode 2: SYM (Super Symmetry 70% RMS / 30% Peak + 8 dB soft knee)
        if (peak_lr > peak_fast_lin)
          peak_fast_lin = peak_lr;
        else
          peak_fast_lin += sym_peak_rel * (peak_lr - peak_fast_lin);

        const float hybrid_lin = spec.sym_rms_weight * rms_lin + spec.sym_peak_weight * peak_fast_lin;
        const float level_db = lin_to_db(hybrid_lin);
        const float target_gr = gain_computer_db(level_db, thresh_db, ratio, spec.sym_knee_db, false);

        const float c = (target_gr > gr_sym_db) ? atk_alpha : rel_fast_alpha;
        gr_sym_db += c * (target_gr - gr_sym_db);
        gr_db = gr_sym_db;
      }

      const float gr_lin = db_to_lin(-std::clamp(gr_db, 0.0f, 48.0f));

      float vca_l = dry_l * gr_lin;
      float vca_r = dry_r * gr_lin;

      // Feed-back loop taps directly after VCA attenuation (before makeup & saturation/color)
      prev_fb_l = clamp_unit_fast(vca_l, 8.0f);
      prev_fb_r = clamp_unit_fast(vca_r, 8.0f);

      if (british_all)
      {
        vca_l = fet_dc_l.tick_hpf(vca_saturate_fet_all(vca_l));
        vca_r = fet_dc_r.tick_hpf(vca_saturate_fet_all(vca_r));
      }
      else if (mode == 2)
      {
        // Subtle Darkglass warmth + smooth 12.5 kHz metallic transient rounding on compressed path only
        vca_l = sym_lpf_l.tick_lpf(sym_shelf_l.tick(vca_l));
        vca_r = sym_lpf_r.tick_lpf(sym_shelf_r.tick(vca_r));
      }

      const float wet_l = vca_l * makeup_lin_s;
      const float wet_r = vca_r * makeup_lin_s;

      const float effective_blend = blend_s * wet_engage_s;
      const float mixed_l = (1.0f - effective_blend) * dry_l + effective_blend * wet_l;
      const float mixed_r = (1.0f - effective_blend) * dry_r + effective_blend * wet_r;

      out_l[i] = clamp_unit_fast(mixed_l * output_lin_s, 16.0f);
      if (stereo_out && out_r)
        out_r[i] = clamp_unit_fast(mixed_r * output_lin_s, 16.0f);
    }

    if (gr_fast_db < 1e-6f)
      gr_fast_db = 0.0f;
    if (gr_slow_db < 1e-6f)
      gr_slow_db = 0.0f;
    if (gr_fet_db < 1e-6f)
      gr_fet_db = 0.0f;
    if (gr_sym_db < 1e-6f)
      gr_sym_db = 0.0f;
  }
};

using HyperLuminalPool = InstancePool<HyperLuminalDSP, 8>;

} // namespace hr_dsp

#endif // HEADRUSH_DSP_HYPER_LUMINAL_H
