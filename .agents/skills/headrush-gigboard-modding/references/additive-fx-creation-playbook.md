# Playbook: Creating Custom Additive FX Pedals (`FX_ID >= 168`)

This runbook captures the verified end-to-end architecture and engineering workflow for adding **multiple standalone FX pedals across categories** (preserving all 168 stock FX `0..167`) to HeadRush Gigboard 2.7 (`Evil`), proven across **6 custom pedals**:
- **Modulation (`0x05a048`):** `Wake Chorus` (`168 / 92`), `RockStar` (`169 / 93`)
- **Delay (`0x05a194`):** `Space Tape` (`170 / 94`), `2290 Dynamic` (`171 / 95`), `Memory BBD` (`172 / 96`)
- **Eq/Dynamics (`0x059e7c`):** `Hyper Luminal` (`173 / 97`)

---

## 1. Template Selection & Binary ABI Discovery

Pick a stock FX template whose category, QML editor, and parameter count match your target effect, then verify its vtable addresses, `slot[19]`, `Engine::process` (`slot[8]`), and parameter name table in `scratch/Evil_gigboard`:

| Template FX (ID) | Category (`fx_cat`) | `DSPModule` vt / `slot[19]` | `Engine` vt / `slot[8]` | Param Table VA | Cat Menu Site |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `Chorus (71)` | Modulation (`7`) | `0x017de434` / `0x289de8` | `0x017eba54` / `0x2df3c0` | `0x0312cf40` | `0x05a048` |
| `Tape Echo (97)` | Delay (`11`) | `0x017df634` / `0x294fd0` | `0x017eebec` / `0x2e9558` | `0x0312d578` | `0x05a194` |
| `Dyn Delay (105)` | Delay (`15`) | `0x017df364` / `0x292b48` | `0x017eeaf0` / `0x2e5800` | `0x0312cc2c` | `0x05a194` |
| `BBD Delay (103)` | Delay (`11`) | `0x017df124` / `0x2932e8` | `0x017ee9f0` / `0x2e6438` | `0x0312cc00` | `0x05a194` |
| `DynIII Comp (13)` | Eq/Dyn (`8`) | `0x017df2d4` / `0x297530` | `0x017eea70` / `0x2eca60` | `0x0312d038` | `0x059e7c` |

1. **`DSPModule<T>::slot[19]`**: Confirms Engine `operator new` size, `Engine` vtable, `DSPModule<T>` vtable, and param offsets bound on `Engine*` (e.g. `+0x31c` sample rate Hz for Chorus; always inspect each template's param binding offsets before coding).
2. **`Engine::registerParams` (vtable `[19]`) & `Engine::setSampleRate` (vtable `[20]`)**: Confirms exact scaling/unit conversions and property names (`relabel_ui_prop`) between UI controls, `ParamTree`, and `Engine` fields.
3. **`Engine::process` (vtable `[8]`) — CRITICAL ABI CONTRACT:**
   - **8-argument signature:** `(void* this_, uint32_t param2, float** input, uint32_t numChannels, float** output, int32_t numFrames, uint32_t* flags, void* ctx)`.
   - **Bypass polarity (`+0x26b`, `u8`):** `0 = ACTIVE (ON)`, `non-zero = BYPASSED (OFF)`. *(Never invert this — inverted polarity runs the effect only when bypassed and leaves ON dry!)*
   - **Alt/trails output bus (`+0x2bf`, `u8`):** If `flags && (*flags & 0x04000000u) && *(this_ + 0x2bfu) && output[2] && output[3]`, write to `output + 2`.
   - **Stereo output channel-count advertisement (`*flags`):** When producing true stereo `output[0..1]` (especially from mono `numChannels == 1` inputs), update bits `16..23`:
     ```cpp
     if (out_r && flags)
       *flags = (*flags & ~0x00ff0000u) | 0x00020000u;
     ```
     Otherwise downstream blocks/mixer treat `output` as mono and collapse or drop the right channel.

---

## 2. Non-PIE ELF Injection (`30` Detours + `3` Bounds Patches, Lazy `.bss` Vtables)

Follow the scalable multi-FX pattern in `patch/trampoline_wake.S` and `nam_elf_patch_wake_chorus()` (`core/elf_patch.c`):

### A. Code Cave Budget, Lazy `.bss` Vtable Cloning & `2088`-Byte `.bss` Layout
1. **Why Vtables Moved to `.bss`:** Evil's remaining R+E code cave (`0x2fedcf4..0x2feeaf8`, `~3300` B free after prior stubs) cannot hold 12 static cloned vtables (`1752` B) + dispatch code. Place all cloned vtables in `.bss` (`6 x 292 B` = `1752` B after `336` B FX control blocks = `2088` B total) and populate them lazily in `clone_vtable_if_zero` using byte-indexed lookup tables (`trampoline_wake.bin` = `3288` B <= `3300` B).
2. **36-Byte Itanium ABI Vtable Prefix (`kVtPrefixBytes = 36`):**
   - `0x512144` (`unref`) reads `[vtable - 36]` (`vbase_offset`). Always copy all `9` prefix words `[-9..-1]` (`8` zero words + RTTI `typeinfo*` at `-4`) plus positive slots (`38` total words for `DSPModule<T>`, `35` for `Engine`) inside `clone_vtable_if_zero`.
3. **`56`-Byte `.bss` Block per FX (`k = 0..5`, `336` B Total):**
   - `+0..+3`: `proc_slot` (`NAM_HOOK_SLOT_<FX>_ADDR`; note FX 0 `+4..+7` holds shared `ui_slot`)
   - `+8..+39`: `4`-entry `{ uint32_t owner_sl; uint32_t dspmod_ptr; }` isolation table (`Evil` creates **2** `DSPRegistry` instances at boot — single globals overwrite and `unref` Engine 1!)
   - `+40..+51`: **dedicated** 12-byte zero-initialized `std::vector<ProxyParam*>` (`proxy_vec`)
   - `+52..+55`: `ParamGroup*` pointer slot (`+44` from table base)

### B. Required Dispatch & Binding Hooks
- **Factory & Dual-`DSPRegistry`:** `ModFac_construct` (`0x1e88ac`) allocates the template `DSPModule` + lazily clones & installs `dsp_vt`; `DSPRegistry` loop 1 (`0x5d8cc4`) scans `loop1_mf_w_off` across all 6 custom ModFac blocks keying `[r7]` by `sl`; `DSPRegistry` loop 2 (`0x5d8fb8`) inserts every custom FX name into Type (`sp+84`) & Action (`sp+88`) sets and adds the custom FX count (`6`) to `r9` (`NoAction` index).
- **Menus & Lists:** Category vectors (`0x5a048` Modulation, `0x05a194` Delay, `0x059e7c` Eq/Dynamics), `g_all_fx_names` (`0x5e8884`), `name_tbl1` (`0x7a0dc`, `0xa0cb4`), `tag_tbl` (`0x3b44e0`, `0x3b4abc`), `unk_8d28`/`unk_9418` (`0x3b69d8`, `0x3b69f8`, `0x3c2314`, `0x3c2334`).
- **ParamTree Proxy Bridge & OOB-Safe `r7=168` Aliasing (`0x5bd9ec`, `0x5c354c`, `0x3d26cc`, `0x3d2720`):**
  - `[r4+120]` only has `171` slots (`0..170`). In `stub_fxmap_add`, **every** custom FX `>= 168` must pass `r7 = 168` (`[sp+4]`), saving `[r4 + 120][168]` (`'Input'`) in `r6`, zeroing it so `0x55e4b0` doesn't `unref` `'Input'`, passing its dedicated `.bss` `proxy_vec` in `r2`, storing its `ParamGroup*` at `.bss+56*idx+52`, and restoring `'Input'`. Pass each FX's `proxy_vec` and template param table (`fx_cat_bss_tbl`) to `0x55b8cc` (`fxdir_insert`).
  - **Runtime Attach & Flag Guards:** Hook `PatchEngine` `m_paramGroups[fx_id]` read at `0x3d26cc` (detour `#29` -> `+0x144` `stub_pg_attach_load`) to return each custom FX's `.bss` `ParamGroup*`, and hook `0x3d2720` (detour `#30` -> `+0x148` `stub_pg_attached_flag`) to skip the OOB `strb` into `m_groupAttached[168..173]`. Without these, `170` (`Space Tape`) hits `'Rig'` by accident while `168`/`169` hit `'Input'`/`'Output'` and `171+` read OOB heap garbage on parameter-edit entry (`pc=0x4f88ac` / `pc=0x6e678`).
- **Active-Engine Proxy Binding (`0x3d47b0` -> `0x578684` -> `0x4c69bc`):**
  - Hook `PatchEngine::selectActiveEngine` epilogue (`0x3d47b0`) so all 6 custom `proxy_vec`s switch `[proxy+120]` at boot (`0x5c6480`) and gapless rig switches (`0x0bfcc0`). Without this, `On` stays permanently bypassed and all controls show blank/uneditable values.
- **UI, QML & Flag Tables + Bounds:** `ui_desc_tbl` (`0x3ec9c4`, `0x3ed6ec` -> `nam_resolve_fx_ui_desc` with `relabel_ui_prop`), `qml_tbl` (`0x3eca0c`, `0x3ed734`), `flag_tbl` (`0x3ee7e4`, `0x3ef764`), plus `kBoundsPatches` (`0x3ed6c8`, `0x3ee718`, `0x3ef698`: `0xa2 -> 0xa2 + count`, e.g. `0xa8` for 6 FX).
- **Runtime `DSPModule` Lookups:** `0x3a5f30` (activate), `0x3aaa68` (preset apply), `0x3abd84` (cleanup), and `0x3a653c` (FX slot assign — prevents `[r4 + 0x154 + (id-1)*4]` OOB `SIGSEGV`).

### C. Hardware Symptom -> Root-Cause Matrix

| Observed Hardware Symptom | Root Cause | Exact Fix |
| :--- | :--- | :--- |
| Infinite boot-splash loop | `LD_PRELOAD` inherited by `systemd-inhibit`, missing 36B vtable prefix, or `NoAction` index `r9` wrong | Scope `env LD_PRELOAD=...` to `Evil` + `running_inside_evil()`, copy `[-9..-1]`, advance `r9` by custom FX count |
| Boot crash / heap corruption for `FX_ID >= 171` | `[r4+120]` `ParamGroup*` vector only has 171 slots (`0..170`) | Alias every custom FX `>= 168` through `r7 = 168` in `stub_fxmap_add` with `'Input'` save/zero/restore |
| `REFUSING: cave too small` when adding `>= 4` pedals | Static cloned vtables exhaust `~3300 B` R+E cave slack | Move cloned vtables to `.bss` with lazy `clone_vtable_if_zero` + byte-offset tables |
| UI resets to empty preset on FX selection | Single `dspmod_ptr` shared across dual `DSPRegistry` instances (`Engine 2` frees `Engine 1`), or OOB at `0x3a653c` | 4-entry `{owner_sl, mod_ptr}` table per FX + detour `#25` at `0x3a653c` |
| Controls blank, uneditable, `On` locked off | Shared `[sp+0x1f8]` `ProxyParam` vector mispairing names, `'Input'` clobbered, or `[proxy+120] == NULL` | Dedicated `.bss` `proxy_vec` per FX + `'Input'` guard + `selectActiveEngine` detour `#26` at `0x3d47b0` |
| Pedal runs only when bypassed (ON = dry) | Inverted `+0x26b` check (`== 0` instead of `!= 0`) | `bypassed = (*(self + 0x26b) != 0)` |
| Effect collapses to mono or ignores mono->stereo | Downstream graph sees `numChannels == 1` when `*flags` isn't updated | Set `*flags = (*flags & ~0x00ff0000u) | 0x00020000u` |
| Sub-octave / pitch sounds metallic/warbly | Non-pitch-synced fixed-window WOLA scatters continuous harmonics into splice sidebands | Use Schmitt flip-flop divider + envelope tracker + `350 Hz` resonant LPF |
| Instant boot-splash `SIGSEGV` after compacting `stub_dspreg_loop1` | `adr r7, ...` clobbers Evil's live `DSPModule*` array pointer (`0x5d8cb0: str r4, [r7]`) into R/O `.text`, or `idx == 0` skips `ldrb` table load | Use `r0` (dead after `bl 512144`) instead of `r7`, and place label `3:` before `ldrb r3, [r0, r2]` |
| Random `SIGBUS`/alignment crash when populating category menus | 4-byte misaligned `push {r0}` before calling C++ `std::string`/`std::vector` helpers | Push an even number of registers (`push {r0, r3}` / `pop {r0, r3}`) for 8-byte AAPCS alignment |
| `libnam_hook.so` explodes to `40+ MB` (`.data` bloat) & slow/failing `dlopen` | Aggregate-initialized `static InstancePool<Delay, 8>` with member defaults emits huge delay rings into `.data` (`PROGBITS`) | Add user-defined non-`constexpr` ctor (`T() { reset(); }`) + `N = 4` so rings live in `.bss` (`NOBITS`, `~3.3 MB` `.so`) |
| `FX_ID 170` opens parameters cleanly while `168/169` & `>=171` crash UI (`pc=0x6e678` or `pc=0x4f88ac` / `lr=0x3d2708`) | `PatchEngine` at `0x3d26cc` reads `m_paramGroups[168..173]` (`'Input'`, `'Output'`, `'Rig'`, OOB heap) and `0x3d2720` writes `m_groupAttached[fx_id]` OOB | Add detour `#29` (`0x3d26cc` -> `stub_pg_attach_load`) returning `.bss` `param_group_ptr` and detour `#30` (`0x3d2720` -> `stub_pg_attached_flag`) skipping OOB `strb` |

---

## 3. Real-Time DSP Authoring Standards (`patch/dsp_*.h`)

- **Audio-Thread Safety & `.bss` Pool Hygiene:** Zero heap allocation (`std::vector` forbidden in `process_block`), zero blocking locks, zero I/O; isolate state per `this_` using `InstancePool<T, N>`. Any DSP instance owning large delay rings (`>= 64 KB`) **must** declare a user-defined non-`constexpr` default constructor (`T() { reset(); }`) and right-size `N = 4` so buffers emit into `.bss` (`NOBITS`), never `.data`. Call `flush_denormals_to_zero()` and `sanitize_sample()`.
- **In-Place & Mono/Stereo Safety:** Signature `(const float* in_l, const float* in_r, float* out_l, float* out_r, ...)`; read `in0 = in_l[i]`, `in1 = stereo_in ? in_r[i] : in0` into locals before writing `out_l[i]`, `out_r[i]`.
- **Smooth Controls & Engage:** 1-pole exponential parameter smoothing (`~25 Hz` cutoff) + short (`~64` sample) linear fade from dry on bypass-to-active transition; equal-power `cos/sin` Dry/Wet law for `Mix` (`0%` dry -> `100%` wet/vibrato).
- **Proven Multi-Tap & Sub-Octave Building Blocks (`patch/dsp_wake_chorus.h`):**
  - *Multi-tap delay:* Single shared `8192`-sample circular ring buffer + 4-point Hermite cubic interpolation + non-uniform prime/golden base delays (`6..28 ms`).
  - *Swarm modulation:* `4` non-integer-ratio (`1.00x, 1.13x, 1.29x, 1.47x`) hybrid sine-triangle LFOs (`0.65 * sin + 0.35 * tri`) driving `+1 / -1` polarity pairs panned evenly with constant-power panning (`theta = (pan + 1) * pi/4`).
  - *Analog conditioning & sub-octave:* Chorus BBD bus (`100 Hz HPF -> 5.8 kHz LPF -> mild tanh`); analog flip-flop `-1 oct` (`420 Hz` pre-LPF -> Schmitt zero-crossing flip-flop with hysteresis -> `4/85 ms` envelope follower -> `350 Hz` `Q=1.15` resonant LPF -> `60..800 Hz` BPF).
- **Additional Verified Topologies:**
  - *Tri-Stereo Chorus (`dsp_rockstar_chorus.h`):* 3 parallel L/C/R modulated lines (`120°` phase-locked hybrid LFOs + `0.05 Hz` drift), center `-3 dB` phase-inverted in L/R, pre/post `7 kHz` / `±6 dB @ 2 kHz` / `6.5 kHz` BBD filters + asymmetric `tanh`, `120 Hz` wet HPF, 1st-order All-Pass stereo widening.
  - *Multi-Head Tape Echo (`dsp_tape_echo.h`):* Hermite ring buffer with 3 taps (`1.0x / -0.4`, `1.5x / +0.4`, `2.0x / 0.0`), Wow/Flutter/Crinkle time modulation, and feedback loop `110 Hz HPF -> Q=0.85 resonant LPF (1.8–5.5 kHz) -> asymmetric tanh + soft_limit` (`<= 110%` feedback).
  - *Dynamic Digital Delay (`dsp_delay_2290.h`):* Dual/Ping-Pong lines, independent R/L ratio, Right `-1.0` polarity inversion, `0.2–3.0 Hz` quadrature sine mod, `90 Hz–6.5 kHz` BPF feedback, and dry-input `5 ms / 80–400 ms` Envelope Follower (`0..-18 dB` ducking).
  - *Compander BBD Delay (`dsp_bbd_delay.h`):* `2:1 / 1:2` `50 ms` compander, 4th-order Butterworth LPF (`2.2–3.5 kHz`, `Q1=0.5412`, `Q2=1.3066`) + `+2.5 dB @ 400 Hz` + `75 Hz` HPF, smoothed triangle LFO, warm asymmetric saturation.
  - *Sidechain-HPF Multi-Topology Compressor (`dsp_hyper_luminal.h`):* `20–200 Hz` 1st-order `SC_HPF`; `Mode 0 BUS` (`10 ms` Feed-Forward RMS, `2 dB` knee, dual-RC Auto-Release); `Mode 1 FET` (Feed-Back Peak `0.05–0.8 ms` + `ALL` British asymmetric knee + even-harmonic `tanh` + `10 Hz` DC block); `Mode 2 SYM` (70/30 RMS/Peak `8 dB` soft knee + `+1 dB @ 250 Hz` + `12.5 kHz` LPF on compressed path only); coupled Auto-Makeup + pre-Output `Blend`.

---

## 4. Dedicated Pedal Artwork, QML Mapping & Presets

1. **Preserve Stock Artwork via Unused RCC Slots (`6` Verified Slots):**
   - Query `/Pages/ModuleEditors/img/` via `tools/build_user_pedals_png_patch.py`. Reuse unused/spare slots (`Other.png` `0x21a2904` / `69399 B` -> Wake Chorus, `Amp.png` `0x222faea` / `58873 B` -> RockStar, `Cab.png` `0x21df400` / `40592 B` -> Space Tape, `IR2.png` `0x1ca2003` / `31965 B` -> 2290 Dynamic, `IR (1024)2.png` `0x2292706` / `31965 B` -> Memory BBD, `Capo.png` `0x1fd8140` / `83722 B` -> Hyper Luminal) so stock FX PNGs remain byte-identical.
   - Normalize artwork to clean transparent rounded corners (4x supersampled anti-aliased rounded-rect alpha mask) -> `assets/pedals/<Slot>.png` -> run `python tools/build_user_pedals_png_patch.py` (`286x442` 8-bit palette PNG padded with `paDd` chunk).
2. **QML Name Mapping + QV4 Invalidation:**
   - Chain `.replace("<FX Name>", "<SlotName>")` in `ActiveStomp.qml` (`0x1852310`, **must match both `15288` B raw & `2735` B zlib** — use selective comment/whitespace stripping `idx >= 3` to make room for 6+ chained replacements) and `BlockDetails.qml` (`0x1861fcd`, `4624` B = 4B BE raw_len + `4620` B zlib). Keep QV4 invalidations intact.
3. **USB Block Presets (`core/launcher_script.c`):**
   - Seed idempotent `.block` JSON presets (`[ -f ... ] || printf ...`) under `/media/az01-internal/Evil/usb_mnt/Blocks/<UPPERCASE_FX_NAME>/` with `factoryPresetVersion: "1.0"`, uppercase type folder, and `IsOn: true` defaults (`40` presets across `AMP` + 6 custom FX).

---

## 5. Mandatory 4-Tier Verification Gate

Never release or flash without passing all four tiers:
1. **Tier 1 — Host C++ ASan/UBSan DSP Test (`g++ -std=c++17 -O2 -fsanitize=address,undefined`):** Test `44.1 / 48 / 96 kHz` for exact bypass passthrough, `Mix=0` / `Blend=0`, mono-in -> wide stereo difference RMS, DFT frequency/sub-octave/filter/SC_HPF response, bounded output, and bit-exact in-place (`out == in`) equivalence (`test_delays_host`, `test_hyper_luminal_host`, etc.).
2. **Tier 2 — ARMv7-A Cross-Compile:** Run `scripts/rebuild_blobs_wsl.sh` / `./scripts/build_blobs_native.sh`, verify `arm-buildroot-linux-gnueabihf-nm -D blobs/libnam_hook.so` exports every new hook symbol, confirm `readelf -S blobs/libnam_hook.so` keeps `.data < 2 MB` (`~3.3 MB` `.so`), inspect `stub_dspreg_loop1` disassembly so `r7` stays preserved, and verify `blobs/trampoline_wake.bin` fits within `<= 3300` B.
3. **Tier 3 — Firmware Build & Binary Integrity:** Build `gui-core-cli-wake-chorus`, generate `Update.img`, run `scratch/verify_patched_img.py` + `verify_wake_detours.py` (`30/30` detours including `0x3d26cc`/`0x3d2720`, `3x 0xa8` bounds, OOB-safe `r7=168` guard, `12` cloned vtables in `.bss`, QML dual-length decompression, `6` PNG byte matches + PIL decode + stock PNGs untouched, `40` preset seeders, `7` launcher slots, and `e2fsck -fn`).
4. **Tier 4 — Versioned Windows SFX Packaging (No Overwrite):** Run `python tools/repack_release_exe.py --notes "<summary>"` so a new semantic-versioned `.exe` (with stripped PE32 Authenticode) is created without overwriting prior releases, assert `7z t` `"Everything is Ok"`, verify extracted `Update.img` SHA-256 matches byte-for-byte, and log in `release/RELEASES.json` + `release/HISTORY.md`.
