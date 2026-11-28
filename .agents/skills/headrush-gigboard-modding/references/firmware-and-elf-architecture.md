# Firmware Container, Non-PIE ELF Architecture, UI/RCC & Crash Diagnostics

## 1. FIT Image, XZ Compression & Ext4 Pipeline (`core/`)

`core/patch_pipeline.c` executes an atomic, verified in-memory pipeline on stock `Update.img`:

1. **FIT Parsing (`core/fit_image.c`):** Parses FDT header (`fdt32`) on HG02 (`compatible=inmusic,hg02`, Gigboard). Extracts `//images/splash`, `//images/recoverysplash`, and `//images/rootfs` (`data` property), plus SHA-1 verification when repacked.
2. **Rootfs Decompression (`core/xz_codec.c`):** Stock rootfs is `xz` with CRC32 check (`xz -9e --check=crc32` semantics; 1 block on stock HG02). Decompresses to ~314 MB ext4 filesystem image.
3. **Ext4 Manipulation (`core/ext4_image.c`):** Uses `libext2fs` directly (no fragile mount loops) to read/write `/usr/Evil/Evil`, `/usr/Evil/Scripts/evil`, `/usr/Evil/libnam_hook.so`, `/usr/Evil/libnam_preload.so`, and `/usr/Evil/evil.db`, preserving ownership and executable permissions (`0755` / `0644`), followed by an ext4 self-consistency check.
4. **Round-trip Verification:** After recompressing rootfs and building the output FIT image (`Update.img`), `patch_pipeline.c` re-opens the packed image and verifies `/usr/Evil/Evil` byte-for-byte against the patched ELF buffer.

---

## 2. Non-PIE ARMv7-A `Evil` Binary Layout & Injection Points

`/usr/Evil/Evil` is a non-PIE ARMv7-A ELF executable (`ET_EXEC`, fixed `VADDR_BASE = 0x8000`, `PT_LOAD0` R+E, `PT_LOAD1` R+W + `.bss`).

### Code Cave & `.bss` Slot Allocation (`core/elf_patch.c`)
- Injects ARMv7-A stub code + cloned vtables into `PT_LOAD0` zero-filled trailing slack ("code cave") and expands `p_filesz`/`p_memsz` if needed while keeping segment alignment intact.
- Reserves fixed `.bss` words in `PT_LOAD1` passed to `/usr/Evil/Evil` via `env` in `/usr/Evil/Scripts/evil` (`core/launcher_script.c`):
  - `NAM_HOOK_SLOT_GONK_ADDR` -> `nam_process_gonk` (Anxiety OD v1 engine vtable slot 8)
  - `NAM_HOOK_SLOT_GONK_V2_ADDR` (optional `--v2`) -> `nam_process_gonk` (Anxiety OD V2 vtable slot 8)
  - `NAM_HOOK_SLOT_AMP_ADDR` -> `nam_process_amp` (`82 LEAD 800 Bright` slot 7)
  - `NAM_HOOK_SLOT_CAB_ADDR` -> `nam_process_cab` (Stock Cab engine slot 8)
  - `NAM_HOOK_SLOT_IR_ADDR` -> `nam_process_ir` (IR / IR 1024 engine slot 7)
  - `NAM_HOOK_SLOT_UI_DESC_ADDR` -> `nam_resolve_amp_ui_desc` (`trampoline_ui.bin`)
  - `NAM_HOOK_SLOT_UI_TAG_ADDR` -> `nam_resolve_amp_ui_tag` (`trampoline_ui.bin`)
  - `NAM_HOOK_SLOT_WAKE_CHORUS_ADDR` -> `nam_process_wake_chorus` (`trampoline_wake.bin`)
  - `NAM_HOOK_SLOT_WAKE_UI_DESC_ADDR` -> `nam_resolve_fx_ui_desc` (`trampoline_wake.bin`)

### `LD_PRELOAD` Scoping (`core/launcher_script.c` + `patch/nam_preload.cpp`)
- **Rule:** Never export `LD_PRELOAD` globally in `/usr/Evil/Scripts/evil`. `systemd-inhibit --what=handle-power-key` runs immediately before `Evil`; if preloaded into `systemd-inhibit` or any subprocess, `nam_preload.cpp`'s `.init_array` constructor writes to Evil-only `.bss` vaddrs and segfaults in an infinite splash-screen loop.
- **Double guard:**
  1. `core/launcher_script.c` wraps only `Evil`: `systemd-inhibit --what=handle-power-key env LD_PRELOAD=/usr/Evil/libnam_preload.so NAM_HOOK_SLOT_... /usr/Evil/Evil`.
  2. `patch/nam_preload.cpp` calls `running_inside_evil()` via `readlink("/proc/self/exe")` checking `/usr/Evil/Evil` before touching any hook slot.
- **On-boot DB Normalization:** `nam_preload.cpp` also in-place normalizes `/media/az01-internal/Evil/evil.db` defaults for `82 LEAD 800 Bright` (`Presence: 30->50`, `TremDepth: 85->50` matching UI center = 0 dB), and `launcher_script.c` seeds default Mesa TC-100 `.block` files on internal USB storage if absent.

---

## 3. Additive Custom Amps (`IDs 53..62`)

- **Amp Table Expansion:** `BuildAmpNameList` at `0x135d80` (`core/triple_crown_patch.h`) expands the amp list from 53 stock amps (`0..52`) to 63 amps (`53..62`: Mesa Triple Crown Ch2, Mesa Lone Star, Mesa Triple Crown Lead, Dumble Steel String, Dumble ODS, Elmwood Bonneville 50, IRENE, JON, 5150 Original 1992 Rhythm, 5150 Original LEAD) alongside 95 verified word/table patches (`TC_WORD_PATCHES`) and 16 MB custom DSP routing via `trampoline_ui.bin`.
- **UI Resolver Stub (`patch/trampoline_ui.S` + `nam_elf_patch_amp_ui`):** Hooks the 4 verified Amp1/Amp2 descriptor and tag lookup sites (`0x3ece34`, `0x3ed2f0`, `0x3ece98`, `0x3ed354`) so IDs `53..62` return custom UI descriptors (`nam_resolve_amp_ui_desc`) and short tags (`nam_resolve_amp_ui_tag`) without corrupting stock `0..52`.

---

## 4. Additive FX: Wake Chorus (`FX_ID 168`, `ModFac 92`)

Implemented in `patch/trampoline_wake.S` and `nam_elf_patch_wake_chorus()` (`core/elf_patch.c`), reusing stock `Chorus` (`FX_ID 71`) as a template without disturbing stock FX `0..167`:

### Critical Structural Requirements
1. **36-Byte Vtable Prefix (`kWakeVtPrefixBytes = 36`):**
   - `Evil`'s `DSPModule` refcount/release routine at `0x512144` (`0x5121e0: ldr r0, [r2, #-36]`) dereferences the Itanium ABI virtual-base `vbase_offset` 9 words before `vt_va`.
   - Cloned `DSPModule<Chorus>` (`0x017de434`, 38 words `[-9..+28]` = 152 B) and `ChorusEngine` (`0x017eba54`, 35 words `[-9..+25]` = 140 B) **must** copy all 36 negative bytes `[-9..-1]` (8 zeros + `typeinfo*` at `-4`).
2. **Dual `DSPRegistry` (`sl`) Slot Isolation:**
   - `Evil` instantiates **2** `DSPRegistry` instances at boot (two parallel audio engines).
   - `elf_reserve_cave_and_bss(..., 40u, ...)` reserves `.bss+0` (`proc_slot`), `.bss+4` (`ui_slot`), and `.bss+8..+39` (4 entries of `{ uint32_t owner_sl; uint32_t dspmod_ptr; }`).
   - `stub_dspreg_loop1` (`0x5d8cc4`) scans/claims the entry matching `sl` (`r10`), stores `sl` at `[r7]`, and lets `0x5d8ca8` (`ldr r0, [r7, #4]!`) read/store `mod_ptr` per engine so Engine 2 never overwrites or releases Engine 1's `DSPModule*`.
   - `stub_dspmod_activate` (`0x3a5f30`, `r0 == sl`) and `stub_dspmod_3aaa68` (`0x3aaa68`, `r4 == sl`) resolve `dspmod_ptr` matching the calling `sl` (fallback `entry[0].mod_ptr`).
3. **Full Dispatch Coverage (24 Detours + 3 `kBoundsPatches`):**
   - `0x1e88ac` (`ModFac_construct` case 92, 640-byte `DSPModule` alloc + base ctor + cloned `dsp_vt`)
   - `0x5d8cc4` & `0x5d8fb8` (`DSPRegistry` loop 1 extra ModFac 92 iter; loop 2 inserts `"Wake Chorus"` into both Type `sp+84` and Action `sp+88` sets + increments `r9` `"NoAction"` index so FX enum stays aligned!)
   - Category menu (`0x5a048`), FX name->ID/cat map (`0x5bd9ec`), FX block dir (`0x5c354c`), `g_all_fx_names` (`0x5e8884`), name/tag tables (`0x7a0dc`, `0xa0cb4`, `0x3b44e0`, `0x3b4abc`), UI/QML/Flag tables (`0x3ec9c4`, `0x3ed6ec`, `0x3eca0c`, `0x3ed734`, `0x3ee7e4`, `0x3ef764`), `DSPModule` lifecycle guards (`0x3a5f30`, `0x3aaa68`, `0x3abd84`), `unk_8d28`/`unk_9418` tables (`0x3b69d8`, `0x3b69f8`, `0x3c2314`, `0x3c2334`), and bounds comparisons `kBoundsPatches` (`0x3ed6c8`, `0x3ee718`, `0x3ef698`: `0xa2 -> 0xa3`).

---

## 5. Qt / QML / RCC / QV4 & Artwork Patching

1. **Exact-Size PNG Replacement (`paDd` chunk):** Resize/quantize new PNG so `len(new_png) <= len(orig_png) - 12`, then inject an ancillary `paDd` chunk right before `IEND` padded with zeros + valid CRC32 so the total byte count equals `orig_png` exactly without rebuilding RCC offsets.
2. **Exact-Size Compressed QML Replacement:** Replace inside the `zlib` block (`0x78 0x9c`), append a small comment `/* ... */` tuned until `len(zlib.compress(cand, 9)) == target_len`.
3. **Mandatory QV4 Cache Invalidation:** Qt Quick loads precompiled `qv4cdata` units before raw RCC QML unless invalidated. For every patched QML, either corrupt the UTF-16LE registered path (e.g. `ActiveStomp` -> `XctiveStomp`) or flip the `qv4cdata` magic header -> `qv4xdata`.
4. **Unlocked Dev Tools & CPU Overlay (`core/dev_ui_cpu_patch.h`):** Enables `RedirCtrl EnableDevAccess` at `0x55d1ac`, `ShowCPUTime` at `0x5e3e78`, and patches `GlobalSettings.qml`, `EngineInfo.qml`, `BlockDetails.qml`, plus QV4 invalidations.

---

## 6. Live Boot-Crash Diagnostic Pattern (`SA_SIGINFO`)

When diagnosing a silent boot failure or splash-screen hang on hardware:
1. Temporarily install an async-signal-safe `SA_SIGINFO` handler in `nam_preload.cpp` for `SIGSEGV`, `SIGILL`, `SIGABRT`, `SIGBUS`, `SIGFPE` (only after verifying `/proc/self/exe == /usr/Evil/Evil`).
2. Append step markers and `ucontext_t` ARM registers (`pc`, `lr`, `sp`, `cpsr`, `r0..r10`, `fp`, `ip`, `si_addr`) with `open(..., O_WRONLY|O_CREAT|O_APPEND)` + `write` + `fsync` directly to `/media/az01-internal/Evil/usb_mnt/boot_diag.log` (user reads `boot_diag.log` over USB storage).
3. Disassemble the captured `pc` and `lr` in `scratch/Evil_gigboard` with `arm-buildroot-linux-gnueabihf-objdump -d`.
4. **Always revert diagnostic handlers** (`git checkout -- patch/nam_preload.cpp core/launcher_script.c`) before building final releases.
