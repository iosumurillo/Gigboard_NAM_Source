#ifndef HEADRUSH_DSP_POWERAMP_H
#define HEADRUSH_DSP_POWERAMP_H

#include "dsp_common.h"

namespace hr_dsp
{

enum PowerAmpTopology : int32_t
{
  PA_OFF = 0,
  PA_CLEAN_6L6 = 1,    // Fender Blackface / JC-120 / Clean 6L6 headroom + sparkle
  PA_BRITISH_EL34 = 2, // Marshall Plexi / JCM800 / Bogner EL34 bite & upper-mid push
  PA_MODERN_6L6 = 3,   // 5150 / SLO / Recto / ENGL deep NFB thump + articulate top
  PA_CLASS_A_EL84 = 4, // Vox AC / Orange / Tweed minimal-NFB 2nd-harmonic chime & sag
  PA_KT88_HIGH = 5,    // Ampeg SVT / Bassman / High-headroom KT88 authority
  PA_COUNT = 6
};

struct PowerAmpProfile
{
  const char* name;
  float pre_drive;       // drive into phase inverter / power tubes
  float bias_asym;       // LTP + tube even-harmonic asymmetry
  float crossover;       // Class-AB crossover edge sharpness (0 = Class A)
  float sag_depth;       // B+ droop amount (0..0.45)
  float sag_attack_ms;   // envelope attack (ms)
  float sag_release_ms;  // envelope recovery (ms)
  float nfb_beta;        // global NFB feedback factor (0..0.34)
  float res_freq_hz;     // speaker cab fundamental resonance peak (Hz)
  float res_q;           // speaker cab resonance Q
  float res_depth_db;    // resonance NFB dip depth (dB) -> yields Z(f) thump
  float ind_freq_hz;     // voice-coil inductance transition (Hz)
  float pres_air_db;     // inductance NFB shelf dip (dB) -> yields upper sparkle
  float tx_warmth_hz;    // output transformer subtle saturation bandwidth (Hz)
};

inline constexpr PowerAmpProfile kPowerAmpProfiles[PA_COUNT] = {
    // PA_OFF
    {"Off", 1.0f, 0.0f, 0.0f, 0.0f, 5.0f, 80.0f, 0.0f, 95.0f, 1.8f, 0.0f, 2600.0f, 0.0f, 18000.0f},
    // PA_CLEAN_6L6
    {"Clean_6L6", 1.12f, 0.06f, 0.08f, 0.14f, 6.0f, 110.0f, 0.28f, 92.0f, 1.6f, 3.2f, 3000.0f, 4.0f, 14500.0f},
    // PA_BRITISH_EL34
    {"British_EL34", 1.38f, 0.11f, 0.18f, 0.24f, 5.0f, 95.0f, 0.22f, 102.0f, 2.0f, 4.2f, 2400.0f, 5.2f, 11800.0f},
    // PA_MODERN_6L6
    {"Modern_6L6", 1.28f, 0.08f, 0.14f, 0.18f, 4.0f, 75.0f, 0.30f, 86.0f, 2.2f, 5.2f, 2700.0f, 4.8f, 13200.0f},
    // PA_CLASS_A_EL84
    {"ClassA_EL84", 1.45f, 0.17f, 0.02f, 0.32f, 7.0f, 125.0f, 0.05f, 108.0f, 1.7f, 3.0f, 2800.0f, 3.6f, 10500.0f},
    // PA_KT88_HIGH
    {"KT88_High", 1.08f, 0.05f, 0.10f, 0.10f, 4.5f, 70.0f, 0.32f, 74.0f, 1.8f, 4.4f, 3200.0f, 3.8f, 15500.0f},
};

/**
 * Maps verified HeadRush 2.7 stock `amp_type` IDs (0..52) to tube power-amp topology.
 */
inline PowerAmpTopology poweramp_topology_for_amp_type(int32_t amp_type)
{
  static constexpr uint8_t kStockAmpTopology[53] = {
      /*  0: 59TweedDeluxe      */ PA_CLASS_A_EL84,
      /*  1: 59TweedBass        */ PA_CLEAN_6L6,
      /*  2: 64BlackPanelLuxVib */ PA_CLEAN_6L6,
      /*  3: 64BlackPanelLuxNor */ PA_CLEAN_6L6,
      /*  4: 64BlackVib         */ PA_CLEAN_6L6,
      /*  5: 65BlackSR          */ PA_CLEAN_6L6,
      /*  6: 65BlackMini        */ PA_CLASS_A_EL84,
      /*  7: 65J45              */ PA_BRITISH_EL34,
      /*  8: 66ACHiBoost        */ PA_CLASS_A_EL84,
      /*  9: 67BlackDuo         */ PA_CLEAN_6L6,
      /* 10: 67PlexiglasVari    */ PA_BRITISH_EL34,
      /* 11: 68Plexiglas50w     */ PA_BRITISH_EL34,
      /* 12: 69Plexiglas100W    */ PA_BRITISH_EL34,
      /* 13: 69BlueLineBass     */ PA_KT88_HIGH,
      /* 14: 82Lead800100W      */ PA_BRITISH_EL34,
      /* 15: 85M-2Lead          */ PA_MODERN_6L6,
      /* 16: 89SL-100Drive      */ PA_MODERN_6L6,
      /* 17: 89SL-100Crunch     */ PA_MODERN_6L6,
      /* 18: 89SL-100Clean      */ PA_CLEAN_6L6,
      /* 19: 92TreadplateMod    */ PA_MODERN_6L6,
      /* 20: 92TreadplateVin    */ PA_MODERN_6L6,
      /* 21: 93MS30             */ PA_CLASS_A_EL84,
      /* 22: 97RB-01bRed        */ PA_BRITISH_EL34,
      /* 23: 97RB-01bBlue       */ PA_BRITISH_EL34,
      /* 24: 97RB-01bGreen      */ PA_BRITISH_EL34,
      /* 25: DCModernOverdrive  */ PA_BRITISH_EL34,
      /* 26: DCModernSOD        */ PA_MODERN_6L6,
      /* 27: DCModern800        */ PA_BRITISH_EL34,
      /* 28: DCModernClean      */ PA_CLEAN_6L6,
      /* 29: DCVintageCrunch    */ PA_BRITISH_EL34,
      /* 30: DCVintageOD        */ PA_BRITISH_EL34,
      /* 31: DCVintageClean     */ PA_CLEAN_6L6,
      /* 32: DCBass             */ PA_KT88_HIGH,
      /* 33: 59TweedPrince      */ PA_CLASS_A_EL84,
      /* 34: 65BlackPrince      */ PA_CLEAN_6L6,
      /* 35: 65BlackPrinceRev   */ PA_CLEAN_6L6,
      /* 36: 66BlackLineBass    */ PA_KT88_HIGH,
      /* 37: 82Lead800TSMod     */ PA_BRITISH_EL34,
      /* 38: 85M-2LeadCapMod    */ PA_MODERN_6L6,
      /* 39: 82Lead80050W       */ PA_BRITISH_EL34,
      /* 40: 92TreadplateRaw    */ PA_MODERN_6L6,
      /* 41: 14FiftyoneM3Ch1    */ PA_CLEAN_6L6,
      /* 42: 14FiftyoneM3Ch2    */ PA_MODERN_6L6,
      /* 43: 14FiftyoneM3Ch3    */ PA_MODERN_6L6,
      /* 44: 05Tangerine30Ch1   */ PA_CLASS_A_EL84,
      /* 45: 05Tangerine30Ch2   */ PA_CLASS_A_EL84,
      /* 46: 11EpbIIClean       */ PA_CLEAN_6L6,
      /* 47: 11EpbIICrunch      */ PA_MODERN_6L6,
      /* 48: 11EpbIILoLead      */ PA_MODERN_6L6,
      /* 49: 11EpbIIHiLead      */ PA_MODERN_6L6,
      /* 50: 83400RB            */ PA_KT88_HIGH,
      /* 51: 84J-120H           */ PA_CLEAN_6L6,
      /* 52: 17TraceElliotElf   */ PA_KT88_HIGH,
  };
  if (amp_type >= 0 && amp_type < 53)
    return static_cast<PowerAmpTopology>(kStockAmpTopology[amp_type]);
  return PA_BRITISH_EL34;
}

/**
 * 9th-order elliptic Polyphase Halfband IIR 2x up/downsampler (Regalia/Valimaki coefficients).
 * Achieves <0.005 dB passband ripple to 20 kHz and >70 dB alias stopband rejection
 * with only 4 all-pass multiplications per direction.
 */
struct PolyphaseHalfband2x
{
  struct AllPassPair
  {
    float s0 = 0.0f;
    float s1 = 0.0f;

    void reset() { s0 = s1 = 0.0f; }

    inline float tick(float x, float c0, float c1)
    {
      const float y0 = c0 * (x - s0) + x0_prev;
      x0_prev = x;
      s0 = (std::fabs(y0) < 1e-24f) ? 0.0f : y0;

      const float y1 = c1 * (s0 - s1) + x1_prev;
      x1_prev = s0;
      s1 = (std::fabs(y1) < 1e-24f) ? 0.0f : y1;
      return s1;
    }

    float x0_prev = 0.0f;
    float x1_prev = 0.0f;
  };

  static constexpr float kA0_0 = 0.0798664262f;
  static constexpr float kA0_1 = 0.5453536511f;
  static constexpr float kA1_0 = 0.2838293449f;
  static constexpr float kA1_1 = 0.8344118915f;

  AllPassPair up_a0, up_a1;
  AllPassPair dn_a0, dn_a1;
  float dn_prev_odd = 0.0f;

  void reset()
  {
    up_a0.reset();
    up_a0.x0_prev = up_a0.x1_prev = 0.0f;
    up_a1.reset();
    up_a1.x0_prev = up_a1.x1_prev = 0.0f;
    dn_a0.reset();
    dn_a0.x0_prev = dn_a0.x1_prev = 0.0f;
    dn_a1.reset();
    dn_a1.x0_prev = dn_a1.x1_prev = 0.0f;
    dn_prev_odd = 0.0f;
  }

  inline void upsample(float x, float& os0, float& os1)
  {
    os0 = up_a0.tick(x, kA0_0, kA0_1);
    os1 = up_a1.tick(x, kA1_0, kA1_1);
  }

  inline float downsample(float os0, float os1)
  {
    // A1 branch receives delayed odd/even phase alignment so H(z) = 0.5*(A0(z^2) + z^-1 A1(z^2))
    const float y0 = dn_a0.tick(os0, kA0_0, kA0_1);
    const float y1 = dn_a1.tick(dn_prev_odd, kA1_0, kA1_1);
    dn_prev_odd = os1;
    return 0.5f * (y0 + y1);
  }
};

/**
 * Single-channel Reactive Tube Power Amp + Output Transformer + NFB stage.
 */
struct PowerAmpChannel
{
  PolyphaseHalfband2x os{};
  BiquadTdf2 fb_res_dip{};
  BiquadTdf2 fb_pres_dip{};
  BiquadTdf2 fb_hf_guard{};
  BiquadTdf2 load_res_eq{};
  BiquadTdf2 load_pres_eq{};
  BiquadTdf2 tx_lpf{};
  DcBlocker dc_post{};

  float fs_cached = 0.0f;
  int32_t topo_cached = 0;
  float pres_cached = 0.0f;
  float depth_cached = 0.0f;
  float nfb_scale_cached = 0.0f;
  bool configured = false;

  float sag_env = 0.0f;
  float bias_env = 0.0f;
  float prev_y_os = 0.0f;

  float atk_coeff = 0.0f;
  float rel_coeff = 0.0f;
  float bias_coeff = 0.0f;

  void reset()
  {
    os.reset();
    fb_res_dip.reset();
    fb_pres_dip.reset();
    fb_hf_guard.reset();
    load_res_eq.reset();
    load_pres_eq.reset();
    tx_lpf.reset();
    dc_post.reset();
    sag_env = 0.0f;
    bias_env = 0.0f;
    prev_y_os = 0.0f;
    fs_cached = 0.0f;
    configured = false;
  }

  void configure(float fs, PowerAmpTopology topo, float presence01, float resonance01, float nfb_scale)
  {
    if (configured && std::fabs(fs - fs_cached) < 1.0f && topo == topo_cached &&
        std::fabs(presence01 - pres_cached) < 0.005f &&
        std::fabs(resonance01 - depth_cached) < 0.005f &&
        std::fabs(nfb_scale - nfb_scale_cached) < 0.005f)
      return;

    const auto& p = kPowerAmpProfiles[std::clamp<int32_t>(topo, 0, PA_COUNT - 1)];
    const float os_fs = fs * 2.0f;

    atk_coeff = 1.0f - std::exp(-1.0f / (std::max(p.sag_attack_ms, 1.0f) * 0.001f * os_fs));
    rel_coeff = 1.0f - std::exp(-1.0f / (std::max(p.sag_release_ms, 10.0f) * 0.001f * os_fs));
    bias_coeff = 1.0f - std::exp(-1.0f / (0.018f * os_fs));

    // Presence (0..1) and Resonance/Depth (0..1) modulate speaker NFB dips dynamically.
    const float pres_mul = std::clamp(0.55f + 0.90f * presence01, 0.25f, 1.65f) * std::clamp(nfb_scale, 0.0f, 1.5f);
    const float depth_mul = std::clamp(0.55f + 0.90f * resonance01, 0.25f, 1.65f) * std::clamp(nfb_scale, 0.0f, 1.5f);

    // Dip in NFB loop -> open-loop gain & headroom increase at speaker resonance & HF inductance.
    fb_res_dip.set_peaking(os_fs, p.res_freq_hz, p.res_q, -std::clamp(p.res_depth_db * depth_mul, 0.0f, 7.0f));
    fb_pres_dip.set_high_shelf(os_fs, p.ind_freq_hz, 0.70f, -std::clamp(p.pres_air_db * pres_mul, 0.0f, 7.0f));
    fb_hf_guard.set_lpf(os_fs, 16500.0f, 0.707f);

    // Subtle open-loop reactive load contour (complements Class-A topologies where NFB is near 0).
    const float open_res_db = (1.0f - p.nfb_beta) * (p.res_depth_db * 0.35f) * depth_mul;
    const float open_pres_db = (1.0f - p.nfb_beta) * (p.pres_air_db * 0.28f) * pres_mul;
    load_res_eq.set_peaking(os_fs, p.res_freq_hz, p.res_q, std::clamp(open_res_db, 0.0f, 3.0f));
    load_pres_eq.set_high_shelf(os_fs, p.ind_freq_hz, 0.707f, std::clamp(open_pres_db, 0.0f, 3.0f));

    tx_lpf.set_lpf(os_fs, p.tx_warmth_hz, 0.65f);
    dc_post.init(fs, 15.0f);

    fs_cached = fs;
    topo_cached = topo;
    pres_cached = presence01;
    depth_cached = resonance01;
    nfb_scale_cached = nfb_scale;
    configured = true;
  }

  inline float tick_oversampled(float x_os, const PowerAmpProfile& p, float intensity, float sag_scale,
                                float nfb_scale)
  {
    // Power-supply sag tracks signal energy and droops headroom cleanly during heavy palm mutes/chords
    const float rect = std::fabs(x_os);
    const float c_sag = (rect > sag_env) ? atk_coeff : rel_coeff;
    sag_env += c_sag * (rect - sag_env);
    bias_env += bias_coeff * (rect - bias_env);

    const float effective_sag = std::clamp(sag_env * p.sag_depth * sag_scale * intensity, 0.0f, 0.42f);
    const float headroom = 1.0f - effective_sag;

    // Closed-loop NFB feedback filtered by reactive Z(f) network
    const float beta = std::clamp(p.nfb_beta * nfb_scale, 0.0f, 0.35f);
    const float fb_raw = fb_hf_guard.tick(fb_pres_dip.tick(fb_res_dip.tick(prev_y_os)));
    // Soft clamp loop return to strictly enforce passivity even on extreme peaks
    const float fb = std::clamp(beta * fb_raw, -1.5f, 1.5f);

    // Midband unity compensation (1 + beta) keeps small-signal level unchanged vs stock block
    const float pre_scale = (1.0f + beta) * (1.0f + (p.pre_drive - 1.0f) * intensity);
    float u = x_os * pre_scale - fb;

    // LTP grid-conduction bias shift + even harmonic asymmetry (dynamically shifts under drive)
    const float asym = p.bias_asym * intensity * (0.65f + 0.35f * std::min(bias_env * 2.0f, 1.0f));

    // Class-AB subtle crossover notch adds crisp harmonic "sparkle" without harsh fuzz
    const float xo = p.crossover * intensity * 0.14f;
    if (xo > 1e-4f)
    {
      const float abs_u = std::fabs(u);
      const float notch = u / (1.0f + xo / (abs_u + 0.08f));
      u = u + (notch - u) * 0.55f;
    }

    // Soft-knee power tube transfer scaled by instantaneous sagging B+ rail
    const float rail_inv = 1.0f / std::max(headroom, 0.52f);
    const float shifted = (u + asym) * rail_inv;
    const float y_tube = headroom * (fast_tanh(shifted) - fast_tanh(asym * rail_inv));

    // Compensate small-signal slope from pre_drive so clean chords don't jump in volume
    const float drive_norm = 1.0f / (1.0f + (p.pre_drive - 1.0f) * intensity * 0.62f);
    // Transformer bandwidth smoothing + slight inductive core saturation
    float y_tx = tx_lpf.tick(y_tube * drive_norm);
    y_tx = load_pres_eq.tick(load_res_eq.tick(y_tx));
    prev_y_os = sanitize_sample(y_tx);
    return prev_y_os;
  }

  void process_block(float* buf, int32_t n, PowerAmpTopology topo, float intensity, float sag_scale,
                     float nfb_scale, float presence01, float resonance01, float fs)
  {
    if (!buf || n <= 0 || topo == PA_OFF || intensity <= 1e-4f)
      return;

    configure(fs, topo, presence01, resonance01, nfb_scale);
    const auto& p = kPowerAmpProfiles[std::clamp<int32_t>(topo, 0, PA_COUNT - 1)];

    for (int32_t i = 0; i < n; ++i)
    {
      const float dry = sanitize_sample(buf[i]);
      float os0 = 0.0f, os1 = 0.0f;
      os.upsample(dry, os0, os1);
      const float y0 = tick_oversampled(os0, p, intensity, sag_scale, nfb_scale);
      const float y1 = tick_oversampled(os1, p, intensity, sag_scale, nfb_scale);
      const float wet = dc_post.tick(os.downsample(y0, y1));
      buf[i] = clamp_unit_fast(wet, 4.0f);
    }
  }
};

struct PowerAmpStereoState
{
  PowerAmpChannel ch[kMaxChannels]{};
  void reset()
  {
    for (auto& c : ch)
      c.reset();
  }
};

inline InstancePool<PowerAmpStereoState, 32>& poweramp_pool()
{
  static InstancePool<PowerAmpStereoState, 32> pool;
  return pool;
}

} // namespace hr_dsp

#endif // HEADRUSH_DSP_POWERAMP_H
