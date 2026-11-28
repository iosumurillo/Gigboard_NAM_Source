---
name: headrush-gigboard-modding
description: >-
  Complete architectural blueprint and engineering runbook for modding HeadRush
  Gigboard (HG02 / FW 2.7) Linux ARMv7-A firmware: FIT/XZ/ext4 pipeline, non-PIE
  Evil ELF vtable/detour patching, LD_PRELOAD scoping, additive amps & FX
  (Mesa Triple Crown, Custom Amps 53-62, Wake Chorus FX_ID 168 / ModFac 92),
  NAM A2 NEON inference, Reactive Load + Analog Bloom DSP, QML/RCC/QV4 patching,
  SA_SIGINFO boot diagnostics, verification scripts, and Windows SFX repacking.
  Use whenever modifying, debugging, building, verifying, or extending any part
  of the HeadRush Gigboard firmware mod.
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

## Non-Negotiable Architecture Invariants

Violating any of these causes silent bricks, infinite boot-splash loops, UI freezes, or audio glitches:

1. **Dual Audio-Engine `DSPRegistry` Isolation:**
   - `/usr/Evil/Evil` instantiates **two** separate `DSPRegistry` (`sl`) instances at startup. Any additive FX/module pointer stored in injected `.bss` **must be keyed per `sl`** (e.g., 4-entry `{owner_sl, mod_ptr}` table in `patch/trampoline_wake.S`). A single global slot makes Engine 2 overwrite and `unref` (`0x512144`) Engine 1's live `DSPModule*`.
2. **Itanium ABI 36-Byte Virtual-Base Vtable Prefix:**
   - Cloned `DSPModule<T>` and `Engine` vtables passed to `0x512144` (`unref`/destroy) read `[vtable - 36]` (`vbase_offset`, word `[-9]`). Always copy all **36 negative bytes `[-9..-1]`** (8 zero words + RTTI `typeinfo*` at `-4`), never just `[-2..-1]` (8 bytes).
3. **Scope `LD_PRELOAD` Strictly to `/usr/Evil/Evil`:**
   - `core/launcher_script.c` injects `systemd-inhibit --what=handle-power-key env LD_PRELOAD=/usr/Evil/libnam_preload.so NAM_HOOK_SLOT_* /usr/Evil/Evil`. Exporting `LD_PRELOAD` or `NAM_HOOK_SLOT_*` shell-wide preloads into `systemd-inhibit` or child helpers and segfaults on Evil-only `.bss` addresses (`running_inside_evil()` guards against child inheritance too).
4. **Refuse-Rather-Than-Guess ELF Patching & Fixed-Size RCC Mutations:**
   - Every detour in `core/elf_patch.c` and QML/PNG replacement validates exact expected bytes first.
   - Embedded Qt RCC resources (`ActiveStomp.qml`, `GlobalSettings.qml`, Dev QMLs, PNGs) **must preserve exact compressed byte length** (`zlib` comment salt or PNG ancillary `paDd` chunk), and precompiled QV4 bytecode must be invalidated (`qv4cdata` -> `qv4xdata` or unit path rename) so Qt reloads the patched QML from RCC.
5. **Real-Time Audio Callback Safety (`patch/nam_hook.cpp`):**
   - Zero heap allocations, zero blocking mutexes, zero file I/O on the DSP audio thread (`nam_process_*`). Background threads load NAM models and run `NamLoadCalibrator`; audio threads swap via lock-free atomics + raised-cosine crossfades and read `DspEnhanceConfig` via double-buffered atomic snapshots.
6. **Clean Working `.exe` Releases & Rollback Safety:**
   - Preserve backup branch `backup/pre-reactive-load` (`e0ff967`) and tag `backup-pre-reactive-load`.
   - Never commit `scratch/`, `firmware_rootfs/`, `build-wsl.zip`, or `.exe` binaries.
   - Always strip the PE32 Authenticode Security directory after swapping `Update.img` in a 7-Zip SFX `.exe`, then verify `7z t` and byte-exact `Update.img` SHA-256 extraction.

## Standard End-to-End Flow

1. Edit DSP (`patch/*`) or ELF/pipeline code (`core/*`).
2. Validate DSP math & edge cases with the 6 host C++ tests (and ASan/UBSan on new DSP modules).
3. Rebuild ARM blobs in WSL via `scripts/build_blobs_native.sh` (using Bootlin `/opt/toolchain/bin`).
4. Rebuild `gui-core-cli-wake-chorus` via CMake and generate `scratch/Update_triple_crown_dev_test.img`.
5. Run `scratch/verify_patched_img.py` (7/7 checks) and `verify_wake_detours.py` (24/24 detours + 36-byte vtable prefix).
6. Repack `release/HeadRush gigboard Firmware Updater (NAM + Reactive Load + Wake Chorus).exe`, strip PE Authenticode, and verify `7z t` + round-trip `Update.img` SHA-256.
