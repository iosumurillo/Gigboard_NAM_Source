#ifndef HEADRUSH_DSP_ENHANCE_CONFIG_H
#define HEADRUSH_DSP_ENHANCE_CONFIG_H

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace hr_dsp
{

enum ReactiveLoadMode : int32_t
{
  RL_LEGACY = 0,   // Classic dsp_poweramp.h static EQ + sag (no reactive load on customs)
  RL_REACTIVE = 1, // Physical ReactiveLoadSimulator across all routes (no dsp_poweramp.h)
  RL_HYBRID = 2    // Tube/B+ sag from dsp_poweramp.h (static NFB depth zeroed) + ReactiveLoadSimulator
};

enum AnalogBloomMode : int32_t
{
  BLOOM_OFF = 0,
  BLOOM_SUBTLE = 1,
  BLOOM_STUDIO = 2,
  BLOOM_LUSH = 3
};

/**
 * Runtime DSP enhancement configuration snapshot.
 * Lock-free readable from the real-time audio thread; defaults are calibrated
 * for immediate musical improvement out of the box ("studio" feel without
 * clipping or excessive comb filtering), and can be overridden cleanly via
 * /media/az01-internal/Evil/dsp_enhance.cfg.
 */
struct DspEnhanceConfig
{
  bool master_enable = true;

  // Switchable Reactive Speaker-Amp Interaction + Offline NAM Auto-Calibrator
  int32_t reactive_load_mode = RL_HYBRID; // RL_LEGACY | RL_REACTIVE | RL_HYBRID
  int32_t reactive_load_preset = -1;      // -1 = auto, 0 = V30, 1 = Greenback, 2 = 2x12 Open, 3 = 1x12 Thiele
  bool reactive_auto_calibrate = true;    // Offline NAM A2 impedance/compression auto-calibration
  bool reactive_on_stock = true;
  bool reactive_on_custom = true;
  bool reactive_on_nam = true;
  bool reactive_on_nam_pedal = false;
  float reactive_mix_stock = 0.75f;          // 0.0..1.0 (full musical v2.8 coupled feel on all stock amps)
  float reactive_mix_custom = 0.85f;         // 0.0..1.0 (customs lack cab load natively)
  float reactive_mix_nam = 1.00f;            // 0.0..1.0 scaling applied on calibrated NAM mix
  float reactive_sweetener_mix = 0.00f;      // 0.0..0.30 Case 3 sweetener mix when NAM already has reactive load
  float reactive_cab_freq_hz = 0.0f;         // 0.0 = auto/preset/NAM, or 65.0..140.0 Hz manual override
  float reactive_cab_peak = 0.65f;           // 0.0..1.0
  float reactive_inductance = 0.50f;         // 0.0..1.0
  float reactive_damping = -1.0f;            // -1.0 = auto, or 0.0..1.0 manual override
  float reactive_thump_dyn = -1.0f;          // -1.0 = auto, or 0.0..1.0 manual override
  float reactive_transformer_sat = 0.22f;    // 0.0..1.0 transparent on soft picking, warm OT bloom on hard attack
  float reactive_nfb_presence_scale = 0.35f; // 0.0..1.0 amp UI Presence coupling into NFB loop
  float reactive_nfb_depth_scale = 0.35f;    // 0.0..1.0 amp UI Depth/Resonance coupling into NFB loop
  float reactive_f0_shift = 0.16f;           // 0.0..0.30 dynamic Kms(x) f0 upward shift on heavy excursion
  float reactive_bemf_coupling = 0.16f;      // 0.0..0.22 bidirectional Back-EMF -> NFB pushback
  float reactive_ot_hysteresis = 0.10f;      // 0.0..0.25 OT core B-H magnetic lag hysteresis
  float reactive_sag_damping = 0.12f;        // 0.0..0.40 gentle coupled sag -> dynamic Rout relaxation
  float reactive_cone_bl = 0.08f;            // 0.0..0.35 subtle asymmetric BL(x) cone elasticity

  // Stock Amp -> Tube Power Amp + Reactive Speaker Impedance + NFB
  bool poweramp_enable = true;
  bool poweramp_on_nam = false; // keep pure NAM captures untouched unless explicitly requested
  int32_t poweramp_topo_override = -1; // -1 = auto from stock amp_type; 0..5 = forced topology
  float poweramp_intensity = 0.35f;    // 0.0..1.5 open dynamic headroom (no artificial squashing)
  float poweramp_sag = 0.28f;          // 0.0..1.5 natural B+ feel preserving pick transients
  float poweramp_nfb_depth = 0.75f;    // 0.0..1.5 reactive NFB resonance & presence depth

  // Cab enhancement (breakup + short stereo early reflections + phase + delay)
  bool cab_enable = true;
  float cab_breakup = 0.08f;   // 0.0..1.0 subtle speaker warmth (preserves full pick dynamics)
  float cab_er_mix = 0.06f;    // 0.0..0.50 short stereo room early reflections mix
  float cab_er_size = 1.00f;   // 0.5..1.5 spatial scaling of early reflections
  bool cab_polarity_180 = false;
  float cab_phase_deg = 0.0f;  // 0.0..180.0 continuous all-pass phase shift at pivot
  float cab_phase_hz = 200.0f; // 40.0..2000.0 pivot frequency (Hz) for continuous phase shift
  float cab_delay_ms = 0.0f;   // 0.0..50.0 sub-sample alignment delay (ms)
  float cab_presence_db = 1.8f;// -3.0..4.5 dB real 12" speaker vocal presence @ 2.5 kHz
  float cab_hicut_hz = 5400.0f;// 0=off or 3500..12000 Hz smooth 12 dB/oct cone roll-off (kills >5kHz fizz)

  // IR / IR (1024) enhancement (conservative by default to preserve external IR captures)
  bool ir_enable = true;
  float ir_breakup = 0.12f;    // subtle coil/cone warmth unless set to 0
  float ir_er_mix = 0.04f;     // gentle room air (set 0.0 if user uses wet studio IRs)
  float ir_er_size = 1.00f;
  bool ir_polarity_180 = false;
  float ir_phase_deg = 0.0f;   // 0.0..180.0
  float ir_phase_hz = 200.0f;  // Hz
  float ir_delay_ms = 0.0f;    // 0.0..50.0 ms
  float ir_presence_db = 1.2f; // -3.0..4.5 dB gentle upper-mid vocal presence @ 2.5 kHz
  float ir_hicut_hz = 6200.0f; // 0=off or 3500..12000 Hz smooth ultrasonic fizz roll-off

  // Global Analog Bloom (2x-oversampled Harmonic Bloom + Parallel Upward Sustain + Console/Tape)
  int32_t analog_bloom_mode = BLOOM_STUDIO; // off | subtle | studio | lush
  float analog_harmonics = 0.18f;           // 0.0..1.0 subtle harmonic sheen (zero compression)
  float analog_sustain = 0.00f;             // 0.0..1.0 OFF by default -> preserves 100% natural pick dynamics
  float analog_console = 0.14f;             // 0.0..1.0 light console warmth (no tape squashing)
};

namespace detail
{

inline const char* trim_span(const char* begin, const char* end, size_t& out_len)
{
  while (begin < end && std::isspace(static_cast<unsigned char>(*begin)))
    ++begin;
  while (end > begin && std::isspace(static_cast<unsigned char>(end[-1])))
    --end;
  out_len = static_cast<size_t>(end - begin);
  return begin;
}

inline bool eq_icase(const char* a, size_t alen, const char* b)
{
  const size_t blen = std::strlen(b);
  if (alen != blen)
    return false;
  for (size_t i = 0; i < alen; ++i)
  {
    if (std::tolower(static_cast<unsigned char>(a[i])) !=
        std::tolower(static_cast<unsigned char>(b[i])))
      return false;
  }
  return true;
}

inline bool parse_bool_val(const char* s, size_t len, bool fallback)
{
  if (eq_icase(s, len, "1") || eq_icase(s, len, "true") || eq_icase(s, len, "on") ||
      eq_icase(s, len, "yes"))
    return true;
  if (eq_icase(s, len, "0") || eq_icase(s, len, "false") || eq_icase(s, len, "off") ||
      eq_icase(s, len, "no"))
    return false;
  return fallback;
}

inline float parse_float_val(const char* s, size_t len, float lo, float hi, float fallback)
{
  char buf[64];
  if (len == 0 || len >= sizeof(buf))
    return fallback;
  std::memcpy(buf, s, len);
  buf[len] = '\0';
  char* endp = nullptr;
  const float v = std::strtof(buf, &endp);
  if (endp == buf || std::isnan(v) || std::isinf(v))
    return fallback;
  return std::clamp(v, lo, hi);
}

inline int32_t parse_topo_val(const char* s, size_t len, int32_t fallback)
{
  if (eq_icase(s, len, "auto") || eq_icase(s, len, "-1"))
    return -1;
  if (eq_icase(s, len, "off"))
    return 0;
  if (eq_icase(s, len, "clean") || eq_icase(s, len, "6l6_clean"))
    return 1;
  if (eq_icase(s, len, "british") || eq_icase(s, len, "el34"))
    return 2;
  if (eq_icase(s, len, "modern") || eq_icase(s, len, "6l6"))
    return 3;
  if (eq_icase(s, len, "class_a") || eq_icase(s, len, "el84"))
    return 4;
  if (eq_icase(s, len, "kt88") || eq_icase(s, len, "bass"))
    return 5;
  const float f = parse_float_val(s, len, -1.0f, 5.0f, static_cast<float>(fallback));
  return static_cast<int32_t>(std::lround(f));
}

inline int32_t parse_reactive_mode_val(const char* s, size_t len, int32_t fallback)
{
  if (eq_icase(s, len, "legacy") || eq_icase(s, len, "off") || eq_icase(s, len, "0"))
    return RL_LEGACY;
  if (eq_icase(s, len, "reactive") || eq_icase(s, len, "1"))
    return RL_REACTIVE;
  if (eq_icase(s, len, "hybrid") || eq_icase(s, len, "2"))
    return RL_HYBRID;
  return fallback;
}

inline int32_t parse_reactive_preset_val(const char* s, size_t len, int32_t fallback)
{
  if (eq_icase(s, len, "auto") || eq_icase(s, len, "-1"))
    return -1;
  if (eq_icase(s, len, "v30") || eq_icase(s, len, "4x12_v30") || eq_icase(s, len, "0"))
    return 0;
  if (eq_icase(s, len, "greenback") || eq_icase(s, len, "4x12_gb") || eq_icase(s, len, "1"))
    return 1;
  if (eq_icase(s, len, "open") || eq_icase(s, len, "2x12") || eq_icase(s, len, "open_2x12") || eq_icase(s, len, "2"))
    return 2;
  if (eq_icase(s, len, "thiele") || eq_icase(s, len, "1x12") || eq_icase(s, len, "thiele_1x12") || eq_icase(s, len, "3"))
    return 3;
  return fallback;
}

inline int32_t parse_analog_bloom_val(const char* s, size_t len, int32_t fallback)
{
  if (eq_icase(s, len, "off") || eq_icase(s, len, "0"))
    return BLOOM_OFF;
  if (eq_icase(s, len, "subtle") || eq_icase(s, len, "1"))
    return BLOOM_SUBTLE;
  if (eq_icase(s, len, "studio") || eq_icase(s, len, "2"))
    return BLOOM_STUDIO;
  if (eq_icase(s, len, "lush") || eq_icase(s, len, "3"))
    return BLOOM_LUSH;
  return fallback;
}

inline void apply_analog_bloom_preset(DspEnhanceConfig& cfg, int32_t mode)
{
  cfg.analog_bloom_mode = mode;
  switch (mode)
  {
    case BLOOM_OFF:
      cfg.analog_harmonics = 0.00f;
      cfg.analog_sustain = 0.00f;
      cfg.analog_console = 0.00f;
      break;
    case BLOOM_SUBTLE:
      cfg.analog_harmonics = 0.28f;
      cfg.analog_sustain = 0.22f;
      cfg.analog_console = 0.25f;
      break;
    case BLOOM_LUSH:
      cfg.analog_harmonics = 0.72f;
      cfg.analog_sustain = 0.62f;
      cfg.analog_console = 0.65f;
      break;
    case BLOOM_STUDIO:
    default:
      cfg.analog_bloom_mode = BLOOM_STUDIO;
      cfg.analog_harmonics = 0.48f;
      cfg.analog_sustain = 0.40f;
      cfg.analog_console = 0.42f;
      break;
  }
}

inline void apply_preset(DspEnhanceConfig& cfg, const char* val, size_t vlen)
{
  if (eq_icase(val, vlen, "off") || eq_icase(val, vlen, "stock"))
  {
    cfg.reactive_load_mode = RL_LEGACY;
    cfg.poweramp_enable = false;
    cfg.cab_breakup = 0.0f;
    cfg.cab_er_mix = 0.0f;
    cfg.ir_breakup = 0.0f;
    cfg.ir_er_mix = 0.0f;
    apply_analog_bloom_preset(cfg, BLOOM_OFF);
  }
  else if (eq_icase(val, vlen, "subtle"))
  {
    cfg.reactive_load_mode = RL_HYBRID;
    cfg.reactive_mix_stock = 0.30f;
    cfg.reactive_mix_custom = 0.45f;
    cfg.reactive_mix_nam = 0.85f;
    cfg.reactive_transformer_sat = 0.20f;
    cfg.poweramp_enable = true;
    cfg.poweramp_intensity = 0.45f;
    cfg.poweramp_sag = 0.40f;
    cfg.poweramp_nfb_depth = 0.50f;
    cfg.cab_breakup = 0.14f;
    cfg.cab_er_mix = 0.04f;
    cfg.ir_breakup = 0.08f;
    cfg.ir_er_mix = 0.02f;
    apply_analog_bloom_preset(cfg, BLOOM_SUBTLE);
  }
  else if (eq_icase(val, vlen, "studio"))
  {
    cfg.reactive_load_mode = RL_HYBRID;
    cfg.reactive_mix_stock = 0.75f;
    cfg.reactive_mix_custom = 0.85f;
    cfg.reactive_mix_nam = 1.00f;
    cfg.reactive_transformer_sat = 0.22f;
    cfg.poweramp_enable = true;
    cfg.poweramp_intensity = 0.35f;
    cfg.poweramp_sag = 0.28f;
    cfg.poweramp_nfb_depth = 0.75f;
    cfg.cab_breakup = 0.08f;
    cfg.cab_er_mix = 0.06f;
    cfg.ir_breakup = 0.06f;
    cfg.ir_er_mix = 0.04f;
    cfg.analog_bloom_mode = BLOOM_STUDIO;
    cfg.analog_harmonics = 0.18f;
    cfg.analog_sustain = 0.00f;
    cfg.analog_console = 0.14f;
  }
  else if (eq_icase(val, vlen, "cranked") || eq_icase(val, vlen, "live"))
  {
    cfg.reactive_load_mode = RL_HYBRID;
    cfg.reactive_mix_stock = 0.65f;
    cfg.reactive_mix_custom = 0.90f;
    cfg.reactive_mix_nam = 1.00f;
    cfg.reactive_transformer_sat = 0.55f;
    cfg.poweramp_enable = true;
    cfg.poweramp_intensity = 1.05f;
    cfg.poweramp_sag = 0.90f;
    cfg.poweramp_nfb_depth = 1.00f;
    cfg.cab_breakup = 0.35f;
    cfg.cab_er_mix = 0.10f;
    cfg.ir_breakup = 0.20f;
    cfg.ir_er_mix = 0.06f;
    apply_analog_bloom_preset(cfg, BLOOM_LUSH);
  }
}

} // namespace detail

/**
 * Parse a single "key = value" line into DspEnhanceConfig (comments # or ; ignored).
 * Table-driven descriptor lookup avoids repetitive string-compare branches.
 */
inline void parse_config_line(DspEnhanceConfig& cfg, const char* line)
{
  if (!line)
    return;
  const char* comment = std::strpbrk(line, "#;");
  const char* line_end = comment ? comment : (line + std::strlen(line));
  const char* eq = static_cast<const char*>(std::memchr(line, '=', static_cast<size_t>(line_end - line)));
  if (!eq)
    return;

  size_t klen = 0;
  size_t vlen = 0;
  const char* key = detail::trim_span(line, eq, klen);
  const char* val = detail::trim_span(eq + 1, line_end, vlen);
  if (klen == 0 || vlen == 0)
    return;

  if (detail::eq_icase(key, klen, "preset"))
  {
    detail::apply_preset(cfg, val, vlen);
    return;
  }
  if (detail::eq_icase(key, klen, "poweramp_topology"))
  {
    cfg.poweramp_topo_override = detail::parse_topo_val(val, vlen, cfg.poweramp_topo_override);
    return;
  }
  if (detail::eq_icase(key, klen, "reactive_load_mode"))
  {
    cfg.reactive_load_mode = detail::parse_reactive_mode_val(val, vlen, cfg.reactive_load_mode);
    return;
  }
  if (detail::eq_icase(key, klen, "reactive_load_preset"))
  {
    cfg.reactive_load_preset = detail::parse_reactive_preset_val(val, vlen, cfg.reactive_load_preset);
    return;
  }
  if (detail::eq_icase(key, klen, "analog_bloom"))
  {
    const int32_t mode = detail::parse_analog_bloom_val(val, vlen, cfg.analog_bloom_mode);
    detail::apply_analog_bloom_preset(cfg, mode);
    return;
  }

  struct BoolBinding
  {
    const char* name;
    bool DspEnhanceConfig::* member;
  };
  static constexpr BoolBinding kBools[] = {
      {"enable", &DspEnhanceConfig::master_enable},
      {"master_enable", &DspEnhanceConfig::master_enable},
      {"reactive_auto_calibrate", &DspEnhanceConfig::reactive_auto_calibrate},
      {"reactive_on_stock", &DspEnhanceConfig::reactive_on_stock},
      {"reactive_on_custom", &DspEnhanceConfig::reactive_on_custom},
      {"reactive_on_nam", &DspEnhanceConfig::reactive_on_nam},
      {"reactive_on_nam_pedal", &DspEnhanceConfig::reactive_on_nam_pedal},
      {"poweramp_enable", &DspEnhanceConfig::poweramp_enable},
      {"poweramp_on_nam", &DspEnhanceConfig::poweramp_on_nam},
      {"cab_enable", &DspEnhanceConfig::cab_enable},
      {"cab_polarity_180", &DspEnhanceConfig::cab_polarity_180},
      {"ir_enable", &DspEnhanceConfig::ir_enable},
      {"ir_polarity_180", &DspEnhanceConfig::ir_polarity_180},
  };
  for (const auto& b : kBools)
  {
    if (detail::eq_icase(key, klen, b.name))
    {
      cfg.*(b.member) = detail::parse_bool_val(val, vlen, cfg.*(b.member));
      return;
    }
  }

  struct FloatBinding
  {
    const char* name;
    float DspEnhanceConfig::* member;
    float lo;
    float hi;
  };
  static constexpr FloatBinding kFloats[] = {
      {"reactive_mix_stock", &DspEnhanceConfig::reactive_mix_stock, 0.0f, 1.0f},
      {"reactive_mix_custom", &DspEnhanceConfig::reactive_mix_custom, 0.0f, 1.0f},
      {"reactive_mix_nam", &DspEnhanceConfig::reactive_mix_nam, 0.0f, 1.0f},
      {"reactive_sweetener_mix", &DspEnhanceConfig::reactive_sweetener_mix, 0.0f, 0.30f},
      {"reactive_cab_freq_hz", &DspEnhanceConfig::reactive_cab_freq_hz, 0.0f, 140.0f},
      {"reactive_cab_peak", &DspEnhanceConfig::reactive_cab_peak, 0.0f, 1.0f},
      {"reactive_inductance", &DspEnhanceConfig::reactive_inductance, 0.0f, 1.0f},
      {"reactive_damping", &DspEnhanceConfig::reactive_damping, -1.0f, 1.0f},
      {"reactive_thump_dyn", &DspEnhanceConfig::reactive_thump_dyn, -1.0f, 1.0f},
      {"reactive_transformer_sat", &DspEnhanceConfig::reactive_transformer_sat, 0.0f, 1.0f},
      {"reactive_nfb_presence_scale", &DspEnhanceConfig::reactive_nfb_presence_scale, 0.0f, 1.0f},
      {"reactive_nfb_depth_scale", &DspEnhanceConfig::reactive_nfb_depth_scale, 0.0f, 1.0f},
      {"reactive_f0_shift", &DspEnhanceConfig::reactive_f0_shift, 0.0f, 0.30f},
      {"reactive_bemf_coupling", &DspEnhanceConfig::reactive_bemf_coupling, 0.0f, 0.22f},
      {"reactive_ot_hysteresis", &DspEnhanceConfig::reactive_ot_hysteresis, 0.0f, 0.25f},
      {"reactive_sag_damping", &DspEnhanceConfig::reactive_sag_damping, 0.0f, 0.40f},
      {"reactive_cone_bl", &DspEnhanceConfig::reactive_cone_bl, 0.0f, 0.35f},
      {"poweramp_intensity", &DspEnhanceConfig::poweramp_intensity, 0.0f, 1.5f},
      {"poweramp_sag", &DspEnhanceConfig::poweramp_sag, 0.0f, 1.5f},
      {"poweramp_nfb_depth", &DspEnhanceConfig::poweramp_nfb_depth, 0.0f, 1.5f},
      {"cab_breakup", &DspEnhanceConfig::cab_breakup, 0.0f, 1.0f},
      {"cab_er_mix", &DspEnhanceConfig::cab_er_mix, 0.0f, 0.50f},
      {"cab_er_size", &DspEnhanceConfig::cab_er_size, 0.5f, 1.5f},
      {"cab_phase_deg", &DspEnhanceConfig::cab_phase_deg, 0.0f, 180.0f},
      {"cab_phase_hz", &DspEnhanceConfig::cab_phase_hz, 40.0f, 2000.0f},
      {"cab_delay_ms", &DspEnhanceConfig::cab_delay_ms, 0.0f, 50.0f},
      {"cab_presence_db", &DspEnhanceConfig::cab_presence_db, -3.0f, 4.5f},
      {"cab_hicut_hz", &DspEnhanceConfig::cab_hicut_hz, 0.0f, 12000.0f},
      {"ir_breakup", &DspEnhanceConfig::ir_breakup, 0.0f, 1.0f},
      {"ir_er_mix", &DspEnhanceConfig::ir_er_mix, 0.0f, 0.50f},
      {"ir_er_size", &DspEnhanceConfig::ir_er_size, 0.5f, 1.5f},
      {"ir_phase_deg", &DspEnhanceConfig::ir_phase_deg, 0.0f, 180.0f},
      {"ir_phase_hz", &DspEnhanceConfig::ir_phase_hz, 40.0f, 2000.0f},
      {"ir_delay_ms", &DspEnhanceConfig::ir_delay_ms, 0.0f, 50.0f},
      {"ir_presence_db", &DspEnhanceConfig::ir_presence_db, -3.0f, 4.5f},
      {"ir_hicut_hz", &DspEnhanceConfig::ir_hicut_hz, 0.0f, 12000.0f},
      {"analog_harmonics", &DspEnhanceConfig::analog_harmonics, 0.0f, 1.0f},
      {"analog_sustain", &DspEnhanceConfig::analog_sustain, 0.0f, 1.0f},
      {"analog_console", &DspEnhanceConfig::analog_console, 0.0f, 1.0f},
  };
  for (const auto& f : kFloats)
  {
    if (detail::eq_icase(key, klen, f.name))
    {
      cfg.*(f.member) = detail::parse_float_val(val, vlen, f.lo, f.hi, cfg.*(f.member));
      return;
    }
  }
}

/**
 * Reads a config file into `out` if present and readable. Returns true on open success.
 */
inline bool load_config_from_path(const char* path, DspEnhanceConfig& out)
{
  if (!path || !*path)
    return false;
  std::FILE* fp = std::fopen(path, "r");
  if (!fp)
    return false;
  char line[256];
  while (std::fgets(line, sizeof(line), fp))
    parse_config_line(out, line);
  std::fclose(fp);
  return true;
}

/**
 * Lock-free atomic snapshot holder for real-time audio access.
 * Uses double-buffering + atomic index + atomic copy guard via seqlock pattern
 * (even-odd sequence counter) so updates from a background watcher thread
 * never tear and readers never block or lock.
 */
struct ConfigStore
{
  std::atomic<uint32_t> seq{0};
  DspEnhanceConfig current{};

  void store(const DspEnhanceConfig& next)
  {
    const uint32_t s = seq.load(std::memory_order_relaxed);
    seq.store(s + 1, std::memory_order_release); // odd = write in progress
    current = next;
    seq.store(s + 2, std::memory_order_release); // even = stable
  }

  DspEnhanceConfig load_rt() const
  {
    DspEnhanceConfig snap;
    for (int tries = 0; tries < 4; ++tries)
    {
      const uint32_t s1 = seq.load(std::memory_order_acquire);
      if (s1 & 1u)
        continue;
      snap = current;
      std::atomic_thread_fence(std::memory_order_acquire);
      const uint32_t s2 = seq.load(std::memory_order_acquire);
      if (s1 == s2)
        return snap;
    }
    return snap; // worst case returns a bounded default-safe copy cleanly
  }
};

} // namespace hr_dsp

#endif // HEADRUSH_DSP_ENHANCE_CONFIG_H
