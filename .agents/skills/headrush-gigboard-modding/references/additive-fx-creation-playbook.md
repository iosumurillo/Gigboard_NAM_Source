# Playbook: Creating Custom Additive FX Pedals (`FX_ID >= 168`)

This runbook captures the verified end-to-end architecture and engineering workflow for adding **new, standalone FX pedals** (preserving all 168 stock FX `0..167`) to HeadRush Gigboard 2.7 (`Evil`), proven with **Wake Chorus (`FX_ID 168`, `ModFac 92`)**.

---

## 1. Template Selection & Binary ABI Discovery

Pick a stock FX template whose category, QML editor, and knob count match your target effect (e.g., `Chorus`, `FX_ID 71`, `Modulation`, 4 knobs + Sync switch), then disassemble three functions in `scratch/Evil_gigboard` (`arm-buildroot-linux-gnueabihf-objdump -d`) before writing a single line of C++ or assembly:

1. **`DSPModule<T>::slot[19]`** (e.g. `0x289de8` for `Chorus`):
   - Engine `operator new` size (`mov r0, #888` for `ChorusEngine`), `Engine` vtable (`0x017eba54`), `DSPModule<T>` vtable (`0x017de434`).
   - Exact param binding offsets initialized on `Engine*` (`+0x31c` sample rate Hz, `+0x328` Rate Hz, `+0x334` Depth, `+0x348` Feedback/Octave, `+0x354` Mix, `+0x364` Sync).
2. **`Engine::registerParams` (vtable `[19]`) & `Engine::setSampleRate` (vtable `[20]`)**:
   - Scaling/unit conversions between UI controls, `ParamTree`, and `Engine` fields (e.g., `Rate` stores `0.1..10.0 Hz` in `+0x328` regardless of `Sync` On/Off).
3. **`Engine::process` (vtable `[8]`, `0x2df3c0` for `ChorusEngine`) — CRITICAL ABI CONTRACT:**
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

## 2. Non-PIE ELF Injection (`26` Detours + `3` Bounds Patches)

Follow the pattern in `patch/trampoline_wake.S` and `nam_elf_patch_wake_chorus()` (`core/elf_patch.c`):

### A. Code Cave, Cloned Vtables & `56`-Byte `.bss` Layout
1. **36-Byte Itanium ABI Vtable Prefix (`kVtPrefixBytes = 36`):**
   - `0x512144` (`unref`) reads `[vtable - 36]` (`vbase_offset`). Copy all `9` prefix words `[-9..-1]` (`8` zero words + RTTI `typeinfo*` at `-4`) for both cloned `DSPModule<T>` and `Engine` vtables.
2. **56-Byte `.bss` Block:**
   - `+0..+3`: `proc_slot` (`NAM_HOOK_SLOT_<FX>_ADDR`)
   - `+4..+7`: `ui_slot` (`NAM_HOOK_SLOT_<FX>_UI_DESC_ADDR`)
   - `+8..+39`: `4`-entry `{ uint32_t owner_sl; uint32_t dspmod_ptr; }` isolation table (`Evil` creates **2** `DSPRegistry` instances at boot — single globals overwrite and `unref` Engine 1!)
   - `+40..+51`: **dedicated** 12-byte zero-initialized `std::vector<ProxyParam*>` (`wake_proxy_vec`)
   - `+52..+55`: `ParamGroup*` pointer slot (`+44` from table base)

### B. Required Dispatch & Binding Hooks
- **Factory & Dual-`DSPRegistry`:** `ModFac_construct` (`0x1e88ac`) allocates 640-byte `DSPModule` + installs cloned vtable; `DSPRegistry` loop 1 (`0x5d8cc4`) executes an extra iteration keying `[r7]` by `sl`; `DSPRegistry` loop 2 (`0x5d8fb8`) inserts FX name into Type (`sp+84`) & Action (`sp+88`) sets and increments `r9` (`NoAction` index).
- **Menus & Lists:** Category vector (`0x5a048` Modulation / Drive / etc.), `g_all_fx_names` (`0x5e8884`), `name_tbl1` (`0x7a0dc`, `0xa0cb4`), `tag_tbl` (`0x3b44e0`, `0x3b4abc`), `unk_8d28`/`unk_9418` (`0x3b69d8`, `0x3b69f8`, `0x3c2314`, `0x3c2334`).
- **ParamTree Proxy Bridge & `'Input'` Guard (`0x5bd9ec`, `0x5c354c`):**
  - Save `[r4 + 120][168]` (`'Input'`) before calling `0x55e38c(..., fx_id=168)` with your dedicated `proxy_vec` in `r2`, zero it so `0x55e4b0` doesn't `unref` `'Input'`, store the new `ParamGroup*` at `.bss+52`, and restore `'Input'`. Pass the same dedicated `proxy_vec` to `0x55b8cc` (`fxdir_insert`).
- **Active-Engine Proxy Binding (`0x3d47b0` -> `0x578684` -> `0x4c69bc`):**
  - Hook `PatchEngine::selectActiveEngine` epilogue (`0x3d47b0`) so `wake_proxy_vec` switches its active `[proxy+120]` pointer at boot (`0x5c6480`) and gapless rig switches (`0x0bfcc0`). Without this, `On` stays permanently bypassed and all controls show blank/uneditable values.
- **UI, QML & Flag Tables + Bounds:** `ui_desc_tbl` (`0x3ec9c4`, `0x3ed6ec` -> `nam_resolve_fx_ui_desc` to customize slot labels like `Feedback -> Octave`), `qml_tbl` (`0x3eca0c`, `0x3ed734`), `flag_tbl` (`0x3ee7e4`, `0x3ef764`), plus `kBoundsPatches` (`0x3ed6c8`, `0x3ee718`, `0x3ef698`).
- **Runtime `DSPModule` Lookups:** `0x3a5f30` (activate), `0x3aaa68` (preset apply), `0x3abd84` (cleanup), and `0x3a653c` (FX slot assign — prevents `[r4 + 0x154 + (id-1)*4]` OOB `SIGSEGV`).

### C. Hardware Symptom -> Root-Cause Matrix

| Observed Hardware Symptom | Root Cause | Exact Fix |
| :--- | :--- | :--- |
| Infinite boot-splash loop | `LD_PRELOAD` inherited by `systemd-inhibit`, missing 36B vtable prefix, or `NoAction` index `r9` unincremented | Scope `env LD_PRELOAD=...` to `Evil` + `running_inside_evil()`, copy `[-9..-1]`, `add r9, r9, #1` |
| UI resets to empty preset on FX selection | Single `dspmod_ptr` shared across dual `DSPRegistry` instances (`Engine 2` frees `Engine 1`), or OOB at `0x3a653c` | 4-entry `{owner_sl, mod_ptr}` table + detour `#25` at `0x3a653c` |
| Controls blank, uneditable, `On` locked off | Shared `[sp+0x1f8]` `ProxyParam` vector mispairing names, `'Input'` clobbered at `[r4+120][168]`, or `[proxy+120] == NULL` | Dedicated `.bss` `proxy_vec` + `'Input'` guard + `selectActiveEngine` detour `#26` at `0x3d47b0` |
| Pedal runs only when bypassed (ON = dry) | Inverted `+0x26b` check (`== 0` instead of `!= 0`) | `bypassed = (*(self + 0x26b) != 0)` |
| Effect collapses to mono or ignores mono->stereo | Downstream graph sees `numChannels == 1` when `*flags` isn't updated | Set `*flags = (*flags & ~0x00ff0000u) | 0x00020000u` |
| Sub-octave / pitch sounds metallic/warbly | Non-pitch-synced fixed-window WOLA scatters continuous harmonics into splice sidebands | Use Schmitt flip-flop divider + envelope tracker + `350 Hz` resonant LPF |

---

## 3. Real-Time DSP Authoring Standards (`patch/dsp_*.h`)

- **Audio-Thread Safety:** Zero heap allocation (`std::vector` forbidden in `process_block`), zero blocking locks, zero I/O; isolate state per `this_` using `InstancePool<T, 8>`. Call `flush_denormals_to_zero()` and `sanitize_sample()`.
- **In-Place & Mono/Stereo Safety:** Signature `(const float* in_l, const float* in_r, float* out_l, float* out_r, ...)`; read `in0 = in_l[i]`, `in1 = stereo_in ? in_r[i] : in0` into locals before writing `out_l[i]`, `out_r[i]`.
- **Smooth Controls & Engage:** 1-pole exponential parameter smoothing (`~25 Hz` cutoff) + short (`~64` sample) linear fade from dry on bypass-to-active transition; equal-power `cos/sin` Dry/Wet law for `Mix` (`0%` dry -> `100%` wet/vibrato).
- **Proven Multi-Tap & Sub-Octave Building Blocks (`patch/dsp_wake_chorus.h`):**
  - *Multi-tap delay:* Single shared `8192`-sample circular ring buffer + 4-point Hermite cubic interpolation + non-uniform prime/golden base delays (`6..28 ms`).
  - *Swarm modulation:* `4` non-integer-ratio (`1.00x, 1.13x, 1.29x, 1.47x`) hybrid sine-triangle LFOs (`0.65 * sin + 0.35 * tri`) driving `+1 / -1` polarity pairs panned evenly with constant-power panning (`theta = (pan + 1) * pi/4`).
  - *Analog conditioning & sub-octave:* Chorus BBD bus (`100 Hz HPF -> 5.8 kHz LPF -> mild tanh`); analog flip-flop `-1 oct` (`420 Hz` pre-LPF -> Schmitt zero-crossing flip-flop with hysteresis -> `4/85 ms` envelope follower -> `350 Hz` `Q=1.15` resonant LPF -> `60..800 Hz` BPF).

---

## 4. Dedicated Pedal Artwork, QML Mapping & Presets

1. **Preserve Stock Artwork via Unused RCC Slots:**
   - Query `/Pages/ModuleEditors/img/` via `tools/build_user_pedals_png_patch.py`. Reuse an unused error-fallback/spare slot (e.g. `Other.png` @ `0x21a2904`, `69399` B) so stock `Chorus.png` (`0x1f6c70a`) remains byte-identical.
   - Normalize artwork to clean transparent rounded corners (4x supersampled anti-aliased rounded-rect alpha mask) -> `assets/pedals/<Slot>.png` -> run `python tools/build_user_pedals_png_patch.py` (`286x442` 8-bit palette PNG padded with `paDd` chunk).
2. **QML Name Mapping + QV4 Invalidation:**
   - Add `.replace("<FX Name>", "<SlotName>")` to `ActiveStomp.qml` (`0x1852310`, **must match both `15288` B raw & `2735` B zlib**) and `BlockDetails.qml` (`0x1861fcd`, `4624` B = 4B BE raw_len + `4620` B zlib). Keep QV4 invalidations intact.
3. **USB Block Presets (`core/launcher_script.c`):**
   - Seed idempotent `.block` JSON presets (`[ -f ... ] || printf ...`) under `/media/az01-internal/Evil/usb_mnt/Blocks/<UPPERCASE_FX_NAME>/` with `factoryPresetVersion: "1.0"`, uppercase type folder, and `IsOn: true` defaults where desired.

---

## 5. Mandatory 4-Tier Verification Gate

Never release or flash without passing all four tiers:
1. **Tier 1 — Host C++ ASan/UBSan DSP Test (`g++ -std=c++20 -O2 -fsanitize=address,undefined`):** Test `44.1 / 48 / 96 kHz` for exact bypass passthrough, `Mix=0` unity dry, mono-in -> wide stereo difference RMS, DFT fundamental/sub-octave/filter frequency response, bounded output (`<= 4.0`, zero NaN/Inf), and bit-exact in-place (`out == in`) equivalence.
2. **Tier 2 — ARMv7-A Cross-Compile:** Run `./scripts/build_blobs_native.sh` and confirm `arm-buildroot-linux-gnueabihf-nm -D blobs/libnam_hook.so` exports every new hook symbol.
3. **Tier 3 — Firmware Build & Binary Integrity:** Build `gui-core-cli`, generate `Update.img`, run `scratch/verify_patched_img.py` + `verify_<fx>_detours.py` (`26/26` detours, 36B vtable prefixes, `.bss` guards, QML dual-length decompression, PNG byte match + PIL decode + stock PNG untouched, presets, and `e2fsck -fn`).
4. **Tier 4 — Windows SFX Packaging:** Repack `.exe`, strip PE32 Authenticode directory, assert `7z t` `"Everything is Ok"`, and verify extracted `Update.img` SHA-256 matches byte-for-byte.
