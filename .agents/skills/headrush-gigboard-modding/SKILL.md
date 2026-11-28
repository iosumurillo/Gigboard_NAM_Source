---
name: headrush-gigboard-modding
description: >-
  Complete architectural blueprint and engineering runbook for modding HeadRush
  Gigboard (HG02 / FW 2.7) Linux ARMv7-A firmware and creating new custom
  additive FX pedals & amps: FIT/XZ/ext4 pipeline, non-PIE Evil ELF vtable &
  26-site detour patching, LD_PRELOAD scoping, additive amps (53-62) and custom
  FX creation (8-voice Wake Chorus FX_ID 168 / ModFac 92, ProxyParam binding,
  stereo *flags & bypass ABI, dedicated PNG RCC slots, QML & .block presets),
  NAM A2 NEON inference, Reactive Load + Analog Bloom DSP, ASan/UBSan host DSP
  testing, SA_SIGINFO boot diagnostics, and Windows SFX repacking. Use whenever
  modifying, debugging, creating new effects for, verifying, or extending any
  part of the HeadRush Gigboard firmware mod.
---

# HeadRush Gigboard (HG02 / FW 2.7) Firmware & DSP Modding Skill

This skill captures the complete reverse-engineered architecture, DSP design, invariants, and build/verify/repack workflows of the HeadRush Gigboard NAM + Custom Amps + Reactive Load + Wake Chorus mod.

## Knowledge Map (Load On Demand)

Read only the reference file relevant to your current task:

1. **Firmware Container, Non-PIE ELF Patching, UI/RCC/QV4 & Crash Diagnostics**
   - Read [firmware-and-elf-architecture.md](./references/firmware-and-elf-architecture.md) when touching `core/*`, `patch/trampoline_*.S`, `patch/nam_preload.cpp`, QML/PNG assets, `evil.db`, or debugging boot/load crashes.
2. **Real-Time DSP, NAM A2 Engine, Reactive Load, Analog Bloom & Live USB Config**
   - Read [dsp-and-nam-architecture.md](./references/dsp-and-nam-architecture.md) when modifying `patch/nam_hook.cpp`, `patch/ReactiveLoadSimulator.*`, `patch/NamLoadCalibrator.*`, `patch/dsp_*.h`, custom amp models (`53..62`), or Wake Chorus DSP (`dsp_wake_chorus.h`).
3. **WSL ARM Build, Host Tests, Binary Verification & Windows SFX Repacking**
   - Read [build-verify-repack-runbook.md](./references/build-verify-repack-runbook.md) when compiling ARM blobs, building `gui-core-cli-wake-chorus`, running host/image checks, or building a release `.exe`.
4. **Creating New Custom Additive FX Pedals (End-to-End Playbook)**
   - Read [additive-fx-creation-playbook.md](./references/additive-fx-creation-playbook.md) whenever designing, wiring, skinning, debugging, or verifying a new custom additive FX pedal (`FX_ID >= 168`): ABI/bypass/`*flags` discovery, 26-site ELF dispatch, multi-tap/LFO/sub-octave DSP patterns, dedicated unused PNG RCC slots, QML mappings, presets, and the 4-tier verification gate.

## Non-Negotiable Architecture Invariants

Violating any of these causes silent bricks, infinite boot-splash loops, UI freezes, or audio glitches:

1. **Dual Audio-Engine `DSPRegistry` Isolation:**
   - `/usr/Evil/Evil` instantiates **two** separate `DSPRegistry` (`sl`) instances at startup. Any additive FX/module pointer stored in injected `.bss` **must be keyed per `sl`** (e.g., 4-entry `{owner_sl, mod_ptr}` table at `.bss+8..+39` in `patch/trampoline_wake.S`). A single global slot makes Engine 2 overwrite and `unref` (`0x512144`) Engine 1's live `DSPModule*`. All runtime `DSPModule` lookups (`0x3a5f30` activate, `0x3aaa68` preset apply, and detour #25 `0x3a653c` FX-slot assignment) must resolve through this per-`sl` table.
2. **Itanium ABI 36-Byte Virtual-Base Vtable Prefix:**
   - Cloned `DSPModule<T>` and `Engine` vtables passed to `0x512144` (`unref`/destroy) read `[vtable - 36]` (`vbase_offset`, word `[-9]`). Always copy all **36 negative bytes `[-9..-1]`** (8 zero words + RTTI `typeinfo*` at `-4`), never just `[-2..-1]` (8 bytes).
3. **Scope `LD_PRELOAD` Strictly to `/usr/Evil/Evil`:**
   - `core/launcher_script.c` injects `systemd-inhibit --what=handle-power-key env LD_PRELOAD=/usr/Evil/libnam_preload.so NAM_HOOK_SLOT_* /usr/Evil/Evil`. Exporting `LD_PRELOAD` or `NAM_HOOK_SLOT_*` shell-wide preloads into `systemd-inhibit` or child helpers and segfaults on Evil-only `.bss` addresses (`running_inside_evil()` guards against child inheritance too).
4. **Refuse-Rather-Than-Guess ELF Patching & Fixed-Size RCC Mutations:**
   - Every detour in `core/elf_patch.c` and QML/PNG replacement validates exact expected bytes first.
   - Embedded Qt RCC resources must obey exact payload lengths and invalidate precompiled QV4 bytecode (`qv4cdata` -> `qv4xdata` or unit path rename) so Qt reloads patched QML from RCC:
     - `ActiveStomp.qml` (`0x1852310`, `ACTIVE_STOMP_PATCH`): **dual-length invariant** — must preserve **both** `2735` B compressed AND `15288` B uncompressed (plus the top `Item { id: activeStomp\n\tfunction ampImg(s)` header) because its 4-byte BE `qUncompress()` length prefix at `0x185230c` is outside `ACTIVE_STOMP_PATCH`.
     - `BlockDetails.qml` (`0x1861fcd`, `BLOCK_DETAILS_QML_PATCH`): `4624` B total = 4-byte BE uncompressed length prefix + `4620` B zlib stream.
     - PNG assets: preserve exact byte size via ancillary `paDd` chunk before `IEND`.
5. **Real-Time Audio Callback Safety (`patch/nam_hook.cpp`):**
   - Zero heap allocations, zero blocking mutexes, zero file I/O on the DSP audio thread (`nam_process_*`). Background threads load NAM models and run `NamLoadCalibrator`; audio threads swap via lock-free atomics + raised-cosine crossfades and read `DspEnhanceConfig` via double-buffered atomic snapshots.
6. **Clean Working `.exe` Releases & Rollback Safety:**
   - Preserve backup branch `backup/pre-reactive-load` (`e0ff967`) and tag `backup-pre-reactive-load`.
   - Never commit `scratch/`, `firmware_rootfs/`, `build-wsl.zip`, or `.exe` binaries.
   - Always strip the PE32 Authenticode Security directory after swapping `Update.img` in a 7-Zip SFX `.exe`, then verify `7z t` and byte-exact `Update.img` SHA-256 extraction.
7. **Dedicated `ProxyParam` Vector & `[r4+120]` Slot Protection for Additive FX:**
   - Every additive FX registered via `0x55e38c` (`fxmap_insert`) and `0x55b8cc` (`fxdir_insert`) must use a dedicated zero-initialized 12-byte `std::vector<ProxyParam*>` in `.bss` (never reuse a template FX vector like `[sp+0x1f8]`), otherwise `0x55b8cc` pairs the new FX's proxies against subsequent FXs' parameter names and `/Engine/Patch/<FX>/*` falls back to 104-byte blank placeholder params in `0x4c6fa8`.
   - `stub_fxmap_add` must also save, zero, and restore `[r4+120][168]` (which holds `'Input'` in Evil's 171-slot internal array `0..170`) around calling `0x55e38c(..., fx_id=168)` so `0x55e4b0` does not `unref` `'Input'`.
   - **CRITICAL:** `ProxyParam` (`0x4d6c28`) stores Engine 1/2 endpoints in `[proxy+124][0..1]` (`0x55b8cc`) but forwards `getValue`/`setValue`/`isEnabled` through `[proxy+120]`, which initializes to `NULL`. `PatchEngine::selectActiveEngine` (`0x3d3a74`, called at boot `0x5c6480` and gapless rig switch `0x0bfcc0`) **must** invoke `0x578684` (`ProxyParam::selectActiveEngine` `0x4c69bc`) on `wake_proxy_vec` via detour #26 (`0x3d47b0` -> `stub_proxy_engine_switch`), otherwise controls remain blank/uneditable and `On` stays permanently bypassed.

## Standard End-to-End Flow

1. Edit DSP (`patch/*`) or ELF/pipeline code (`core/*`).
2. Validate DSP math & edge cases with the 6 host C++ tests (and ASan/UBSan on new DSP modules).
3. Rebuild ARM blobs in WSL via `scripts/build_blobs_native.sh` (or assemble single changed `.S` stubs directly and `touch` unchanged blobs to skip Docker rebuilds).
4. Rebuild `gui-core-cli-wake-chorus` via CMake and generate `scratch/Update_triple_crown_dev_test.img` (`--model gigboard --instances 4`).
5. Run `scratch/verify_patched_img.py` (7/7 checks) and `verify_wake_detours.py` (`26/26` detours including `0x3d47b0` proxy active-engine switch, 36-byte vtable prefixes, `wake_proxy_vec`/Input-guard, QML artwork decompression, dedicated `Other.png` KokoroSW artwork vs untouched stock `Chorus.png`, 8 preset seeders, and `e2fsck -fn`).
6. Repack `release/HeadRush gigboard Firmware Updater (NAM + Reactive Load + Wake Chorus).exe`, strip PE Authenticode, and verify `7z t` + round-trip `Update.img` SHA-256.
