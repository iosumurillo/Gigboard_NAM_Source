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
  - `NAM_HOOK_SLOT_WAKE_CHORUS_ADDR` -> `nam_process_wake_chorus` (`trampoline_wake.bin`, `.bss + 0`)
  - `NAM_HOOK_SLOT_WAKE_UI_DESC_ADDR` -> `nam_resolve_fx_ui_desc` (`trampoline_wake.bin`, `.bss + 4`, shared across all 6 custom FX)
  - `NAM_HOOK_SLOT_ROCKSTAR_CHORUS_ADDR` -> `nam_process_rockstar_chorus` (`trampoline_wake.bin`, `.bss + 56`)
  - `NAM_HOOK_SLOT_SPACETAPE_ADDR` -> `nam_process_space_tape` (`trampoline_wake.bin`, `.bss + 112`)
  - `NAM_HOOK_SLOT_DELAY2290_ADDR` -> `nam_process_delay_2290` (`trampoline_wake.bin`, `.bss + 168`)
  - `NAM_HOOK_SLOT_MEMORYBBD_ADDR` -> `nam_process_memory_bbd` (`trampoline_wake.bin`, `.bss + 224`)
  - `NAM_HOOK_SLOT_HYPERLUMINAL_ADDR` -> `nam_process_hyper_luminal` (`trampoline_wake.bin`, `.bss + 280`)

### `LD_PRELOAD` Scoping (`core/launcher_script.c` + `patch/nam_preload.cpp`)
- **Rule:** Never export `LD_PRELOAD` globally in `/usr/Evil/Scripts/evil`. `systemd-inhibit --what=handle-power-key` runs immediately before `Evil`; if preloaded into `systemd-inhibit` or any subprocess, `nam_preload.cpp`'s `.init_array` constructor writes to Evil-only `.bss` vaddrs and segfaults in an infinite splash-screen loop.
- **Double guard:**
  1. `core/launcher_script.c` wraps only `Evil`: `systemd-inhibit --what=handle-power-key env LD_PRELOAD=/usr/Evil/libnam_preload.so NAM_HOOK_SLOT_... /usr/Evil/Evil`.
  2. `patch/nam_preload.cpp` calls `running_inside_evil()` via `readlink("/proc/self/exe")` checking `/usr/Evil/Evil` before touching any hook slot.
- **On-boot DB Normalization & Block Preset Seeding:**
  - `nam_preload.cpp` in-place normalizes `/media/az01-internal/Evil/evil.db` defaults for `82 LEAD 800 Bright` (`Presence: 30->50`, `TremDepth: 85->50` matching UI center = 0 dB).
  - `/usr/Evil/Content/evil.db` stores stock presets in `blocks(id, type, name, content, is_readonly)` (there is no `/usr/Evil/Content/Blocks` directory); both `blocks.type` and user USB directories `/media/az01-internal/Evil/usb_mnt/Blocks/<UPPERCASE_TYPE>/` use uppercase category folder names (`AMP`, `WAKE CHORUS`, `ROCKSTAR`, `SPACE TAPE`, `2290 DYNAMIC`, `MEMORY BBD`, `HYPER LUMINAL`).
  - `core/launcher_script.c` (`MOD_TAIL`) idempotently seeds (only if missing via `[ -f ... ] || printf ...`) `40` `.block` files across `AMP` (Mesa TC-100), `WAKE CHORUS` (8 presets), `ROCKSTAR` (8 presets), `SPACE TAPE` (6 presets), `2290 DYNAMIC` (6 presets), `MEMORY BBD` (6 presets), and `HYPER LUMINAL` (6 presets).

---

## 3. Additive Custom Amps (`IDs 53..62`)

- **Amp Table Expansion:** `BuildAmpNameList` at `0x135d80` (`core/triple_crown_patch.h`) expands the amp list from 53 stock amps (`0..52`) to 63 amps (`53..62`: Mesa Triple Crown Ch2, Mesa Lone Star, Mesa Triple Crown Lead, Dumble Steel String, Dumble ODS, Elmwood Bonneville 50, IRENE, JON, 5150 Original 1992 Rhythm, 5150 Original LEAD) alongside 95 verified word/table patches (`TC_WORD_PATCHES`) and 16 MB custom DSP routing via `trampoline_ui.bin`.
- **UI Resolver Stub (`patch/trampoline_ui.S` + `nam_elf_patch_amp_ui`):** Hooks the 4 verified Amp1/Amp2 descriptor and tag lookup sites (`0x3ece34`, `0x3ed2f0`, `0x3ece98`, `0x3ed354`) so IDs `53..62` return custom UI descriptors (`nam_resolve_amp_ui_desc`) and short tags (`nam_resolve_amp_ui_tag`) without corrupting stock `0..52`.

---

## 4. Additive FX Suite (`FX_ID 168..173`, `ModFac 92..97`)

Implemented in `patch/trampoline_wake.S` (`3288` B) and `nam_elf_patch_wake_chorus()` (`core/elf_patch.c`), adding 6 standalone stereo pedals across 3 UI categories without disturbing any stock FX `0..167`:

| FX_ID / ModFac | Pedal Name | Menu / Cat ID | Template (ID) | DSPModule vt / slot[19] | Engine vt / slot[8] | Param Name Table |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `168 / 92` | `Wake Chorus` | Modulation (`0x05a048`, `7`) | `Chorus (71)` | `0x017de434` / `0x289de8` | `0x017eba54` / `0x2df3c0` | `0x0312cf40` |
| `169 / 93` | `RockStar` | Modulation (`0x05a048`, `7`) | `Chorus (71)` | `0x017de434` / `0x289de8` | `0x017eba54` / `0x2df3c0` | `0x0312cf40` |
| `170 / 94` | `Space Tape` | Delay (`0x05a194`, `11`) | `Tape Echo (97)` | `0x017df634` / `0x294fd0` | `0x017eebec` / `0x2e9558` | `0x0312d578` |
| `171 / 95` | `2290 Dynamic` | Delay (`0x05a194`, `15`) | `Dyn Delay (105)` | `0x017df364` / `0x292b48` | `0x017eeaf0` / `0x2e5800` | `0x0312cc2c` |
| `172 / 96` | `Memory BBD` | Delay (`0x05a194`, `11`) | `BBD Delay (103)` | `0x017df124` / `0x2932e8` | `0x017ee9f0` / `0x2e6438` | `0x0312cc00` |
| `173 / 97` | `Hyper Luminal` | Eq/Dyn (`0x059e7c`, `8`) | `DynIII Comp (13)` | `0x017df2d4` / `0x297530` | `0x017eea70` / `0x2eca60` | `0x0312d038` |

### Critical Structural Requirements
1. **36-Byte Vtable Prefix & Lazy `.bss` Self-Cloning (`kWakeVtPrefixBytes = 36`):**
   - `Evil`'s `DSPModule` refcount/release routine at `0x512144` (`0x5121e0: ldr r0, [r2, #-36]`) dereferences the Itanium ABI virtual-base `vbase_offset` 9 words before `vt_va`.
   - Evil's remaining R+E inter-segment gap (`0x2fedcf4..0x2feeaf8`, `3588` B total) leaves only `~3300` B after prior hijackers (`0x2ff5cf4..0x2ff5e14`). Storing 12 cloned vtables (`1752` B) in R+E would overflow the cave.
   - Instead, `elf_reserve_cave_and_bss(..., 336u + 6u * 292u = 2088u)` reserves all 12 vtables (`38`-word `DSPModule` + `35`-word `Engine`, copying all 36 negative bytes `[-9..-1]` + positive slots) in `.bss`, and `clone_vtable_if_zero` inside `trampoline_wake.S` populates each pair lazily on first instantiation (`modfac_custom` / `common_slot19_tramp`), keeping `trampoline_wake.bin` at `3288` B (`12` B headroom).
2. **Dual `DSPRegistry` (`sl`) Slot Isolation & `2088`-Byte `.bss` Allocation:**
   - `Evil` instantiates **2** `DSPRegistry` instances at boot (two parallel audio engines).
   - `.bss` reserves `6 x 56 B = 336 B` for per-FX blocks `k = 0..5` (block `k` at `.bss + 56*k`: `proc_slot` at `+0`, `ui_slot` at `.bss+4`, `4`-entry `{owner_sl, dspmod_ptr}` table at `+8..+39`, dedicated 12-byte `proxy_vec` at `+40..+51`, `param_group_ptr` at `+52..+55`) followed by `6 x 292 B = 1752 B` for lazy cloned vtable storage (`vt_bss_va = .bss + 336`).
   - `stub_dspreg_loop1` (`0x5d8cc4`) scans a 6-entry byte-offset table (`loop1_mf_w_off`), claims the entry matching `sl` (`r10`), stores `sl` at `[r7]`, and lets `0x5d8ca8` (`ldr r0, [r7, #4]!`) read/store `mod_ptr` per engine so Engine 2 never overwrites or releases Engine 1's `DSPModule*`.
   - `stub_dspmod_activate` (`0x3a5f30`), `stub_dspmod_3aaa68` (`0x3aaa68`), `stub_dspmod_3abd84` (`0x3abd84`), and `stub_dspmod_3a653c` (`0x3a653c`) resolve `dspmod_ptr` matching the calling `sl` for any `FX_ID` in `168..173`.
3. **ParamTree Proxy Bridge, OOB-Safe `r7=168` Aliasing & Unbound-Control Prevention (`0x55e38c`, `0x55b8cc`, `0x4c6fa8`):**
   - When loading a block UI (`0x3ec874..0x3ed704` -> `0x3e7e68`), Evil resolves each parameter via `0x4c6fa8(ParamTree*, "/Engine/Patch/<FX>/<Param>")`. If missing or unbridged, `0x4c6fa8` returns a 104-byte blank placeholder `Param`.
   - Never reuse a template FX's `std::vector<ProxyParam*>` (`[sp+0x1f8]`), or `0x55b8cc` (`fxdir_insert`) overruns the template parameter-name table and leaves `/Engine/Patch/<FX>/*` unbridged.
   - `[r4 + 120]` (`std::vector<ParamGroup*>`) has only **171** internal slots (`0..166` stock FX, `167=FX-Loop`, `168=Input`, `169=Output`, `170=Rig`). Passing `fx_id >= 171` causes an immediate out-of-bounds heap write!
   - **Fix in `stub_fxmap_add` (`0x5bd9ec`) + `stub_fxdir_add` (`0x5c354c`):** Loop over `idx = 0..5`; for **every** custom FX, pass `r2 = 168` (`[sp+4]`) to `0x55e38c`, saving `[r4 + 120][168]` (`'Input'`) in `r6` and zeroing it so `0x55e4b0` skips `unref`, passing that FX's dedicated `.bss` `proxy_vec` (`dspmod_ptr_slot + 56*idx + 32`) in `r2`, storing its new `ParamGroup*` to `+44`, and restoring `'Input'` to `[r4 + 120][168]`. Then `stub_fxdir_add` passes `proxy_vec` and template param-name table (`fx_cat_bss_tbl`) for each `"<FX Name>/"`.
   - **Active-Engine Switch (`0x3d3a74` -> `0x578684` -> `0x4c69bc`):** `ProxyParam` (`0x4d6c28`) stores Engine 1/2 endpoints in `[proxy+124][0..1]` but forwards UI calls through `[proxy+120]`, initialized to `NULL`. **Detour #26 (`0x3d47b0` -> `stub_proxy_engine_switch`, veneer `+0x84`)** loops `0x578684` over all 6 `proxy_vec`s on boot and rig switch.
   - **Runtime `ParamGroup` Attach & `m_groupAttached` Guards (`0x3d26cc`, `0x3d2720`):** When entering parameter edit UI, `PatchEngine` reads `m_paramGroups[fx_id]` at `0x3d26cc` and marks `m_groupAttached[fx_id]` at `0x3d2720` (`[r4 + 0x994 + fx_id]`, valid only up to `167`). Without hooking these, `168`/`169` read `'Input'`/`'Output'`, `170` (`Space Tape`) happens to survive by hitting `'Rig'`, and `171..173` read OOB heap garbage (`pc=0x4f88ac` / `pc=0x6e678` `SIGSEGV`). **Detour #29 (`0x3d26cc` -> `+0x144` `stub_pg_attach_load`)** returns `.bss + 8 + 56*(fx_id-168) + 44` (`param_group_ptr`), and **detour #30 (`0x3d2720` -> `+0x148` `stub_pg_attached_flag`)** skips the OOB byte store for `168..173`.
4. **Full Dispatch Coverage (`30` Detours + `3` `kBoundsPatches`):**
   - `0x1e88ac` (`ModFac_construct` cases `92..97` dispatching via `clone_vtable_if_zero`), `0x5d8cc4` & `0x5d8fb8` (`DSPRegistry` loop 1 across all 6 custom ModFac blocks; loop 2 inserts all 6 FX names into Type `sp+84` & Action `sp+88` sets + increments `r9` `NoAction` index by `6`).
   - Category menus: Modulation (`0x05a048`, veneer `+0x14`), **Delay (`0x05a194`, veneer `+0xac`)**, **Eq/Dynamics (`0x059e7c`, veneer `+0xb0`)**.
   - FX maps/dirs/names/tags/UI/QML/flags: `0x5bd9ec`, `0x5c354c`, `0x3d47b0`, **`0x3d26cc`**, **`0x3d2720`**, `0x5e8884`, `0x7a0dc`, `0xa0cb4`, `0x3b44e0`, `0x3b4abc`, `0x3ec9c4`, `0x3ed6ec`, `0x3eca0c`, `0x3ed734`, `0x3ee7e4`, `0x3ef764`, `DSPModule` runtime guards (`0x3a5f30`, `0x3aaa68`, `0x3abd84`, `0x3a653c` OOB-safe guard), `unk_8d28`/`unk_9418` (`0x3b69d8`, `0x3b69f8`, `0x3c2314`, `0x3c2334`), and bounds `kBoundsPatches` (`0x3ed6c8`, `0x3ee718`, `0x3ef698`: `0xa2 -> 0xa8`).

---

## 5. Qt / QML / RCC / QV4 & Artwork Patching

1. **Exact-Size PNG Replacement (`paDd` chunk):** Resize/quantize new PNG so `len(new_png) <= len(orig_png) - 12`, then inject an ancillary `paDd` chunk right before `IEND` padded with zeros + valid CRC32 so the total byte count equals `orig_png` exactly without rebuilding RCC offsets.
2. **Exact-Size Compressed QML Replacement (Including Dual-Length RCC Rule):**
   - `BLOCK_DETAILS_QML_PATCH` (`0x1861fcd`, `4624` B = 4-byte BE uncompressed length + `4620` B zlib): updates its embedded 4-byte length prefix alongside tuning trailing `/* ... */` comment entropy to match `4620` B compressed.
   - `ACTIVE_STOMP_PATCH` (`0x1852310`, `2735` B zlib): the 4-byte BE `qUncompress()` length prefix at `0x185230c` stays `15288` B outside the patch array, so recompression **must preserve BOTH `15288` B uncompressed AND `2735` B compressed** (trim redundant comments/tabs past line 100 while preserving `Item { id: activeStomp\n\tfunction ampImg(s)`, then pad `\n/*<k random_ascii><budget-k spaces>*/\n` using binary search on `k`).
   - **Additive FX Artwork Mapping (6 Spare RCC Slots):** Replace unused fallback/legacy slots via `assets/pedals/*.png` (`tools/build_user_pedals_png_patch.py` -> `core/user_pedals_png_patch.h`, `286x442` quantized RGBA PNGs padded with `paDd`) and chain `.replace(...)` in both `ActiveStomp.qml` and `BlockDetails.qml` while keeping stock `Chorus.png`, `Tape Echo.png`, `Dyn Delay.png`, and `DynIII Comp.png` untouched:
     - `Other.png` (`0x21a2904`, `69399` B) -> `Wake Chorus`
     - `Amp.png` (`0x222faea`, `58873` B) -> `RockStar`
     - `Cab.png` (`0x21df400`, `40592` B) -> `Space Tape`
     - `IR2.png` (`0x1ca2003`, `31965` B) -> `2290 Dynamic`
     - `IR (1024)2.png` (`0x2292706`, `31965` B) -> `Memory BBD`
     - `Capo.png` (`0x1fd8140`, `83722` B) -> `Hyper Luminal`
   - *Chaining `ActiveStomp.qml` without exceeding `15288` B raw:* Strip redundant comments/whitespace selectively (`idx >= 3` preserving the header lines) before adding all 6 `.replace(...)` calls, then binary-search `paDd`-style QML trailing comment entropy for exact `2735` B zlib output.
3. **Mandatory QV4 Cache Invalidation:** Qt Quick loads precompiled `qv4cdata` units before raw RCC QML unless invalidated. For every patched QML, either corrupt the UTF-16LE registered path (e.g. `ActiveStomp` -> `XctiveStomp`) or flip the `qv4cdata` magic header -> `qv4xdata`.
4. **Unlocked Dev Tools & CPU Overlay (`core/dev_ui_cpu_patch.h`):** Enables `RedirCtrl EnableDevAccess` at `0x55d1ac`, `ShowCPUTime` at `0x5e3e78`, and patches `GlobalSettings.qml`, `EngineInfo.qml`, `BlockDetails.qml`, plus QV4 invalidations.

---

## 6. Live Crash Diagnostic Pattern (`SA_SIGINFO`)

`patch/nam_preload.cpp` permanently installs an async-signal-safe `SA_SIGINFO` handler (`SIGSEGV`, `SIGILL`, `SIGABRT`, `SIGBUS`, `SIGFPE`) gated behind `running_inside_evil()` (`readlink("/proc/self/exe") == "/usr/Evil/Evil"`):
1. **Zero Normal Overhead:** Performs zero disk writes and logs nothing during normal boot or playing.
2. **Crash Capture:** Only when a fatal signal fires does it append `sig`, `si_code`, `si_addr`, and `ucontext_t` ARM registers (`pc`, `lr`, `sp`, `cpsr`, `r0..r10`, `fp`, `ip`) via `open(..., O_WRONLY|O_CREAT|O_APPEND)` + `write` + `fsync` directly to `/media/az01-internal/Evil/usb_mnt/boot_diag.log` before restoring `SIG_DFL` and re-raising.
3. **Post-Mortem:** User reads `boot_diag.log` over USB Transfer mode; disassemble `pc` and `lr` in `scratch/Evil_gigboard` with `arm-buildroot-linux-gnueabihf-objdump -d`. (If adding temporary boot-step prints for early-init debugging, always revert those temporary markers before shipping release installers.)
