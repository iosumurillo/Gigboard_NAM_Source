# Real-Time DSP, NAM A2 Engine, Reactive Load & Analog Bloom

## 1. Hook Routing Overview (`patch/nam_hook.cpp`)

`libnam_hook.so` is compiled for ARMv7-A Cortex-A17 (`-march=armv7-a -mfpu=neon-vfpv4 -mfloat-abi=hard -O3 -ffast-math -DNAM_ENABLE_A2_FAST -DNAM_SAMPLE_FLOAT -static-libstdc++ -static-libgcc`) and exposes:

| Slot / Function | Target Stock Block | Role |
| :--- | :--- | :--- |
| `nam_process_gonk` | Anxiety OD (`v1`, optional `v2`) | NAM A2 inference (+ optional pedal RL), raised-cosine preset switching, Gain/Tone/Level mapping |
| `nam_process_amp` | `82 LEAD 800 Bright` + Custom Amps | Routes stock `amp_type 0..52` + Custom Amps `53..62` + power-amp / reactive-load / sag |
| `nam_process_cab` | Stock Cab block | Post-cab breakup, early reflections, all-pass phase/delay + **Global `AnalogBloomChannel`** |
| `nam_process_ir` | IR / IR (1024) block | Conservative coil/air enhance + **Global `AnalogBloomChannel`** |
| `nam_process_wake_chorus` | Additive `Wake Chorus` (`FX_ID 168`) | 8-voice quadrature chorus/vibrato + parallel flip-flop sub-octave (`dsp_wake_chorus.h`) |
| `nam_process_rockstar_chorus` | Additive `RockStar` (`FX_ID 169`) | 80s Tri-Stereo Chorus: 3 parallel L/C/R BBD lines (`dsp_rockstar_chorus.h`) |
| `nam_process_space_tape` | Additive `Space Tape` (`FX_ID 170`) | Multi-head stereo Tape Echo + hysteresis (`dsp_tape_echo.h`) |
| `nam_process_delay_2290` | Additive `2290 Dynamic` (`FX_ID 171`) | Dynamic stereo delay w/ polarity flip & ducking (`dsp_delay_2290.h`) |
| `nam_process_memory_bbd` | Additive `Memory BBD` (`FX_ID 172`) | Compander + 4th-order Butterworth BBD delay (`dsp_bbd_delay.h`) |
| `nam_process_hyper_luminal` | Additive `Hyper Luminal` (`FX_ID 173`) | Hybrid BUS / FET / SYM stereo compressor w/ pre-Output Blend (`dsp_hyper_luminal.h`) |
| `nam_process_studio_reverb_98` | Additive `BigSky MX` (`FX_ID 174`) | Dual Hybrid Reverb with trails (`dsp_reverbs_studio.h`) |
| `nam_process_studio_reverb_99` | Additive `MercuryX` (`FX_ID 175`) | Dynamic Mercury Reverb with trails (`dsp_reverbs_studio.h`) |
| `nam_process_studio_reverb_100` | Additive `Golden Verb` (`FX_ID 176`) | Vintage Triple Reverb with trails (`dsp_reverbs_studio.h`) |
| `nam_process_studio_reverb_101` | Additive `Ventris Dual` (`FX_ID 177`) | Dual Spillover Reverb with trails (`dsp_reverbs_studio.h`) |
| `nam_process_studio_reverb_102` | Additive `Blackhole` (`FX_ID 178`) | Blackhole Reverb with trails (`dsp_reverbs_studio.h`) |
| `nam_resolve_amp_ui_desc` / `_tag` | `trampoline_ui.bin` | Custom amp parameter labels/tags (`IDs 53..62`) |
| `nam_resolve_fx_ui_desc` | `trampoline_wake.bin` | Relabeled parameter descriptors (`relabel_ui_prop`) for all 11 custom FX (`IDs 168..178`) |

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

## 5. Studio Reverb Suite (`patch/dsp_reverbs_studio.h`)

A dedicated implementation for 5 high-fidelity studio reverbs, utilizing the `ReverbInstanceBase<FxT>` architecture.

### Architecture & Memory Layout
- **Base Class:** `ReverbInstanceBase<FxT>` manages the core reverb engine state.
- **Buffer Configuration:** Each instance allocates `kChunk = 1024` frames for dry, wet, and zero-input buffers.
- **Trails Processing:** When bypassed (`bypass == true`), the engine continues processing internal trails with zero input to prevent abrupt cutoff. When re-enabled, a `64`-frame dry-to-wet fade-in is applied to prevent clicks.
- **Instance Pool:** Managed via `InstancePool` with `4` slots per reverb type to support parallel chains or dual-stereo buses.
- **Prewarming:** `prewarm_reverb_pools()` is called at `48 kHz` to ensure immediate readiness upon activation.

### Supported Effects
1.  **BigSky MX (`FX_ID 174`, `ModFac 98`):** Dual Hybrid Reverb (`DualHybridReverbEffect`). Combines dense early reflections with long, lush tails for a modern, spacious sound.
2.  **MercuryX (`FX_ID 175`, `ModFac 99`):** Dynamic Mercury Reverb (`MercuryDynamicReverbEffect`). Features dynamic EQ and modulation depth that respond to input transients, offering a natural, evolving character.
3.  **Golden Verb (`FX_ID 176`, `ModFac 100`):** Vintage Triple Reverb (`VintageTripleReverbEffect`). Emulates classic plate and spring characteristics with a warm, metallic sheen and rich harmonic content.
4.  **Ventris Dual (`FX_ID 177`, `ModFac 101`):** Dual Spillover Reverb (`DualSpilloverReverbEffect`). Provides a wide, stereo image with distinct left/right decay profiles and smooth spatial blending.
5.  **Blackhole (`FX_ID 178`, `ModFac 102`):** Blackhole Reverb (`BlackholeReverbEffect`). A dark, cavernous reverb with deep low-end resonance and long, decaying tails suitable for atmospheric textures.

---

## 6. Custom Additive FX DSP Suite (`FX_ID 168..173`)

### Common FX Engine ABI & Stereo Safety
- **Bypass Polarity (`+0x26b`):** `0 = ACTIVE (ON)`, `non-zero = BYPASSED (OFF)` across Chorus, Tape Echo, Dyn Delay, BBD Delay, DynIII Comp, and Studio Reverb engines.
- **Trails Polarity (`+0x2be`):** `0 = ACTIVE (ON)`, `non-zero = BYPASSED (OFF)`. Controls whether internal trails continue processing when the effect is bypassed.
- **Alt Stereo Bus Routing:** Enabled only if `(*flags & 0x04000000)` is true AND `*(this_ + 0x2bf) != 0` AND `output[2]` and `output[3]` are valid.
- **Stereo Channel Advertisement (`*flags`):** Whenever true stereo output is generated (`out_r != nullptr`), set `*flags = (*flags & ~0x00ff0000u) | 0x00020000u` so downstream HeadRush graph nodes preserve both channels even from mono inputs.

### Pedal DSP Topologies
1. **Wake Chorus (`patch/dsp_wake_chorus.h`, `FX_ID 168`):**
   - Shared `8192`-sample Hermite cubic ring buffer, 8 prime/golden delays (`6..28 ms`), 4 non-integer-ratio (`1.00x, 1.13x, 1.29x, 1.47x`) hybrid sine-triangle LFOs driving `+1/-1` pairs panned across `[-1.0..+1.0]` with constant-power panning.
   - Parallel Schmitt zero-crossing flip-flop `-1 oct` divider (`420 Hz` pre-LPF, `350 Hz` `Q=1.15` LPF, `4/85 ms` envelope, `60..800 Hz` BPF), BBD coloring (`100 Hz HPF -> 5.8 kHz LPF -> mild tanh`), 1-pole (`25 Hz`) smoothing, and `64`-sample clickless engage fade.
2. **RockStar (`patch/dsp_rockstar_chorus.h`, `FX_ID 169`):**
   - 80s Dimension-D / Tri-Stereo Chorus: 3 parallel modulated L/C/R delay lines (`5..15 ms` base, `±3 ms` excursion) with center voice mixed `-3 dB` phase-inverted into L/R for mono-compatible widening.
   - 3 hybrid sine-triangle LFOs (`0.1..5.0 Hz`) locked `120°` (`2pi/3`) apart with `0.05 Hz` drift; pre/post BBD conditioning (`7 kHz` 2nd-order Butterworth anti-alias + `+6 dB @ 2 kHz` pre-emphasis -> `-6 dB @ 2 kHz` de-emphasis + `6.5 kHz` LPF), asymmetric `tanh` MN3007 clipping, `120 Hz` wet-only HPF, and 1st-order All-Pass stereo phase widening.
3. **Space Tape (`patch/dsp_tape_echo.h`, `FX_ID 170`):**
   - Multi-head stereo tape echo with Hermite cubic circular buffer, 3 heads (`1.0x / -0.4`, `1.5x / +0.4`, `2.0x / 0.0`), slow `0.6–1.5 Hz` Wow + drift, `6–12 Hz` Flutter, and low-passed Crinkle micro-impulses.
   - Feedback loop chain: `110 Hz` 1-pole HPF -> `Q = 0.85` `1.8–5.5 kHz` resonant head-bump LPF (Tape Age) -> asymmetric `tanh` hysteresis + `soft_limit` preventing harsh digital clipping up to `110%` feedback self-oscillation.
4. **2290 Dynamic (`patch/dsp_delay_2290.h`, `FX_ID 171`):**
   - Dual / Ping-Pong precision stereo digital delay with independent R/L subdivision ratio and `-1.0` Right-channel polarity inversion widening trick.
   - Quadrature sine pitch modulation (`0.2–3.0 Hz`), `90 Hz–6.5 kHz` feedback BPF, and dry-input Envelope Follower (`5 ms` attack, `80–400 ms` release) applying `0..-18 dB` dynamic ducking to repeats.
5. **Memory BBD (`patch/dsp_bbd_delay.h`, `FX_ID 172`):**
   - BBD analog delay featuring `2:1` / `1:2` compander (`50 ms` release), 4th-order cascaded Butterworth LPF (`2.2 kHz` DM-2 .. `3.5 kHz` DMM, `Q1=0.5412`, `Q2=1.3066`) + `+2.5 dB @ 400 Hz` warmth + `75 Hz` HPF, smoothed triangle LFO, and warm asymmetric saturation.
6. **Hyper Luminal (`patch/dsp_hyper_luminal.h`, `FX_ID 173`):**
   - Sidechain `20–200 Hz` 1st-order `SC_HPF` before envelope detection; 3 topologies:
     - `Mode 0 BUS` (SSL G-Bus Feed-Forward `10 ms` RMS, `2 dB` knee, `10–30 ms` attack, dual-RC Auto-Release).
     - `Mode 1 FET` (1176 Feed-Back Peak, `0.05–0.8 ms` attack, `50–800 ms` release, `ALL` British Mode asymmetric knee + even-harmonic `tanh` VCA saturation + `10 Hz` DC blocker).
     - `Mode 2 SYM` (70% RMS / 30% Peak, `8 dB` soft knee, `+1 dB @ 250 Hz` shelf + `12.5 kHz` LPF on compressed wet path only).
   - Coupled `Compression` (`0..-36 dB` + proportional Auto-Makeup Gain), macro `Time`, pre-Output `Blend` (`0%` = transparent clean boost), and smoothed `Output` (`-12..+18 dB`).

---

## 7. Live USB Configuration (`dsp_enhance.cfg`)

All DSP enhancement parameters hot-reload safely from `/media/az01-internal/Evil/dsp_enhance.cfg` (visible as `dsp_enhance.cfg` on the Gigboard USB drive) without reflashing:
- Parsed via `dsp_enhance_config.h` (`key = value` parser) on a background poll / reload hook and published via a lock-free atomic snapshot.
- Core user keys:
  - `reactive_load_mode = legacy | reactive | hybrid`
  - `reactive_load_preset = auto | v30 | greenback | open2x12 | thiele1x12`
  - `reactive_mix_stock`, `reactive_mix_custom`, `reactive_mix_nam`, `reactive_sweetener_mix`
  - `analog_bloom_mode = off | subtle | studio | lush`
  - `analog_harmonics`, `analog_sustain`, `analog_console` (`0.0..1.0`)
  - `poweramp_enable`, `cab_enable`, `ir_enable`, `cab_er_mix`, `ir_er_mix`, `cab_breakup`, etc.
  - `reverb_prewarm` (enable `prewarm_reverb_pools()` at startup)
  - `reverb_trails` (enable trails processing when bypassed)
