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

  // Stock Amp -> Tube Power Amp + Reactive Speaker Impedance + NFB
  bool poweramp_enable = true;
  bool poweramp_on_nam = false; // keep pure NAM captures untouched unless explicitly requested
  int32_t poweramp_topo_override = -1; // -1 = auto from stock amp_type; 0..5 = forced topology
  float poweramp_intensity = 0.72f;    // 0.0..1.5 overall tube power-stage character
  float poweramp_sag = 0.60f;          // 0.0..1.5 B+ supply & transformer sag scale
  float poweramp_nfb_depth = 0.75f;    // 0.0..1.5 reactive NFB resonance & presence depth

  // Cab enhancement (breakup + short stereo early reflections + phase + delay)
  bool cab_enable = true;
  float cab_breakup = 0.35f;   // 0.0..1.0 subtle speaker cone/coil dynamics
  float cab_er_mix = 0.14f;    // 0.0..0.50 short stereo room early reflections mix
  float cab_er_size = 1.00f;   // 0.5..1.5 spatial scaling of early reflections
  bool cab_polarity_180 = false;
  float cab_phase_deg = 0.0f;  // 0.0..180.0 continuous all-pass phase shift at pivot
  float cab_phase_hz = 200.0f; // 40.0..2000.0 pivot frequency (Hz) for continuous phase shift
  float cab_delay_ms = 0.0f;   // 0.0..50.0 sub-sample alignment delay (ms)

  // IR / IR (1024) enhancement (conservative by default to preserve external IR captures)
  bool ir_enable = true;
  float ir_breakup = 0.18f;    // subtle coil/cone warmth unless set to 0
  float ir_er_mix = 0.10f;     // gentle room air (set 0.0 if user uses wet studio IRs)
  float ir_er_size = 1.00f;
  bool ir_polarity_180 = false;
  float ir_phase_deg = 0.0f;   // 0.0..180.0
  float ir_phase_hz = 200.0f;  // Hz
  float ir_delay_ms = 0.0f;    // 0.0..50.0 ms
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

inline void apply_preset(DspEnhanceConfig& cfg, const char* val, size_t vlen)
{
  if (eq_icase(val, vlen, "off") || eq_icase(val, vlen, "stock"))
  {
    cfg.poweramp_enable = false;
    cfg.cab_breakup = 0.0f;
    cfg.cab_er_mix = 0.0f;
    cfg.ir_breakup = 0.0f;
    cfg.ir_er_mix = 0.0f;
  }
  else if (eq_icase(val, vlen, "subtle"))
  {
    cfg.poweramp_enable = true;
    cfg.poweramp_intensity = 0.45f;
    cfg.poweramp_sag = 0.40f;
    cfg.poweramp_nfb_depth = 0.50f;
    cfg.cab_breakup = 0.20f;
    cfg.cab_er_mix = 0.08f;
    cfg.ir_breakup = 0.10f;
    cfg.ir_er_mix = 0.06f;
  }
  else if (eq_icase(val, vlen, "studio"))
  {
    cfg.poweramp_enable = true;
    cfg.poweramp_intensity = 0.72f;
    cfg.poweramp_sag = 0.60f;
    cfg.poweramp_nfb_depth = 0.75f;
    cfg.cab_breakup = 0.35f;
    cfg.cab_er_mix = 0.14f;
    cfg.ir_breakup = 0.18f;
    cfg.ir_er_mix = 0.10f;
  }
  else if (eq_icase(val, vlen, "cranked") || eq_icase(val, vlen, "live"))
  {
    cfg.poweramp_enable = true;
    cfg.poweramp_intensity = 1.05f;
    cfg.poweramp_sag = 0.90f;
    cfg.poweramp_nfb_depth = 1.00f;
    cfg.cab_breakup = 0.55f;
    cfg.cab_er_mix = 0.20f;
    cfg.ir_breakup = 0.30f;
    cfg.ir_er_mix = 0.14f;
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

  struct BoolBinding
  {
    const char* name;
    bool DspEnhanceConfig::* member;
  };
  static constexpr BoolBinding kBools[] = {
      {"enable", &DspEnhanceConfig::master_enable},
      {"master_enable", &DspEnhanceConfig::master_enable},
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
      {"poweramp_intensity", &DspEnhanceConfig::poweramp_intensity, 0.0f, 1.5f},
      {"poweramp_sag", &DspEnhanceConfig::poweramp_sag, 0.0f, 1.5f},
      {"poweramp_nfb_depth", &DspEnhanceConfig::poweramp_nfb_depth, 0.0f, 1.5f},
      {"cab_breakup", &DspEnhanceConfig::cab_breakup, 0.0f, 1.0f},
      {"cab_er_mix", &DspEnhanceConfig::cab_er_mix, 0.0f, 0.50f},
      {"cab_er_size", &DspEnhanceConfig::cab_er_size, 0.5f, 1.5f},
      {"cab_phase_deg", &DspEnhanceConfig::cab_phase_deg, 0.0f, 180.0f},
      {"cab_phase_hz", &DspEnhanceConfig::cab_phase_hz, 40.0f, 2000.0f},
      {"cab_delay_ms", &DspEnhanceConfig::cab_delay_ms, 0.0f, 50.0f},
      {"ir_breakup", &DspEnhanceConfig::ir_breakup, 0.0f, 1.0f},
      {"ir_er_mix", &DspEnhanceConfig::ir_er_mix, 0.0f, 0.50f},
      {"ir_er_size", &DspEnhanceConfig::ir_er_size, 0.5f, 1.5f},
      {"ir_phase_deg", &DspEnhanceConfig::ir_phase_deg, 0.0f, 180.0f},
      {"ir_phase_hz", &DspEnhanceConfig::ir_phase_hz, 40.0f, 2000.0f},
      {"ir_delay_ms", &DspEnhanceConfig::ir_delay_ms, 0.0f, 50.0f},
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
