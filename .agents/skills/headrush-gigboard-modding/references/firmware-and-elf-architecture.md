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
- **On-boot DB Normalization & Block Preset Seeding:**
  - `nam_preload.cpp` in-place normalizes `/media/az01-internal/Evil/evil.db` defaults for `82 LEAD 800 Bright` (`Presence: 30->50`, `TremDepth: 85->50` matching UI center = 0 dB).
  - `/usr/Evil/Content/evil.db` stores stock presets in `blocks(id, type, name, content, is_readonly)` (there is no `/usr/Evil/Content/Blocks` directory); both `blocks.type` and user USB directories `/media/az01-internal/Evil/usb_mnt/Blocks/<UPPERCASE_TYPE>/` use uppercase category folder names (`AMP`, `CHORUS`, `ANXIETY OD`, `WAKE CHORUS`).
  - `core/launcher_script.c` (`MOD_TAIL`) idempotently seeds (only if missing via `[ -f ... ] || printf ...`) default Mesa TC-100 `.block` files in `/media/az01-internal/Evil/usb_mnt/Blocks/AMP/` and all 8 Wake Chorus `.block` presets (`+DEFAULT WAKE.block`, `80s RACK LUSH.block`, `DARK OCTAVE PAD.block`, `DEEP OCEAN.block`, `GLASSY CLEAN.block`, `PURE 8-VOICE VIBRATO.block`, `ROTARY LESLIE FAST.block`, `SUB OCTAVE SHIMMER.block`) in `/media/az01-internal/Evil/usb_mnt/Blocks/WAKE CHORUS/`.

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
2. **Dual `DSPRegistry` (`sl`) Slot Isolation & `56`-Byte `.bss` Allocation:**
   - `Evil` instantiates **2** `DSPRegistry` instances at boot (two parallel audio engines).
   - `elf_reserve_cave_and_bss(..., 56u, ...)` reserves `.bss+0` (`proc_slot`), `.bss+4` (`ui_slot`), `.bss+8..+39` (4 entries of `{ uint32_t owner_sl; uint32_t dspmod_ptr; }`), `.bss+40..+51` (`wake_proxy_vec`, 12-byte zero-initialized `std::vector<ProxyParam*>` = `dspmod_ptr_slot + 32`), and `.bss+52..+55` (`wake_param_group_ptr` = `dspmod_ptr_slot + 44`).
   - `stub_dspreg_loop1` (`0x5d8cc4`) scans/claims the entry matching `sl` (`r10`), stores `sl` at `[r7]`, and lets `0x5d8ca8` (`ldr r0, [r7, #4]!`) read/store `mod_ptr` per engine so Engine 2 never overwrites or releases Engine 1's `DSPModule*`.
   - `stub_dspmod_activate` (`0x3a5f30`, `r0 == sl`), `stub_dspmod_3aaa68` (`0x3aaa68`, `r4 == sl`), and `stub_dspmod_3a653c` (`0x3a653c`, FX-slot assignment) resolve `dspmod_ptr` matching the calling `sl` (fallback `entry[0].mod_ptr`).
3. **ParamTree Proxy Bridge & Unbound-Control Prevention (`0x55e38c`, `0x55b8cc`, `0x4c6fa8`):**
   - When loading a block UI (`0x3ec874..0x3ed704` -> `0x3e7e68`), Evil resolves each parameter via `0x4c6fa8(ParamTree*, "/Engine/Patch/<FX>/<Param>")`. If missing or unbridged, `0x4c6fa8` returns a 104-byte blank placeholder `Param` (controls appear with no value, cannot be edited, and `On` remains bypassed).
   - `0x0312cf40` is Chorus's 7-entry param-name pointer table (`Sync`, `On`, `Colour`, `Rate`, `Depth`, `Feedback`, `Mix`; index 7+ overflows into the next FX's names `DistLev`, `Drive`, `Blend`, ...). Reusing Chorus's `std::vector<ProxyParam*>` (`[sp+0x1f8]`) appends Wake Chorus proxies at `[7..13]`, causing `0x55b8cc` (`fxdir_insert`) to mispair names and fail bridging `/Engine/Patch/Wake Chorus/*` to `/Engine/MixerCtrl/Wake Chorus/*` and `/Engine/MixerCtrl2/Wake Chorus/*`.
   - `[r4 + 120]` (`std::vector<ParamGroup*>`) has **171** internal slots (`0..166` stock FX, `167=FX-Loop`, `168=Input`, `169=Output`, `170=Rig`). Writing `fx_id = 168` directly overwrites & releases `'Input'`.
   - **Fix in `stub_fxmap_add` (`0x5bd9ec`) + `stub_fxdir_add` (`0x5c354c`):** Before calling `0x55e38c(..., 168)`, save `[r4 + 120][168]` (`'Input'`) in `r6` and temporarily zero it so `0x55e4b0` skips `unref`; pass `wake_proxy_vec` (`hdr_wake_dspmodule_ptr_slot + 32` = `.bss+40`) in `r2`; afterward store Wake Chorus's `ParamGroup*` to `.bss+52` and restore `'Input'` to `[r4 + 120][168]`. Then `stub_fxdir_add` passes `wake_proxy_vec` in `r0` for `"Wake Chorus/"`.
   - **Active-Engine Switch (`0x3d3a74` -> `0x578684` -> `0x4c69bc`):** `ProxyParam` (`0x4d6c28`) stores Engine 1 & Engine 2 endpoints in `[proxy+124][0..1]` (`0x55b8cc`) but delegates every `getValue`/`setValue`/`isEnabled` call through its active pointer `[proxy+120]`, which initializes to `NULL`. `PatchEngine::selectActiveEngine` (`0x3d3a74`, called at boot `0x5c6480` and gapless rig switch `0x0bfcc0`) binds `[proxy+120]` via `0x578684(&vec, engine_idx, notify)` (`0x4c69bc`). **Detour #26 (`0x3d47b0` -> `stub_proxy_engine_switch`, veneer `+0x84`)** chains `0x578684` onto `wake_proxy_vec` (`.bss+40`) after switching the final stock vector.
4. **Full Dispatch Coverage (26 Detours + 3 `kBoundsPatches`):**
   - `0x1e88ac` (`ModFac_construct` case 92, 640-byte `DSPModule` alloc + base ctor + cloned `dsp_vt`)
   - `0x5d8cc4` & `0x5d8fb8` (`DSPRegistry` loop 1 extra ModFac 92 iter; loop 2 inserts `"Wake Chorus"` into both Type `sp+84` and Action `sp+88` sets + increments `r9` `"NoAction"` index so FX enum stays aligned!)
   - Category menu (`0x5a048`), FX name->ID/cat map (`0x5bd9ec`), FX block dir (`0x5c354c`), **`PatchEngine::selectActiveEngine` (`0x3d47b0` veneer `+0x84`)**, `g_all_fx_names` (`0x5e8884`), name/tag tables (`0x7a0dc`, `0xa0cb4`, `0x3b44e0`, `0x3b4abc`), UI/QML/Flag tables (`0x3ec9c4`, `0x3ed6ec`, `0x3eca0c`, `0x3ed734`, `0x3ee7e4`, `0x3ef764`), `DSPModule` lifecycle & selection guards (`0x3a5f30`, `0x3aaa68`, `0x3abd84`, **detour #25 `0x3a653c` veneer `+0x80` preventing out-of-bounds `[r4 + 0x154 + 167*4]` FX-selection `SIGSEGV`**), `unk_8d28`/`unk_9418` tables (`0x3b69d8`, `0x3b69f8`, `0x3c2314`, `0x3c2334`), and bounds comparisons `kBoundsPatches` (`0x3ed6c8`, `0x3ee718`, `0x3ef698`: `0xa2 -> 0xa3`).

---

## 5. Qt / QML / RCC / QV4 & Artwork Patching

1. **Exact-Size PNG Replacement (`paDd` chunk):** Resize/quantize new PNG so `len(new_png) <= len(orig_png) - 12`, then inject an ancillary `paDd` chunk right before `IEND` padded with zeros + valid CRC32 so the total byte count equals `orig_png` exactly without rebuilding RCC offsets.
2. **Exact-Size Compressed QML Replacement (Including Dual-Length RCC Rule):**
   - `BLOCK_DETAILS_QML_PATCH` (`0x1861fcd`, `4624` B = 4-byte BE uncompressed length + `4620` B zlib): updates its embedded 4-byte length prefix alongside tuning trailing `/* ... */` comment entropy to match `4620` B compressed.
   - `ACTIVE_STOMP_PATCH` (`0x1852310`, `2735` B zlib): the 4-byte BE `qUncompress()` length prefix at `0x185230c` stays `15288` B outside the patch array, so recompression **must preserve BOTH `15288` B uncompressed AND `2735` B compressed** (trim redundant comments/tabs past line 100 while preserving `Item { id: activeStomp\n\tfunction ampImg(s)`, then pad `\n/*<k random_ascii><budget-k spaces>*/\n` using binary search on `k`).
   - **Additive FX Artwork Mapping:** Replace the unused error-fallback PNG slot `/Pages/ModuleEditors/img/Other.png` (`0x21a2904`, `69399` B) via `assets/pedals/Other.png` (`tools/build_user_pedals_png_patch.py` -> `core/user_pedals_png_patch.h`, `286x442` rounded RGBA with `KokoroSW` badge) and map `.replace("Wake Chorus", "Other")` in both `ActiveStomp.qml` (line 68) and `BlockDetails.qml` (line 346) so Wake Chorus renders its dedicated pedal PNG while stock `Chorus.png` (`0x1f6c70a`, `96179` B) remains untouched.
3. **Mandatory QV4 Cache Invalidation:** Qt Quick loads precompiled `qv4cdata` units before raw RCC QML unless invalidated. For every patched QML, either corrupt the UTF-16LE registered path (e.g. `ActiveStomp` -> `XctiveStomp`) or flip the `qv4cdata` magic header -> `qv4xdata`.
4. **Unlocked Dev Tools & CPU Overlay (`core/dev_ui_cpu_patch.h`):** Enables `RedirCtrl EnableDevAccess` at `0x55d1ac`, `ShowCPUTime` at `0x5e3e78`, and patches `GlobalSettings.qml`, `EngineInfo.qml`, `BlockDetails.qml`, plus QV4 invalidations.

---

## 6. Live Boot-Crash Diagnostic Pattern (`SA_SIGINFO`)

When diagnosing a silent boot failure or splash-screen hang on hardware:
1. Temporarily install an async-signal-safe `SA_SIGINFO` handler in `nam_preload.cpp` for `SIGSEGV`, `SIGILL`, `SIGABRT`, `SIGBUS`, `SIGFPE` (only after verifying `/proc/self/exe == /usr/Evil/Evil`).
2. Append step markers and `ucontext_t` ARM registers (`pc`, `lr`, `sp`, `cpsr`, `r0..r10`, `fp`, `ip`, `si_addr`) with `open(..., O_WRONLY|O_CREAT|O_APPEND)` + `write` + `fsync` directly to `/media/az01-internal/Evil/usb_mnt/boot_diag.log` (user reads `boot_diag.log` over USB storage).
3. Disassemble the captured `pc` and `lr` in `scratch/Evil_gigboard` with `arm-buildroot-linux-gnueabihf-objdump -d`.
4. **Always revert diagnostic handlers** (`git checkout -- patch/nam_preload.cpp core/launcher_script.c`) before building final releases.
