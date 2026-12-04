---
name: headrush-gigboard-modding
description: >-
  Complete architectural blueprint and engineering runbook for modding HeadRush
  Gigboard (HG02 / FW 2.7) Linux ARMv7-A firmware and creating new custom
  additive FX pedals & amps: FIT/XZ/ext4 pipeline, non-PIE Evil ELF vtable &
  30-site detour patching, lazy .bss vtable cloning, OOB-safe ParamGroup slot
  aliasing & PatchEngine attach hooks, LD_PRELOAD scoping, additive amps (53-62) and 11-pedal custom FX
  suite (FX_ID 168..178 / ModFac 92..102: Wake Chorus, RockStar, Space Tape, 2290 Dynamic, Memory BBD,
  Hyper Luminal + 5 Studio Reverbs: BigSky MX, MercuryX, Golden Verb, Ventris Dual, Blackhole),
  NAM A2 NEON inference, Reactive Load + Analog Bloom DSP, ASan/UBSan host DSP
  testing, SA_SIGINFO boot diagnostics, and Windows SFX repacking. Use whenever
  modifying, debugging, creating new effects for, verifying, or extending any
  part of the HeadRush Gigboard firmware mod.
---

# HeadRush Gigboard (HG02 / FW 2.7) Firmware & DSP Modding Skill

This skill captures the complete reverse-engineered architecture, DSP design, invariants, and build/verify/repack workflows of the HeadRush Gigboard NAM + Custom Amps + Reactive Load + 11-Pedal Custom FX Suite mod.

## Knowledge Map (Load On Demand)

Read only the reference file relevant to your current task:

1. **Firmware Container, Non-PIE ELF Patching, UI/RCC/QV4 & Crash Diagnostics**
   - Read [firmware-and-elf-architecture.md](./references/firmware-and-elf-architecture.md) when touching `core/*`, `patch/trampoline_*.S`, `patch/nam_preload.cpp`, QML/PNG assets, `evil.db`, or debugging boot/load crashes.
2. **Real-Time DSP, NAM A2 Engine, Reactive Load, Analog Bloom & Live USB Config**
   - Read [dsp-and-nam-architecture.md](./references/dsp-and-nam-architecture.md) when modifying `patch/nam_hook.cpp`, `patch/ReactiveLoadSimulator.*`, `patch/NamLoadCalibrator.*`, `patch/dsp_*.h`, custom amp models (`53..62`), or custom FX DSP (`dsp_wake_chorus.h`, `dsp_rockstar_chorus.h`, `dsp_tape_echo.h`, `dsp_delay_2290.h`, `dsp_bbd_delay.h`, `dsp_hyper_luminal.h`, `dsp_bigsky_mx.h`, `dsp_mercuryx.h`, `dsp_golden_verb.h`, `dsp_ventris_dual.h`, `dsp_blackhole.h`).
3. **WSL ARM Build, Host Tests, Binary Verification & Windows SFX Repacking**
   - Read [build-verify-repack-runbook.md](./references/build-verify-repack-runbook.md) when compiling ARM blobs, building `gui-core-cli-wake-chorus`, running host/image checks, or building a release `.exe`.
4. **Creating New Custom Additive FX Pedals (End-to-End Playbook)**
   - Read [additive-fx-creation-playbook.md](./references/additive-fx-creation-playbook.md) whenever designing, wiring, skinning, debugging, or verifying a new custom additive FX pedal (`FX_ID >= 168`): ABI/bypass/`*flags` discovery, 30-site multi-category ELF dispatch, lazy `.bss` vtable cloning, OOB-safe `r7=168` slot aliasing, `PatchEngine` attach/flag detours (`0x3d26cc`, `0x3d2720`), multi-tap/LFO/delay/compressor DSP patterns, dedicated unused PNG RCC slots, QML mappings, presets, and the 4-tier verification gate.
5. **100% FW 2.7 -> 2.8 Evolution Blueprint (Complete Stock FX_ID 0..167 Catalog, AmpUiSlot Renaming, Additive Amps 63+, System UI / GlobalSettings / CPU Meter / Version Splash, Exact Code Cave Budget ~2,500 B Free & NUM_FX<=93 Ceiling, MIDI/Looper/Audio/HW Platform Subsystems)**
   - Read [fw-2.8-complete-blueprint.md](./references/fw-2.8-complete-blueprint.md) for the definitive roadmap to evolve the entire stock firmware catalog, UI subsystems, and platform layers into FW 2.8.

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
6. **Clean Versioned `.exe` Releases & Rollback Safety (NEVER Overwrite History):**
   - Preserve backup branch `backup/pre-reactive-load` (`e0ff967`) and tag `backup-pre-reactive-load`.
   - Never commit `scratch/`, `firmware_rootfs/`, `build-wsl.zip`, or `.exe` binaries (and keep `release/RELEASES.json` + `release/HISTORY.md` out of git commits).
   - **STRICT NO-OVERWRITE RULE:** **NEVER overwrite an existing firmware `.exe` in `release/`.** Always generate versioned installers via `python tools/repack_release_exe.py --notes "..."` (auto-bumping semantic version `vX.Y.Z`, embedding `YYYYMMDD-<git_sha>`, appending `_r2`/`_r3` on filename collision, stripping PE32 Authenticode, verifying `7z t` + byte-exact `Update.img` SHA-256, and logging to `release/RELEASES.json` + `release/HISTORY.md`).
7. **Dedicated `ProxyParam` Vector, OOB-Safe `r7=168` Aliasing & Lazy `.bss` Vtable Cloning:**
   - Every additive FX registered via `0x55e38c` (`fxmap_insert`) and `0x55b8cc` (`fxdir_insert`) must use its own dedicated zero-initialized 12-byte `std::vector<ProxyParam*>` in `.bss` (at `.bss + 56*k + 40`, never reusing a template FX vector like `[sp+0x1f8]`), otherwise `0x55b8cc` pairs the new FX's proxies against subsequent FXs' parameter names and `/Engine/Patch/<FX>/*` falls back to 104-byte blank placeholder params in `0x4c6fa8`.
   - **OOB-Safe `[r4+120]` Slot Guard & `PatchEngine` Attach Detours (`0x3d26cc`, `0x3d2720`):** Evil's internal `ParamGroup*` vector `[r4+120]` only has **171** slots (`0..170`: `0..166` stock FX, `167=FX-Loop`, `168=Input`, `169=Output`, `170=Rig`). Passing `fx_id >= 171` directly to `0x55e38c` corrupts the heap out of bounds, and reading `m_paramGroups[fx_id]` at runtime (`0x3d26cc`) returns `'Input'`/`'Output'` for `168/169`, `'Rig'` for `170`, and OOB heap garbage for `>=171` while `0x3d2720` writes `m_groupAttached[fx_id]` (`[r4+0x994+fx_id]`) OOB past `167`. `stub_fxmap_add` must pass `r7 = 168` for **every** custom FX (`>= 168`), saving `[r4+120][168]` (`'Input'`), zeroing it so `0x55e4b0` does not `unref` `'Input'`, storing the returned `ParamGroup*` at `.bss + 56*k + 52` (`+44` from block slot base), and restoring `'Input'`. Additionally, detour `#29` (`0x3d26cc` -> `+0x144` `stub_pg_attach_load`) MUST return `.bss`-saved `ParamGroup*` and detour `#30` (`0x3d2720` -> `+0x148` `stub_pg_attached_flag`) MUST skip the OOB `strb` for `168..178`.
   - **Lazy `.bss` Vtable Self-Cloning (Cave Budget):** Because Evil's remaining inter-segment R+E code cave (`0x2fedcf4..0x2feeaf8`) only has `~3300 B` free, all `12` cloned vtables (`1752 B` = `6 x 292 B`) live in `.bss` (`2088 B` total `.bss`: `336 B` FX slots + `1752 B` vtables) and are lazily copied at runtime by `clone_vtable_if_zero` (preserving the 36-byte Itanium prefix `[-9..-1]`), keeping `trampoline_wake.bin` at `3288 B` (`12 B` headroom).
   - **CRITICAL:** `ProxyParam` (`0x4d6c28`) stores Engine 1/2 endpoints in `[proxy+124][0..1]` (`0x55b8cc`) but forwards `getValue`/`setValue`/`isEnabled` through `[proxy+120]`, which initializes to `NULL`. `PatchEngine::selectActiveEngine` (`0x3d3a74`, called at boot `0x5c6480` and gapless rig switch `0x0bfcc0`) **must** invoke `0x578684` (`ProxyParam::selectActiveEngine` `0x4c69bc`) across all 11 custom `proxy_vec` instances via detour #26 (`0x3d47b0` -> `stub_proxy_engine_switch`), otherwise controls remain blank/uneditable and `On` stays permanently bypassed.
8. **ARM Trampoline Register Preservation, 8-Byte AAPCS Alignment & `.bss` Pool Hygiene:**
   - In `stub_dspreg_loop1` (`0x5d8cc4`), `r7` is Evil's live stock `DSPModule*` pointer (`0x5d8cb0: str r4, [r7]`). Never clobber `r7` (or `r4..r6, r8..r11`) on stock iterations — use only caller-saved `r0, r1, r2, r3, ip` (dead after `0x5d8cc0: bl 512144`), and ensure `idx == 0` shares the exact `ldrb r3, [r0, r2]; add r3, ip, r3, lsl #2` path as `idx >= 1`.
   - Keep `sp` 8-byte aligned across every external C++ `bl`/`blx` call (always `push` an even register count like `{r0, r3}`, never `{r0}`).
   - Any `static InstancePool<T, N>` holding large delay ring buffers (`>= 64 KB`) **must** give `T` a user-defined non-`constexpr` default constructor (e.g. `T() { reset(); }`) and right-size `N` (`4` for large delays) so GCC places the buffers in `.bss` (`NOBITS`, 0 B on disk, demand-paged in RAM) instead of `.data` (`PROGBITS`, which bloated `libnam_hook.so` from `3.3 MB` to `45 MB`). Always confirm `readelf -S blobs/libnam_hook.so` shows `.data < 2 MB` and total `.so < 5 MB`.
9. **Persist Verified Fixes Into Permanent Skills:**
   - Whenever a hardware boot, audio, or UI fix is confirmed working, immediately add its root cause, symptom, and verified guard to `headrush-gigboard-modding` and `embedded-audio-re-engineering` so it never regresses.

## Standard End-to-End Flow

1. Edit DSP (`patch/*`) or ELF/pipeline code (`core/*`).
2. Validate DSP math & edge cases with the host C++ tests (`ASan/UBSan` clean across `44.1 / 48 / 96 kHz` on `test_delays_host`, `test_hyper_luminal_host`, and amp/cab tests).
3. Rebuild ARM blobs in WSL via `scripts/rebuild_blobs_wsl.sh` / `scripts/build_blobs_native.sh` (or assemble single changed `.S` stubs directly and `touch` unchanged blobs to skip Docker rebuilds).
4. Rebuild `gui-core-cli-wake-chorus` via CMake (`build-wake-chorus`) and generate `scratch/Update_triple_crown_dev_test.img` (`--model gigboard --instances 4`).
5. Run `scratch/verify_patched_img.py` (7/7 checks) and `verify_wake_detours.py` (`30/30` detours including `0x3a653c`, `0x3d47b0`, Delay `0x05a194`, Eq/Dyn `0x059e7c`, `3x 0xa8` `kBoundsPatches`, OOB-safe `r7=168` guard, `12` cloned vtables, QML dual-length decompression for all 11 FX `.replace(...)` rules, 7 UI category menu push sites (`CustomIR 0x059c14`, `Distortion 0x059d88`, `Eq/Dynamics 0x059e7c`, `Modulation 0x05a048`, `Reverb/Delay 0x05a194`, `Expression 0x05a274`, `Unreleased 0x05a2b8`), `ext4` PNG injection (`/usr/Evil/<Name>.png`) alongside Qt RCC PNG slots, `evil.db` SQLite / `.block` JSON schema, `Cortex-A17` (RK3288) hardware specs, `40` preset seeders, `7` launcher env slots, and `e2fsck -fn`).
6. Repack a **new versioned** SFX `.exe` (never overwriting prior installers) via `python tools/repack_release_exe.py --notes "<summary>"`, verifying `7z t`, round-trip `Update.img` SHA-256, `release/RELEASES.json`, and `release/HISTORY.md`.
