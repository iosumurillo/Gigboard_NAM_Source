# Firmware Container, Non-PIE ELF Architecture, UI/RCC & Crash Diagnostics

## 1. Hardware, OS & Boot Chain

### Rockchip RK3288 Platform
- **SoC:** Rockchip RK3288 (ARMv7-A Cortex-A17, NEON-VFPv4, 1.8 GHz quad-core).
- **Bootloader:** U-Boot (stock) -> zImage (4.8 MB) -> DTB `rk3288-az01-hg02-c.dtb` (49 KB).
- **Init:** `systemd` (PID 1) -> `evil.service` -> `/usr/Evil/Scripts/runevil` -> `/usr/Evil/Scripts/evil`.
- **PID Tracking:** Evil writes its PID to `/tmp/evil.pid` on startup.

### IRQ Affinities & Interrupts
- **Audio IRQs:**
  - `27` (ff540000): Priority 99 (High).
  - `28` (ff580000): Priority 80 (Medium).
- **Touch/Display IRQs:** `ffb20000` (Priority 99).
- **Note:** Evil must not interfere with these IRQs to prevent audio dropouts or UI freezes.

### Filesystem & Mount Points
- **Rootfs:** `/usr/Evil` (Evil binary 51.6 MB, Content/evil.db 2.9 MB, Scripts/, Assignments/, Updates/).
- **USB Mounts:** `/media/az01-internal/Evil/usb_mnt/` containing:
  - `Blocks/`: User-defined block presets.
  - `Rigs/`: Rig configurations.
  - `Setlists/`: Gig setlists.
  - `Loops/`: Loop recordings.
  - `Impulse Responses/`: IR files.

---

## 2. evil.db SQLite & .block JSON Schema

### Database Structure (`/usr/Evil/Content/evil.db`)
- **Engine:** SQLite3.
- **Tables:**
  1. `blocks` (416 rows): Stores individual effect presets.
  2. `rigs` (270 rows): Stores rig configurations (amp + cab + fx chain).
  3. `setlists` (9 rows): Stores gig setlists.
  4. `setlist_rigs` (270 rows): Joins setlists to rigs.
  5. `settings` (2 rows): Global application settings.

### `.block` JSON Schema
- **Location:** Stored in `blocks` table or loaded from USB `/media/az01-internal/Evil/usb_mnt/Blocks/`.
- **Structure:**
  ```json
  {
    "info": {
      "version": "1.0"
    },
    "data": {
      "childorder": [],
      "children": {
        "param": {
          "type": 0 | 1 | 3 | 4,
          "value": <float|int>,
          "state": <bool?>,
          "string": <string?>
        }
      }
    }
  }
  ```
  - `type`: 0 (Float), 1 (Int), 3 (Bool), 4 (String).
  - `state`: Used for toggle switches.
  - `string`: Used for text inputs (e.g., IR names).

---

## 3. Exact /usr/Evil/Evil ELF Layout

### Binary Metadata
- **File:** `/usr/Evil/Evil`
- **Type:** Non-PIE `ET_EXEC` (Position Independent Executable is NOT used).
- **Architecture:** ARMv7-A (Little Endian).
- **Size:** 51,613,364 bytes (~49.2 MB).
- **Entry Point:** `0x8000` (Fixed VADDR_BASE).

### Segment Layout (`PT_LOAD`)
1. **LOAD[2] (Read-Execute):**
   - `p_type`: `PT_LOAD`
   - `p_flags`: `R-X` (Read, Execute)
   - `p_offset`: `0x0`
   - `p_vaddr`: `0x8000`
   - `p_filesz`: `0x2fedcf4` (~4,999,988 bytes)
   - `p_memsz`: `0x2fedcf4`
   - **Content:** `.text`, `.rodata`, `.data` (code and read-only data).

2. **LOAD[3] (Read-Write):**
   - `p_type`: `PT_LOAD`
   - `p_flags`: `RW` (Read, Write)
   - `p_offset`: `0x2feeaf8`
   - `p_vaddr`: `0x2ff7af8`
   - `p_filesz`: `0x17ad0c` (~999,996 bytes)
   - `p_memsz`: `0x17ad0c`
   - **Content:** `.bss` (uninitialized data), `.data` (writable data).

### The Code Cave (Alignment Gap)
- **Location:** `0x2fedcf4` to `0x2feeaf8`.
- **Size:** 3,588 bytes (`0x2feeaf8 - 0x2fedcf4`).
- **Purpose:** This is the alignment gap between LOAD[2] and LOAD[3]. Evil injects trampoline code, vtable clones, and patch stubs here. It is zero-filled in the original binary and writable/executable in the patched binary.

### Section Sizes
- `.text`: 0x1a210 bytes.
- `.rodata`: 0x1564900 bytes.
- `.data`: 0x3037000 bytes.
- `.bss`: 0x3142000 bytes (size 0x30804 in memory).

---

## 4. Current 11-Pedal Veneer + libnam_hook.so Dispatch Architecture

### Trampoline Architecture (`trampoline_wake.S`)
- **Veneers:** 28 total veneers.
- **Code Cave Usage:** ~780 bytes of fixed code cave utilized for dispatch logic.
- **Dispatch Table:** `hdr_dispatch_tbl_slot` at offset `+0x60` points to `libnam_hook.so`'s `g_fx_dispatch_table`.
- **Mechanism:** The trampoline acts as a bridge, calling into `libnam_hook.so` for dynamic FX resolution.

### FX Dispatch Table (`fx_dispatch_11.S`)
- **NUM_FX:** 11.
- **FX_ID Range:** 168..178.
- **ModFac Range:** 92..102.
- **Memory Layout:**
  - `g_fx_bss_blocks`: 11 * 56 bytes = 616 bytes (per-FX block data).
  - `g_fx_bss_vtables`: 11 * 292 bytes = 3212 bytes (per-FX vtable storage).
- **Scaling:** Scaling to N pedals uses ZERO extra code cave; only `.bss` allocation increases.

---

## 5. Complete kDetours[] & kBoundsPatches[]

### kDetours[] (30/32 Sites in core/elf_patch.c)
These are the primary injection points for modifying Evil's behavior:
1. `0x1e88ac`: `ModFac_construct` (cases 92..97).
2. `0x5d8cc4`: `DSPRegistry` loop 1 (custom ModFac blocks).
3. `0x5d8fb8`: `DSPRegistry` loop 2 (FX names insertion).
4. `0x05a048`: Modulation menu push site.
5. `0x05a194`: Delay menu push site.
6. `0x059e7c`: Eq/Dynamics menu push site.
7. `0x5bd9ec`: `stub_fxmap_add` (FX map insertion).
8. `0x5c354c`: `stub_fxdir_add` (FX directory insertion).
9. `0x3d47b0`: `stub_proxy_engine_switch` (active engine switch).
10. `0x3d26cc`: `stub_pg_attach_load` (ParamGroup attach).
11. `0x3d2720`: `stub_pg_attached_flag` (Attached flag guard).
12. `0x5e8884`: FX map resolution.
13. `0x7a0dc`: FX name resolution.
14. `0xa0cb4`: FX tag resolution.
15. `0x3b44e0`: UI QML resolution.
16. `0x3b4abc`: UI flags resolution.
17. `0x3ec9c4`: Block UI loading.
18. `0x3ed6ec`: Block UI descriptor.
19. `0x3eca0c`: Block UI tag.
20. `0x3ed734`: Block UI QML.
21. `0x3ee7e4`: Block UI flags.
22. `0x3ef764`: Block UI actions.
23. `0x3a5f30`: `stub_dspmod_activate`.
24. `0x3aaa68`: `stub_dspmod_3aaa68`.
25. `0x3abd84`: `stub_dspmod_3abd84`.
26. `0x3a653c`: `stub_dspmod_3a653c`.
27. `0x3b69d8`: `unk_8d28`.
28. `0x3b69f8`: `unk_9418`.
29. `0x3c2314`: `unk_8d28` variant.
30. `0x3c2334`: `unk_9418` variant.
31. `0x55e38c`: ParamTree resolution (OOB-safe aliasing).
32. `0x55b8cc`: `fxdir_insert` (ParamTree proxy bridge).

### kBoundsPatches[] (3 Sites)
These patches modify comparison logic to accommodate the new FX count:
1. `0x3ed6c8`: Stock `cmp #0xa2` -> Patched `cmp #(0xa2 + NUM_FX)` (currently `0xad` for 11 FX).
2. `0x3ee718`: Stock `cmp #0xa2` -> Patched `cmp #(0xa2 + NUM_FX)`.
3. `0x3ef698`: Stock `cmp #0xa2` -> Patched `cmp #(0xa2 + NUM_FX)`.

---

## 6. Complete Table of ALL 7 UI Category Menu Push Sites

These sites are located in `bl 0x06ac44` and utilize a 3-word detour at `bl-8`. They are the entry points for the UI category menus:

| Category | Address | Detour Offset | Description |
| :--- | :--- | :--- | :--- |
| **CustomIR** | `0x059c14` | `bl-8` | Impulse Response menu. |
| **Distortion** | `0x059d88` | `bl-8` | Distortion/FX menu. |
| **Eq/Dynamics** | `0x059e7c` | `bl-8` | Equalizer/Dynamics menu. |
| **Modulation** | `0x05a048` | `bl-8` | Modulation/Chorus menu. |
| **Reverb/Delay** | `0x05a194` | `bl-8` | Reverb/Delay menu. |
| **Expression** | `0x05a274` | `bl-8` | Expression pedal menu. |
| **Unreleased** | `0x05a2b8` | `bl-8` | Unreleased/Reserved menu. |

---

## 7. Complete Qt RCC, QML & Artwork Architecture

### Embedded Assets
- **PNGs:** 435 embedded PNGs in RCC data.
- **QMLs:** 1016 embedded QMLs in RCC data.

### ActiveStomp.qml Architecture
- **Size:** 2735 bytes (zlib compressed) / 15288 bytes (raw).
- **Module Logic:** `moduleTypeName.replace(' 2','') + '.png'`.
- **Guard:** `status !== Image.Ready` checks prevent rendering before assets load.
- **QV4 Cache Invalidation:**
  - Path corruption: `+64` 'A' -> 'X' (e.g., `ActiveStomp` -> `XctiveStomp`).
  - Data corruption: `qv4cdata` `+3` 'c' -> 'x'.

### Artwork Delivery Methods
Evil supports two methods for delivering artwork to the UI:

#### (a) Legacy Fixed-Size Qt RCC PNG Slots
These are hardcoded slots in the RCC data. Evil replaces them with custom images:
- `Other.png` (`0x21a2904`, 69399 B) -> `Wake Chorus`
- `Amp.png` (`0x222faea`, 58873 B) -> `RockStar`
- `Cab.png` (`0x21df400`, 40592 B) -> `Space Tape`
- `IR2.png` (`0x1ca2003`, 31965 B) -> `2290 Dynamic`
- `IR (1024)2.png` (`0x2292706`, 31965 B) -> `Memory BBD`
- `Capo.png` (`0x1fd8140`, 83722 B) -> `Hyper Luminal`

#### (b) Modern ext4 Filesystem PNG Injection
This method is used for the 5 studio reverbs and allows dynamic loading:
- **Path:** `/usr/Evil/<Name>.png`.
- **Injection:** `core/custom_reverb_pngs.h` & `nam_ext4_inject()`.
- **Permissions:** `0644`.
- **Mechanism:** The UI loads these files directly from the filesystem if they exist, bypassing the RCC cache.

### Patching Techniques
1. **Exact-Size PNG Replacement (`paDd` chunk):**
   - Resize/quantize new PNG so `len(new_png) <= len(orig_png) - 12`.
   - Inject ancillary `paDd` chunk right before `IEND` padded with zeros + valid CRC32.
   - Total byte count equals `orig_png` exactly without rebuilding RCC offsets.

2. **Exact-Size Compressed QML Replacement:**
   - `BLOCK_DETAILS_QML_PATCH` (`0x1861fcd`, 4624 B): Updates 4-byte BE uncompressed length prefix + 4620 B zlib.
   - `ACTIVE_STOMP_PATCH` (`0x1852310`, 2735 B zlib): Preserves 15288 B uncompressed length prefix. Recompression must preserve BOTH lengths.
   - **Strategy:** Strip redundant comments/whitespace selectively before adding `.replace(...)` calls, then binary-search `paDd`-style QML trailing comment entropy for exact zlib output.

3. **Mandatory QV4 Cache Invalidation:**
   - Qt Quick loads precompiled `qv4cdata` units before raw RCC QML unless invalidated.
   - For every patched QML, either corrupt the UTF-16LE registered path or flip the `qv4cdata` magic header -> `qv4xdata`.

4. **Unlocked Dev Tools & CPU Overlay:**
   - `RedirCtrl EnableDevAccess` at `0x55d1ac`.
   - `ShowCPUTime` at `0x5e3e78`.
   - Patches `GlobalSettings.qml`, `EngineInfo.qml`, `BlockDetails.qml`, plus QV4 invalidations.
