/* launcher_script.c -- see launcher_script.h. */
#include "launcher_script.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_err(char* err, size_t err_size, const char* fmt, ...)
{
  if (!err || err_size == 0)
    return;
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(err, err_size, fmt, ap);
  va_end(ap);
}

#define NAM_MOD_START "# --- NAM mod ---\n"
#define NAM_MOD_END "# --- end NAM mod ---\n"

static const char* const MOD_DESC =
  "# Anxiety OD (v1) process() hijack, optionally also Anxiety OD V2's --\n"
  "# the only NAM path(s) this build applies. One of each hijacked pedal's\n"
  "# knobs (Drive/Tone/Level) now selects/scans .nam model files.\n"
  "# (The additive, own-pedal-type design in patch_namloader.py is NOT\n"
  "# applied here -- see README.md.)\n";

static const char* const MOD_TAIL =
  "# LD_PRELOAD/NAM_HOOK_SLOT_*_ADDR are scoped to the /usr/Evil/Evil exec\n"
  "# below via `env`, NOT exported here -- exporting them shell-wide would\n"
  "# also preload libnam_preload.so into systemd-inhibit (a separate,\n"
  "# dynamically-linked ELF binary launched right below). Its constructor\n"
  "# writes to a hardcoded absolute vaddr valid only inside Evil's own\n"
  "# non-PIE layout; inside systemd-inhibit's unrelated address space that\n"
  "# write hits unmapped memory and segfaults it before it ever forks Evil\n"
  "# -- an infinite crash loop, stuck on the splash screen forever.\n"
  "if [ -d /media/az01-internal/Evil/usb_mnt ]; then\n"
  "  _tc_dir=\"/media/az01-internal/Evil/usb_mnt/Blocks/AMP\"\n"
  "  mkdir -p \"$_tc_dir\"\n"
  "  _write_tc() {\n"
  "    [ -f \"$_tc_dir/$1\" ] || printf '{\"data\":{\"Amp\":{\"childorder\":[\"TremSync\",\"DoubleStates\",\"Type\",\"Bright\",\"Treble\",\"Mid\",\"MidFreq\",\"Bass\",\"Presence\",\"GainA\",\"GainB\",\"TremSpeed\",\"TremDepth\",\"Master\",\"Tremolo\"],\"children\":{\"Bass\":{\"type\":0,\"value\":%s},\"Bright\":{\"state\":%s,\"type\":1},\"DoubleStates\":{\"state\":false,\"type\":3},\"GainA\":{\"type\":0,\"value\":%s},\"GainB\":{\"type\":0,\"value\":%s},\"Master\":{\"type\":0,\"value\":%s},\"Mid\":{\"type\":0,\"value\":%s},\"MidFreq\":{\"type\":0,\"value\":776},\"Presence\":{\"type\":0,\"value\":%s},\"Treble\":{\"type\":0,\"value\":%s},\"TremDepth\":{\"type\":0,\"value\":%s},\"TremSpeed\":{\"type\":0,\"value\":2},\"TremSync\":{\"state\":false,\"type\":1},\"Tremolo\":{\"state\":false,\"type\":1},\"Type\":{\"string\":\"85 M-2 Lead\",\"type\":4}}}},\"info\":{\"version\":\"1.0.9\"}}\\n' \"$2\" \"$3\" \"$4\" \"$4\" \"$5\" \"$6\" \"$7\" \"$8\" \"$9\" > \"$_tc_dir/$1\"\n"
  "  }\n"
  "  _write_tc \"MESA TC-100 CH1 CLEAN.block\" 55 false 45 60 50 55 60 11\n"
  "  _write_tc \"MESA TC-100 CH2 LO-GAIN.block\" 52 false 60 55 58 55 58 12\n"
  "  _write_tc \"MESA TC-100 CH3 HI-GAIN.block\" 48 true 68 52 54 58 60 13\n"
  "  _wc_dir=\"/media/az01-internal/Evil/usb_mnt/Blocks/WAKE CHORUS\"\n"
  "  mkdir -p \"$_wc_dir\"\n"
  "  _write_wc() {\n"
  "    [ -f \"$_wc_dir/$1\" ] || printf '{\"data\":{\"Wake Chorus\":{\"childorder\":[\"Sync\",\"Rate\",\"Depth\",\"Feedback\",\"Mix\"],\"children\":{\"Depth\":{\"type\":0,\"value\":%s},\"Feedback\":{\"type\":0,\"value\":%s},\"Mix\":{\"type\":0,\"value\":%s},\"Rate\":{\"type\":0,\"value\":%s},\"Sync\":{\"state\":%s,\"type\":1}}}},\"info\":{\"version\":\"1.0.9\"}}\\n' \"$2\" \"$3\" \"$4\" \"$5\" \"$6\" > \"$_wc_dir/$1\"\n"
  "  }\n"
  "  _write_wc \"+DEFAULT WAKE.block\" 50 0 50 0.45 false\n"
  "  _write_wc \"80s RACK LUSH.block\" 68 0 58 0.35 false\n"
  "  _write_wc \"DARK OCTAVE PAD.block\" 72 88 74 0.28 false\n"
  "  _write_wc \"DEEP OCEAN.block\" 85 15 66 0.22 false\n"
  "  _write_wc \"GLASSY CLEAN.block\" 32 0 34 0.65 false\n"
  "  _write_wc \"PURE 8-VOICE VIBRATO.block\" 62 0 100 1.8 false\n"
  "  _write_wc \"ROTARY LESLIE FAST.block\" 52 10 82 4.8 false\n"
  "  _write_wc \"SUB OCTAVE SHIMMER.block\" 55 62 54 0.4 false\n"
  "  _rs_dir=\"/media/az01-internal/Evil/usb_mnt/Blocks/ROCKSTAR\"\n"
  "  mkdir -p \"$_rs_dir\"\n"
  "  _write_rs() {\n"
  "    [ -f \"$_rs_dir/$1\" ] || printf '{\"data\":{\"RockStar\":{\"childorder\":[\"Sync\",\"Rate\",\"Depth\",\"Feedback\",\"Mix\"],\"children\":{\"Depth\":{\"type\":0,\"value\":%s},\"Feedback\":{\"type\":0,\"value\":%s},\"Mix\":{\"type\":0,\"value\":%s},\"Rate\":{\"type\":0,\"value\":%s},\"Sync\":{\"state\":%s,\"type\":1}}}},\"info\":{\"version\":\"1.0.9\"}}\\n' \"$2\" \"$3\" \"$4\" \"$5\" \"$6\" > \"$_rs_dir/$1\"\n"
  "  }\n"
  "  _write_rs \"+DEFAULT ROCKSTAR.block\" 62 55 50 0.45 false\n"
  "  _write_rs \"80s LA STUDIO CLEAN.block\" 58 65 48 0.38 false\n"
  "  _write_rs \"DIMENSION D MODE 4.block\" 72 88 52 0.55 false\n"
  "  _write_rs \"HYPER TRI-STEREO.block\" 85 95 62 0.72 false\n"
  "  _write_rs \"LIQUID LEAD ARENA.block\" 66 75 45 1.15 false\n"
  "  _write_rs \"SHIMMERING ARPEGGIO.block\" 74 80 58 0.30 false\n"
  "  _write_rs \"SUBTLE WIDE RHYTHM.block\" 40 45 36 0.28 false\n"
  "  _write_rs \"PURE TRI-VIBRATO.block\" 78 60 100 2.40 false\n"
  "  _st_dir=\"/media/az01-internal/Evil/usb_mnt/Blocks/SPACE TAPE\"\n"
  "  mkdir -p \"$_st_dir\"\n"
  "  _write_st() {\n"
  "    [ -f \"$_st_dir/$1\" ] || printf '{\"data\":{\"Space Tape\":{\"childorder\":[\"Sync\",\"Delay\",\"Feedback\",\"RecordLevel\",\"Mix\",\"HeadTilt\",\"Wow\",\"Hiss\"],\"children\":{\"Delay\":{\"type\":0,\"value\":%s},\"Feedback\":{\"type\":0,\"value\":%s},\"HeadTilt\":{\"type\":0,\"value\":%s},\"Hiss\":{\"state\":%s,\"type\":1},\"Mix\":{\"type\":0,\"value\":%s},\"RecordLevel\":{\"type\":0,\"value\":%s},\"Sync\":{\"state\":false,\"type\":1},\"Wow\":{\"type\":0,\"value\":%s}}}},\"info\":{\"version\":\"1.0.9\"}}\\n' \"$2\" \"$3\" \"$4\" \"$5\" \"$6\" \"$7\" \"$8\" > \"$_st_dir/$1\"\n"
  "  }\n"
  "  _write_st \"+DEFAULT SPACE TAPE.block\" 320 45 50 true 36 35 1600\n"
  "  _write_st \"SLAPBACK RE-201.block\" 115 24 10 false 42 25 800\n"
  "  _write_st \"TRIPLE HEAD PING-PONG.block\" 375 56 88 true 40 30 1400\n"
  "  _write_st \"WORN WARM LO-FI.block\" 440 62 72 true 46 85 3800\n"
  "  _write_st \"PINK FLOYD DOTTED.block\" 480 52 54 false 38 40 1200\n"
  "  _write_st \"COSMIC SELF-OSCILLATION.block\" 310 99 98 true 48 68 2800\n"
  "  _d2_dir=\"/media/az01-internal/Evil/usb_mnt/Blocks/2290 DYNAMIC\"\n"
  "  mkdir -p \"$_d2_dir\"\n"
  "  _write_d2() {\n"
  "    [ -f \"$_d2_dir/$1\" ] || printf '{\"data\":{\"2290 Dynamic\":{\"childorder\":[\"Sync\",\"Delay\",\"Feedback\",\"Ratio\",\"Width\",\"Stereo\",\"EnvFbk\",\"EnvMix\",\"EnvRate\",\"LoCut\",\"HiCut\",\"Mix\"],\"children\":{\"Delay\":{\"type\":0,\"value\":%s},\"EnvFbk\":{\"type\":0,\"value\":%s},\"EnvMix\":{\"type\":0,\"value\":%s},\"EnvRate\":{\"type\":0,\"value\":%s},\"Feedback\":{\"type\":0,\"value\":%s},\"HiCut\":{\"type\":0,\"value\":%s},\"LoCut\":{\"type\":0,\"value\":%s},\"Mix\":{\"type\":0,\"value\":%s},\"Ratio\":{\"type\":0,\"value\":%s},\"Stereo\":{\"state\":%s,\"type\":1},\"Sync\":{\"state\":false,\"type\":1},\"Width\":{\"type\":0,\"value\":%s}}}},\"info\":{\"version\":\"1.0.9\"}}\\n' \"$2\" \"$3\" \"$4\" \"$5\" \"$6\" \"$7\" \"$8\" \"$9\" \"${10}\" \"${11}\" \"${12}\" > \"$_d2_dir/$1\"\n"
  "  }\n"
  "  _write_d2 \"+DEFAULT 2290.block\" 375 30 55 0.25 42 6500 90 40 75 false 30\n"
  "  _write_d2 \"THE EDGE DOTTED 8TH.block\" 380 25 20 0.16 48 7500 110 46 75 false 25\n"
  "  _write_d2 \"LUKATHER RACK LEAD.block\" 440 35 78 0.30 44 6000 120 42 100 false 38\n"
  "  _write_d2 \"PING-PONG CRYSTAL.block\" 340 40 45 0.22 50 8500 85 45 75 true 42\n"
  "  _write_d2 \"DUCKED FAST SOLO.block\" 410 30 92 0.28 52 7000 100 50 50 false 35\n"
  "  _write_d2 \"AMBIENT WIDE CLOUD.block\" 520 55 60 0.42 64 5200 140 52 125 true 65\n"
  "  _mb_dir=\"/media/az01-internal/Evil/usb_mnt/Blocks/MEMORY BBD\"\n"
  "  mkdir -p \"$_mb_dir\"\n"
  "  _write_mb() {\n"
  "    [ -f \"$_mb_dir/$1\" ] || printf '{\"data\":{\"Memory BBD\":{\"childorder\":[\"Sync\",\"Delay\",\"Feedback\",\"InputGain\",\"Mix\",\"LFOSpeed\",\"LFODepth\",\"Hiss\"],\"children\":{\"Delay\":{\"type\":0,\"value\":%s},\"Feedback\":{\"type\":0,\"value\":%s},\"Hiss\":{\"state\":%s,\"type\":1},\"InputGain\":{\"type\":0,\"value\":%s},\"LFODepth\":{\"type\":0,\"value\":%s},\"LFOSpeed\":{\"type\":0,\"value\":%s},\"Mix\":{\"type\":0,\"value\":%s},\"Sync\":{\"state\":false,\"type\":1}}}},\"info\":{\"version\":\"1.0.9\"}}\\n' \"$2\" \"$3\" \"$4\" \"$5\" \"$6\" \"$7\" \"$8\" > \"$_mb_dir/$1\"\n"
  "  }\n"
  "  _write_mb \"+DEFAULT MEMORY BBD.block\" 300 43 false 50 25 0.70 35\n"
  "  _write_mb \"DM-2 DARK SOLO THICK.block\" 330 48 true 68 18 0.50 40\n"
  "  _write_mb \"DMM MODULATED CHORUS.block\" 360 44 false 58 62 0.90 44\n"
  "  _write_mb \"ANALOG SLAPBACK 110MS.block\" 110 20 true 62 10 0.40 38\n"
  "  _write_mb \"PSYCHEDELIC WARP.block\" 260 66 false 78 88 2.40 48\n"
  "  _write_mb \"WARM BED PAD.block\" 440 58 true 55 32 0.35 45\n"
  "  _hl_dir=\"/media/az01-internal/Evil/usb_mnt/Blocks/HYPER LUMINAL\"\n"
  "  mkdir -p \"$_hl_dir\"\n"
  "  _write_hl() {\n"
  "    [ -f \"$_hl_dir/$1\" ] || printf '{\"data\":{\"Hyper Luminal\":{\"childorder\":[\"Threshold\",\"Attack\",\"Release\",\"Ratio\",\"Knee\",\"Gain\"],\"children\":{\"Attack\":{\"type\":0,\"value\":%s},\"Gain\":{\"type\":0,\"value\":%s},\"Knee\":{\"type\":0,\"value\":%s},\"Ratio\":{\"type\":0,\"value\":%s},\"Release\":{\"type\":0,\"value\":%s},\"Threshold\":{\"type\":0,\"value\":%s}}}},\"info\":{\"version\":\"1.0.9\"}}\\n' \"$2\" \"$3\" \"$4\" \"$5\" \"$6\" \"$7\" > \"$_hl_dir/$1\"\n"
  "  }\n"
  "  _write_hl \"+DEFAULT SYM COMP.block\" 1.73 16.0 24.44 4 4000 -24\n"
  "  _write_hl \"SSL G-BUS GLUE.block\" 12.0 17.5 4.44 4 4000 -22\n"
  "  _write_hl \"1176 FET PUNCH.block\" 0.25 18.0 14.44 8 2400 -28\n"
  "  _write_hl \"FET ALL-BUTTONS SMASH.block\" 0.08 16.5 14.44 20 1200 -36\n"
  "  _write_hl \"NY PARALLEL GROOVE.block\" 2.50 18.5 24.44 10 180 -34\n"
  "  _write_hl \"TRANSPARENT CLEAN BOOST.block\" 1.00 24.0 24.44 4 5 -18\n"
  "  _write_rv() {\n"
  "    mkdir -p \"/media/az01-internal/Evil/usb_mnt/Blocks/$1\"\n"
  "    [ -f \"/media/az01-internal/Evil/usb_mnt/Blocks/$1/$2\" ] || printf '{\"data\":{\"%s\":{\"childorder\":[\"Sync\",\"Delay\",\"Feedback\",\"Ratio\",\"Width\",\"Stereo\",\"EnvFbk\",\"EnvMix\",\"EnvRate\",\"LoCut\",\"HiCut\",\"Mix\"],\"children\":{\"Delay\":{\"type\":0,\"value\":%s},\"EnvFbk\":{\"type\":0,\"value\":%s},\"EnvMix\":{\"type\":0,\"value\":%s},\"EnvRate\":{\"type\":0,\"value\":0.25},\"Feedback\":{\"type\":0,\"value\":%s},\"HiCut\":{\"type\":0,\"value\":%s},\"LoCut\":{\"type\":0,\"value\":%s},\"Mix\":{\"type\":0,\"value\":%s},\"Ratio\":{\"type\":0,\"value\":%s},\"Stereo\":{\"state\":%s,\"type\":1},\"Sync\":{\"state\":false,\"type\":1},\"Width\":{\"type\":0,\"value\":%s}}}},\"info\":{\"version\":\"1.0.9\"}}\\n' \"$3\" \"$4\" \"$5\" \"$6\" \"$7\" \"$8\" \"$9\" \"${10}\" \"${11}\" \"${12}\" \"${13}\" > \"/media/az01-internal/Evil/usb_mnt/Blocks/$1/$2\"\n"
  "  }\n"
  "  _write_rv \"BIGSKY MX\" \"+DEFAULT BIGSKY MX.block\" \"BigSky MX\" 20 50 50 22 9000 1000 35 35 false 45\n"
  "  _write_rv \"BIGSKY MX\" \"CLOUD CATHEDRAL SERIES.block\" \"BigSky MX\" 35 65 50 38 7500 850 48 55 true 60\n"
  "  _write_rv \"MERCURYX\" \"+DEFAULT MERCURYX.block\" \"MercuryX\" 2000 25 50 18 7000 90 35 50 false 40\n"
  "  _write_rv \"MERCURYX\" \"SHIMMER AUTO-SWELL.block\" \"MercuryX\" 2800 55 85 32 8500 90 48 50 false 55\n"
  "  _write_rv \"GOLDEN VERB\" \"+DEFAULT PLATE 140.block\" \"Golden Verb\" 10 50 50 22 7000 90 32 75 false 30\n"
  "  _write_rv \"GOLDEN VERB\" \"SPRING 65 DRIP.block\" \"Golden Verb\" 5 50 50 24 5500 90 38 20 false 35\n"
  "  _write_rv \"GOLDEN VERB\" \"HALL 224 VINTAGE.block\" \"Golden Verb\" 18 50 50 35 6500 90 36 125 false 40\n"
  "  _write_rv \"VENTRIS DUAL\" \"+DEFAULT VENTRIS.block\" \"Ventris Dual\" 15 50 40 16 6500 90 35 75 false 67\n"
  "  _write_rv \"VENTRIS DUAL\" \"WIDE ROOM SPILLOVER.block\" \"Ventris Dual\" 25 70 50 28 7200 90 42 75 false 95\n"
  "  _write_rv \"BLACKHOLE\" \"+DEFAULT BLACKHOLE.block\" \"Blackhole\" 0 30 50 75 6000 90 48 18 false 70\n"
  "  _write_rv \"BLACKHOLE\" \"REVERSE GRAVITY VOID.block\" \"Blackhole\" 20 40 55 15 5500 90 55 25 false 85\n"
  "  _write_rv \"LEAD STUDIO\" \"+DEFAULT LEAD STUDIO.block\" \"Lead Studio\" 420 45 25 42 3800 180 32 75 true 28\n"
  "  _write_rv \"LEAD STUDIO\" \"LIQUID SOLO PINGPONG.block\" \"Lead Studio\" 460 55 35 48 3400 200 36 75 true 35\n"
  "  _write_rv \"LEAD STUDIO\" \"ANDY DUAL STEREO.block\" \"Lead Studio\" 380 40 20 40 4200 160 30 75 false 25\n"
  "  _write_rv \"AMBIENT CLEAN\" \"+DEFAULT AMBIENT CLEAN.block\" \"Ambient Clean\" 1200 20 25 52 5200 140 38 75 true 45\n"
  "  _write_rv \"AMBIENT CLEAN\" \"VELVET CLEAN HALL.block\" \"Ambient Clean\" 1400 0 20 48 4800 150 35 75 false 40\n"
  "  _write_rv \"AMBIENT CLEAN\" \"SILK SHIMMER CLOUD.block\" \"Ambient Clean\" 1600 35 30 68 5800 130 44 100 true 55\n"
  "fi\n";

#define OLD_EXEC "systemd-inhibit --what=handle-power-key /usr/Evil/Evil"

typedef struct
{
  char* data;
  size_t len;
  size_t cap;
} StrBuf;

static bool sb_reserve(StrBuf* sb, size_t extra)
{
  if (sb->len + extra + 1 <= sb->cap)
    return true;
  size_t new_cap = sb->cap ? sb->cap * 2 : 256;
  while (new_cap < sb->len + extra + 1)
    new_cap *= 2;
  char* n = (char*)realloc(sb->data, new_cap);
  if (!n)
    return false;
  sb->data = n;
  sb->cap = new_cap;
  return true;
}

static bool sb_append(StrBuf* sb, const char* s, size_t len)
{
  if (!sb_reserve(sb, len))
    return false;
  memcpy(sb->data + sb->len, s, len);
  sb->len += len;
  sb->data[sb->len] = '\0';
  return true;
}

static bool sb_append_str(StrBuf* sb, const char* s)
{
  return sb_append(sb, s, strlen(s));
}

bool nam_build_launcher_script(const char* stock_script_text, const char* hook_slot_addr_hex,
                                const char* hook_slot_v2_addr_hex, const char* hook_slot_amp_addr_hex,
                                const char* hook_slot_cab_addr_hex, const char* hook_slot_ir_addr_hex,
                                const char* hook_slot_ui_desc_addr_hex, const char* hook_slot_ui_tag_addr_hex,
                                const char* hook_slot_wake_chorus_addr_hex,
                                const char* hook_slot_wake_ui_desc_addr_hex,
                                const char* hook_slot_rockstar_chorus_addr_hex,
                                const char* hook_slot_spacetape_addr_hex,
                                const char* hook_slot_delay2290_addr_hex,
                                const char* hook_slot_memorybbd_addr_hex,
                                const char* hook_slot_hyperluminal_addr_hex,
                                char** out, char* err, size_t err_size)
{
  *out = NULL;

  StrBuf comment = {0};
  bool ok = true;
  ok = ok && sb_append_str(&comment, NAM_MOD_START);
  ok = ok && sb_append_str(&comment, MOD_DESC);
  ok = ok && sb_append_str(&comment, MOD_TAIL);
  ok = ok && sb_append_str(&comment, NAM_MOD_END);
  if (!ok)
  {
    set_err(err, err_size, "out of memory");
    free(comment.data);
    return false;
  }

  StrBuf script = {0};
  const char* start = strstr(stock_script_text, NAM_MOD_START);
  const char* end = start ? strstr(start, NAM_MOD_END) : NULL;

  if (start && end)
  {
    size_t block_end = (size_t)(end - stock_script_text) + strlen(NAM_MOD_END);
    ok = ok && sb_append(&script, stock_script_text, (size_t)(start - stock_script_text));
    ok = ok && sb_append(&script, comment.data, comment.len);
    ok = ok && sb_append_str(&script, stock_script_text + block_end);
  }
  else
  {
    const char* marker = strstr(stock_script_text, "while [ 1 ]");
    if (!marker)
    {
      set_err(err, err_size, "stock launcher script has neither an existing NAM-mod block nor a 'while [ 1 ]' "
                              "marker to insert one before -- stock script layout changed, re-verify before "
                              "proceeding.");
      free(comment.data);
      free(script.data);
      return false;
    }
    ok = ok && sb_append(&script, stock_script_text, (size_t)(marker - stock_script_text));
    ok = ok && sb_append(&script, comment.data, comment.len);
    ok = ok && sb_append_str(&script, "\n");
    ok = ok && sb_append_str(&script, marker);
  }
  free(comment.data);
  if (!ok)
  {
    set_err(err, err_size, "out of memory");
    free(script.data);
    return false;
  }

  /* count occurrences of old_exec */
  int count = 0;
  const char* p = script.data;
  while ((p = strstr(p, OLD_EXEC)) != NULL)
  {
    count++;
    p += strlen(OLD_EXEC);
  }
  if (count != 1)
  {
    set_err(err, err_size,
            "expected exactly 1 occurrence of %s in the launcher script, found %d -- stock script layout changed, "
            "re-verify before proceeding.",
            OLD_EXEC, count);
    free(script.data);
    return false;
  }

  StrBuf final = {0};
  const char* hit = strstr(script.data, OLD_EXEC);
  ok = ok && sb_append(&final, script.data, (size_t)(hit - script.data));
  ok = ok && sb_append_str(&final, "systemd-inhibit --what=handle-power-key env LD_PRELOAD=/usr/Evil/libnam_preload.so NAM_HOOK_SLOT_GONK_ADDR=");
  ok = ok && sb_append_str(&final, hook_slot_addr_hex);
  const struct {
    const char* name;
    const char* hex;
  } optional_slots[] = {
      {"NAM_HOOK_SLOT_GONK_V2_ADDR", hook_slot_v2_addr_hex},
      {"NAM_HOOK_SLOT_AMP_ADDR", hook_slot_amp_addr_hex},
      {"NAM_HOOK_SLOT_CAB_ADDR", hook_slot_cab_addr_hex},
      {"NAM_HOOK_SLOT_IR_ADDR", hook_slot_ir_addr_hex},
      {"NAM_HOOK_SLOT_UI_DESC_ADDR", hook_slot_ui_desc_addr_hex},
      {"NAM_HOOK_SLOT_UI_TAG_ADDR", hook_slot_ui_tag_addr_hex},
      {"NAM_HOOK_SLOT_WAKE_CHORUS_ADDR", hook_slot_wake_chorus_addr_hex},
      {"NAM_HOOK_SLOT_WAKE_UI_DESC_ADDR", hook_slot_wake_ui_desc_addr_hex},
      {"NAM_HOOK_SLOT_ROCKSTAR_CHORUS_ADDR", hook_slot_rockstar_chorus_addr_hex},
      {"NAM_HOOK_SLOT_SPACETAPE_ADDR", hook_slot_spacetape_addr_hex},
      {"NAM_HOOK_SLOT_DELAY2290_ADDR", hook_slot_delay2290_addr_hex},
      {"NAM_HOOK_SLOT_MEMORYBBD_ADDR", hook_slot_memorybbd_addr_hex},
      {"NAM_HOOK_SLOT_HYPERLUMINAL_ADDR", hook_slot_hyperluminal_addr_hex},
  };
  for (size_t i = 0; i < sizeof(optional_slots) / sizeof(optional_slots[0]); ++i)
  {
    if (optional_slots[i].hex)
    {
      ok = ok && sb_append_str(&final, " ");
      ok = ok && sb_append_str(&final, optional_slots[i].name);
      ok = ok && sb_append_str(&final, "=");
      ok = ok && sb_append_str(&final, optional_slots[i].hex);
    }
  }
  ok = ok && sb_append_str(&final, " /usr/Evil/Evil");
  ok = ok && sb_append_str(&final, hit + strlen(OLD_EXEC));
  free(script.data);
  if (!ok)
  {
    set_err(err, err_size, "out of memory");
    free(final.data);
    return false;
  }

  *out = final.data;
  return true;
}
