# Real-Time DSP, NAM A2 Engine, Reactive Load & Analog Bloom

## 1. Hook Routing Overview (`patch/nam_hook.cpp`)

`libnam_hook.so` is compiled for ARMv7-A Cortex-A17 (`-march=armv7-a -mfpu=neon-vfpv4 -mfloat-abi=hard -O3 -ffast-math -DNAM_ENABLE_A2_FAST -DNAM_SAMPLE_FLOAT -static-libstdc++ -static-libgcc`) and exposes:

| Slot / Function | Target Stock Block | Role |
| :--- | :--- | :--- |
| `nam_process_gonk` | Anxiety OD (`v1`, optional `v2`) | NAM A2 inference (+ optional pedal RL), raised-cosine preset switching, Gain/Tone/Level mapping |
| `nam_process_amp` | `82 LEAD 800 Bright` + Custom Amps | Routes stock `amp_type 0..52` + Custom Amps `53..62` + power-amp / reactive-load / sag |
| `nam_process_cab` | Stock Cab block | Post-cab breakup, early reflections, all-pass phase/delay + **Global `AnalogBloomChannel`** |
| `nam_process_ir` | IR / IR (1024) block | Conservative coil/air enhance + **Global `AnalogBloomChannel`** |
| `nam_process_wake_chorus` | Additive `Wake Chorus` (`FX_ID 168`) | 8-voice quadrature chorus/vibrato + parallel clean polyphonic sub-octave (`dsp_wake_chorus.h`) |
| `nam_resolve_amp_ui_desc` / `_tag` | `trampoline_ui.bin` | Custom amp parameter labels/tags (`IDs 53..62`) |
| `nam_resolve_fx_ui_desc` | `trampoline_wake.bin` | `Wake Chorus` parameter descriptors (`Rate`, `Depth`, `Mix`, `Octave`, sync) |

### Audio-Thread Invariants
- Never allocate, lock a contended mutex, or touch disk in `nam_process_*`.
- Maintain strict **per-instance state isolation** keyed by `this_` (instance pool) so dual signal chains (`Evil`'s two engines or multiple Cab/IR blocks) never share filter/delay history and never corrupt channel buffers.
- Flush subnormals explicitly (`sanitize_sample`, `denormalFloor = 1e-18f` / `1e-24f` in `dsp_common.h` and `ReactiveLoadSimulator.h`) so tails never trigger ARM VFP/NEON slow paths or CPU spikes.
- Check the bypassed flag (`*(this_ + 0x26b) != 0`, where `0 = ACTIVE/ON` and `!= 0 = BYPASSED/OFF`) immediately for dry passthrough.

---

## 2. NAM A2 Engine & Custom Amps (`IDs 53..62`)

- **Model Loading & Switching:** Background worker scans `.nam` models from USB storage (`/media/az01-internal/Evil/usb_mnt/...`), initializes NAM A2 Fast WaveNet/LSTM graphs off-thread, and swaps active pointers with a **raised-cosine crossfade** (50-100 ms) to prevent clicks/DC jumps.
- **Custom Amps (`53..62`):**
  - `53`: Mesa Triple Crown Ch2 | `54`: Mesa Lone Star | `55`: Mesa Triple Crown Lead
  - `56`: Dumble Steel String | `57`: Dumble ODS | `58`: Elmwood Bonneville 50
  - `59`: **IRENE** | `60`: **JON** | `61`: 5150 Original 1992 Rhythm | `62`: 5150 Original LEAD
  - **5150 Lead (`62`) tuning:** Dual 6-stage asymmetric tube cascaded preamp (`k5150LeadCascade`) with cathode bypass shelves and active post-EQ (high-gain Peavey 5150 voicing without muddy sub-bass flub).
  - **Triple Crown Lead (`55`) tuning:** Tight 4-stage cascaded preamp with higher gain staging and switchable Tight HPF character.
  - **IRENE (`59`) tuning:** Dual-band pick-attack preservation (`+78%` transient release / uncompressed pick window) + soft peak-envelope limiting instead of heavy RMS squash.

---

## 3. Switchable `ReactiveLoadSimulator` + Offline `NamLoadCalibrator`

Implemented in `patch/ReactiveLoadSimulator.{h,cpp}` and `patch/NamLoadCalibrator.{h,cpp}`.

### Physical Circuit Model
Models real amplifier-speaker interaction $Z_{\text{cab}}(s) = Z_{\text{voice}}(s) + Z_{\text{res}}(s)$ behind output impedance $Z_{\text{out}}$ (modulated by NFB Depth/Presence and $1/f$-weighted output transformer hysteresis saturation), normalized to **exact 0 dB at 400 Hz** (`calibrationRefHz = 400.0f`):
- 4 built-in Thiele-Small driver presets:
  - `0`: `4x12 Closed V30` ($f_0 = 95\text{ Hz}$)
  - `1`: `4x12 Greenback` ($f_0 = 102\text{ Hz}$)
  - `2`: `2x12 Open Back Combo` ($f_0 = 82\text{ Hz}$)
  - `3`: `1x12 Thiele Ported` ($f_0 = 78\text{ Hz}$)
- Dynamic cone-excursion $R_{ms}$ modulation + voice-coil thermal $R_e$ rise (`speaker_thump_dyn`).
- `ReactiveLoadMode` (`dsp_enhance_config.h`):
  - `RL_LEGACY (0)`: Classic `dsp_poweramp.h` static NFB EQ + B+ sag only.
  - `RL_REACTIVE (1)`: Physical `ReactiveLoadSimulator` across NAM, stock, and custom amps.
  - `RL_HYBRID (2, default)`: Keeps tube/B+ sag from `dsp_poweramp.h` (zeroing static NFB depth to avoid double-peaking) + physical `ReactiveLoadSimulator`.

### Offline NAM Auto-Calibrator (`NamLoadCalibrator`)
Runs once per `.nam` model at load time off the audio thread (zero heap allocations):
- Probes small-signal (`-24 dBFS`) and large-signal (`-6 dBFS`) bursts across resonance (`80-110 Hz`, fine scan `65-140 Hz`), midrange dip (`200-300 Hz`), and voice-coil rise (`2200-3500 Hz`).
- Classifies NAM capture automatically:
  - **Case 1 ($\Delta_{\text{res}} < 1.5\text{ dB}$):** Direct/resistive amp capture -> applies full reactive load (`mix = 1.0`, `damping = 0.35`).
  - **Case 2 ($1.5 \dots 4.5\text{ dB}$):** Partial reactive capture -> linearly scales down reactive mix (`0.65 -> 0.25`) so resonance isn't doubled.
  - **Case 3 ($\Delta_{\text{res}} > 4.5\text{ dB}$):** Already captured with full reactive load -> bypasses reactive load (`mix = 0.0` or user `sweetener` mix).

### Anti-Dulling Design Lesson
Beware double-filtering or steep pre-tilt in reactive/poweramp/cab chains:
- Avoid stacking uncompensated high-frequency `1/f` OT losses with low-cutoff LPF shelves across `dsp_poweramp.h` (`tx_warmth_hz` raised to `10.5-15.5 kHz`), `ReactiveLoadSimulator.cpp` (keep upper harmonics airy), and `dsp_cab_enhance.h` (parallel HF restoration when breakup darkens highs).

---

## 4. Global 2x-Oversampled `AnalogBloomChannel` (`dsp_cab_enhance.h`)

Applied post-Cab (`nam_process_cab`) and post-IR (`nam_process_ir`) so **every rig** (stock amps, custom amps, and NAM profiles) gains analog harmonic richness, sustain, and air without aliasing:
1. **Band-Limited Harmonic Bloom (2x oversampled):** Splits a $180\text{ Hz}\dots 4.5\text{ kHz}$ musical band and mixes subtle asymmetric even ($2f_0$, class-A warmth) + odd ($3f_0$, harmonic bite) harmonics (`analog_harmonics`), downsampled cleanly via 2x half-band/biquad anti-imaging.
2. **Parallel Upward Micro-Sustain (`analog_sustain`):** Program-dependent envelope follower lifts decaying note tails cleanly (`1.40x` sustain calibration) without squashing initial pick attack.
3. **2x-Oversampled Console/Tape Output Transformer (`analog_console`):** Gentle iron hysteresis + slight transformer sheen (`studio` default: `analog_bloom_mode = BLOOM_STUDIO`).

---

## 5. Wake Chorus DSP (`patch/dsp_wake_chorus.h` + `nam_process_wake_chorus`)

- **ChorusEngine ABI & Bypass Polarity:** `+0x26b` is the **bypass** byte (`0 = ACTIVE / ON`, `non-zero = BYPASSED / OFF` — verified in `ChorusEngine::process` `0x2df424` and `AnxietyOD::process`). Alt-bus routing uses `+0x2bf` + `(*flags & 0x04000000)`. When stereo output is produced (`out_r != nullptr`), `nam_process_wake_chorus` must set `*flags = (*flags & ~0x00ff0000u) | 0x00020000u` so HeadRush's downstream graph accepts stereo from mono or stereo inputs.
- **8-Voice Multi-Tap & 4 Asymmetric LFOs:** Single shared `8192`-sample circular delay buffer with Hermite 4-point cubic interpolation and 8 non-uniform prime/golden base delays `{6.13, 8.27, 10.91, 13.73, 16.97, 20.53, 24.11, 27.97} ms` (`6..28 ms`). Four non-integer-ratio (`1.00x, 1.13x, 1.29x, 1.47x`) hybrid sine-triangle LFOs sweep `0.15..6.0 Hz` (`Rate`, `±0..3.5 ms` `Depth`), each driving a `+1 / -1` polarity pair panned across `[-1.0, +0.7, -0.4, +0.15, -0.15, +0.4, -0.7, +1.0]` with constant-power stereo panning.
- **Filtered Analog Flip-Flop Sub-Octave (`-1 oct`):** Parallel Schmitt zero-crossing flip-flop divider behind a `420 Hz` pre-LPF, `350 Hz` soft-resonant LPF (`Q=1.15`), `4 ms / 85 ms` envelope follower, `tanh` saturation, and `60 Hz HPF .. 800 Hz LPF` conditioning; blended by `Octave` (`0..1`) with `0.20x` injection into the chorus buffer.
- **BBD Conditioning & Mix Balance:** Chorus bus passes `100 Hz HPF -> 5.8 kHz 2nd-order LPF -> mild tanh warmth`; `Mix` sweeps equal-power Dry/Wet from `100% Dry` (`0%`) to `100% Wet` pure 8-voice vibrato/ensemble (`100%`) with 1-pole (`25 Hz`) parameter smoothing and a `64`-sample clickless engage ramp.

---

## 6. Live USB Configuration (`dsp_enhance.cfg`)

All DSP enhancement parameters hot-reload safely from `/media/az01-internal/Evil/dsp_enhance.cfg` (visible as `dsp_enhance.cfg` on the Gigboard USB drive) without reflashing:
- Parsed via `dsp_enhance_config.h` (`key = value` parser) on a background poll / reload hook and published via a lock-free atomic snapshot.
- Core user keys:
  - `reactive_load_mode = legacy | reactive | hybrid`
  - `reactive_load_preset = auto | v30 | greenback | open2x12 | thiele1x12`
  - `reactive_mix_stock`, `reactive_mix_custom`, `reactive_mix_nam`, `reactive_sweetener_mix`
  - `analog_bloom_mode = off | subtle | studio | lush`
  - `analog_harmonics`, `analog_sustain`, `analog_console` (`0.0..1.0`)
  - `poweramp_enable`, `cab_enable`, `ir_enable`, `cab_er_mix`, `ir_er_mix`, `cab_breakup`, etc.
