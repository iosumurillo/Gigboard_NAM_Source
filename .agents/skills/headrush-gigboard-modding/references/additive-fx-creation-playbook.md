# Playbook: Creating Custom Additive FX Pedals (`FX_ID >= 168`)

This runbook captures the verified end-to-end architecture and engineering workflow for adding **11+ standalone FX pedals across categories** (preserving all 168 stock FX `0..167`) to HeadRush Gigboard 2.7 (`Evil`), proven across **11 custom pedals** using the **Veneer + libnam_hook.so Dispatch** pattern:
- **Modulation (`0x05a048`):** `Wake Chorus` (`168 / 92`), `RockStar` (`169 / 93`)
- **Delay (`0x05a194`):** `Space Tape` (`170 / 94`), `2290 Dynamic` (`171 / 95`), `Memory BBD` (`172 / 96`), `BigSky MX` (`174 / 98`), `MercuryX` (`175 / 99`), `Golden Verb` (`176 / 100`), `Ventris Dual` (`177 / 101`), `Blackhole` (`178 / 102`)
- **Eq/Dynamics (`0x059e7c`):** `Hyper Luminal` (`173 / 97`)

---

## 1. Current Custom FX Suite (11 Pedals)

| Pedal # | FX_ID | ModFac | Category | Template ID | Template VA | DSP Function |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| 0 | 168 | 92 | Modulation | Chorus (71) | `0x05a048` | `nam_process_wake_chorus` |
| 1 | 169 | 93 | Modulation | Chorus (71) | `0x05a048` | `nam_process_rockstar_chorus` |
| 2 | 170 | 94 | Delay | Tape Echo (97) | `0x05a194` | `nam_process_space_tape` |
| 3 | 171 | 95 | Delay | Dyn Delay (105) | `0x05a194` | `nam_process_delay_2290` |
| 4 | 172 | 96 | Delay | BBD Delay (103) | `0x05a194` | `nam_process_memory_bbd` |
| 5 | 173 | 97 | Eq/Dyn | DynIII Comp (13) | `0x059e7c` | `nam_process_hyper_luminal` |
| 6 | 174 | 98 | Delay | Dyn Delay (105) | `0x05a194` | `nam_process_bigsky_mx` |
| 7 | 175 | 99 | Delay | Dyn Delay (105) | `0x05a194` | `nam_process_mercuryx` |
| 8 | 176 | 100 | Delay | Dyn Delay (105) | `0x05a194` | `nam_process_golden_verb` |
| 9 | 177 | 101 | Delay | Dyn Delay (105) | `0x05a194` | `nam_process_ventris_dual` |
| 10 | 178 | 102 | Delay | Dyn Delay (105) | `0x05a194` | `nam_process_blackhole` |

---

## 2. Verified Template Parameter Offset Reference Table

All offsets are relative to `this_` (the `Engine*` passed to `process_block`).

### Common ABI Contract (`resolve_fx_stereo_io`)
- **Bypass Polarity:** `bypassed = (*(this_ + 0x26b) != 0)` (`u8`). `0` = Active, Non-Zero = Bypassed.
- **Alt Stereo Bus:** `if (flags && (*flags & 0x04000000u) && *(this_ + 0x2bf) && output[2] && output[3])` -> write to `output + 2`.
- **Stereo Flag Update:** `if (out_r && flags) *flags = (*flags & ~0x00ff0000u) | 0x00020000u;`

### Template-Specific Offsets

| Template ID | Name | Offsets (`this_ + ...`) |
| :--- | :--- | :--- |
| **71** | Chorus | `fs`=`+0x31c`, `Rate`=`+0x328`, `Depth`=`+0x334`, `Octave`=`+0x348` |
| **97** | Tape Echo | `fs`=`+0x2b0`, `Delay`=`+0x88c` |
| **105** | Dyn Delay (Used by 2290, BigSky, MercuryX, Golden Verb, Ventris, Blackhole) | `fs`=`+0x2b0`, `Delay/PreDelay`=`+0x368`, `Stereo/Mode(u8)`=`+0x374`, `Fbk/DecayA`=`+0x378`, `Ratio/DecayB`=`+0x384`, `Width/ModDepth`=`+0x390`, `LoCut`=`+0x39c`, `HiCut`=`+0x3a8`, `EnvFbk/Balance`=`+0x3b4`, `Mix`=`+0x3d8` |
| **103** | BBD Delay | `fs`=`+0x2b0`, `Delay`=`+0x5fc`, `InputGain`=`+0x610`, `Feedback`=`+0x624`, `LFOSpeed`=`+0x630`, `LFODepth`=`+0x63c`, `Mix`=`+0x650`, `Hiss(u8)`=`+0x664` |
| **13** | DynIII Comp | `fs`=`+0x2b0`, `Threshold`=`+0x2f4`, `Attack`=`+0x300`, `Release`=`+0x30c`, `Ratio`=`+0x318`, `Knee`=`+0x324` |

---

## 3. Step-by-Step Checklist to Add FX #12 (FX_ID 179 / ModFac 103) and Beyond

To extend the suite beyond the current 11 pedals, follow this exact sequence:

1.  **`patch/fx_dispatch_11.S`:**
    - Increment `NUM_FX`, `MAX_FX_IDX`, and `MAX_FX_ID`.
    - Add entries to `g_modfac_entries`, `g_fx_proc_hooks`, `g_fx_name_ptrs`.
    - Add the menu push stub and `slot19` trampoline for the new FX.

2.  **`core/elf_patch.c`:**
    - Update `kBoundsPatches[]` (`0x3ed6c8`, `0x3ee718`, `0x3ef698`) to `0xa2 + NUM_FX` (e.g., `0xae` for 12 FX).

3.  **New Category Handling (if applicable):**
    - If adding a brand-new category (e.g., Distortion `0x059d88` or Expression `0x05a274`):
        - Add 1 veneer in `trampoline_wake.S`.
        - Add 1 detour in `kDetours[]`.
        - Add 1 menu stub in `fx_dispatch_11.S`.

4.  **Implementation:**
    - **`patch/nam_hook.cpp` + `patch/dsp_<name>.h`:** Implement DSP + `nam_process_<name>` using `resolve_fx_stereo_io` + add UI descriptor in `nam_resolve_fx_ui_desc`.

5.  **Artwork:**
    - Prefer ext4 PNG injection (`/usr/Evil/<Name>.png` via `nam_ext4_inject`) over legacy fixed-size RCC slots.

6.  **Presets:**
    - Add `.block` JSON files following the `{info, data:{childorder, children}}` schema.

7.  **Rebuild & Verify:**
    - Rebuild via `scripts/rebuild_blobs_wsl.sh`.
    - Verify binary integrity and repack.
