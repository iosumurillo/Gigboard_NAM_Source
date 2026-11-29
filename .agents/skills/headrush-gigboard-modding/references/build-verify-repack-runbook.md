# Build, Test, Verification & Windows SFX Repacking Runbook

## 1. Environment & Shell Gotchas (Windows 11 + WSL Ubuntu)

- **Bootlin ARM Cross-Toolchain:** Installed in WSL under `/opt/toolchain/bin` (`arm-buildroot-linux-gnueabihf-g++`, `as`, `objcopy`, `strip`, `objdump`).
- **CRITICAL WSL `PATH` Order:** Always place `/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin` **before** `/opt/toolchain/bin`, and include `/sbin:/usr/sbin` so `debugfs`, `e2fsck`, and host `g++`/`cmake` resolve properly without picking cross-tools by mistake.
- **PowerShell -> WSL Quoting:** Windows PowerShell strips embedded quotes inside `wsl python3 -c "..."` and splits multi-line inline scripts. Run multi-line scripts via `subprocess.run(["wsl", "/usr/bin/python3", "-"], input=script, text=True)` or execute `.py`/`.sh` files directly.
- **PowerShell 5.1 Chaining:** PowerShell 5.1 does not support `&&`. Use `; if ($?) { ... }` in PowerShell commands (inside `wsl bash -c "..."`, `&&` works normally).
- **CMake `nam_gui_blobs` Gotcha:** `CMakeLists.txt` wires `nam_gui_blobs` to `scripts/build_blobs.sh` (which expects Docker). Always run `bash scripts/build_blobs_native.sh` in WSL **after** editing `patch/*` files so all 5 outputs in `blobs/` have newer timestamps than `patch/*`; `cmake --build` will then skip Docker and embed the newly built `blobs/*` via `bin2c`.

---

## 2. Build Commands (WSL)

### A. Cross-Compile All ARMv7-A Blobs
```bash
PATH="/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:/opt/toolchain/bin" \
  bash scripts/build_blobs_native.sh
```
*(Or call `wsl -e bash /mnt/c/Antigravity/HEADRUSH/scripts/rebuild_blobs_wsl.sh` directly from PowerShell.)*

Produces:
- `blobs/libnam_hook.so` (stripped, NEON + `-static-libstdc++`)
- `blobs/libnam_preload.so` (stripped)
- `blobs/trampoline_gonk.bin` (32 bytes exact)
- `blobs/trampoline_ui.bin`
- `blobs/trampoline_wake.bin` (`<= 3300` bytes; `3204` B for the 6-pedal suite with lazy `.bss` vtables, 4-byte aligned)

- **Fast Single-Stub Assembly (Skip Docker/Full Blob Rebuild):** When only `patch/trampoline_wake.S` changed, assemble `blobs/trampoline_wake.bin` directly with `/opt/toolchain/bin/arm-buildroot-linux-gnueabihf-as -mfpu=neon-vfpv4 -mfloat-abi=hard` + `objcopy -O binary`, then `touch blobs/libnam_hook.so blobs/libnam_preload.so blobs/trampoline_gonk.bin blobs/trampoline_ui.bin` so `cmake --build build-wake-chorus --target gui-core-cli -j4` skips Docker and builds in ~2s.

### B. Build Host CLI Patcher & Patch Firmware Image
```bash
PATH="/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:/opt/toolchain/bin" \
  cmake --build build-wake-chorus --target gui-core-cli -j4

./build-wake-chorus/gui-core-cli-wake-chorus \
  scratch/Update.img \
  scratch/Update_triple_crown_dev_test.img \
  --model gigboard --instances 4
```
*(Or `build-wsl/` if using that build directory; rebuild `build-wsl/libnam_hook_host.so` as well if any host-testable C++ symbol in `patch/nam_hook.cpp` changed.)*

---

## 3. Mandatory Verification Suite

### A. Host C++ Unit & End-to-End Tests (`scratch/test_*.cpp`)
Build and run host tests with `-fsanitize=address,undefined` across `44.1 / 48 / 96 kHz` whenever editing DSP modules:
1. `test_analog_bloom` (`patch/ReactiveLoadSimulator.cpp`, `dsp_cab_enhance.h`)
2. `test_cab_pool_isolation` (`dlopen build-wsl/libnam_hook_host.so` - dual chain/pool non-interference)
3. `test_5150_e2e` (5150 Lead/Rhythm gain & clarity)
4. `test_mesa_tc_e2e` (Mesa Triple Crown gain/tightness)
5. `test_irene_dynamics` (IRENE pick transient headroom)
6. `test_ui_desc_e2e` (Custom Amp + Custom FX UI descriptors)
7. `test_delays_host.cpp` (Space Tape + 2290 Dynamic + Memory BBD ASan/UBSan suite)
8. `test_hyper_luminal_host.cpp` (Hyper Luminal `SC_HPF`, BUS/FET/SYM topologies, pre-Output Blend & Clean Boost ASan/UBSan suite)

### B. Binary & FIT/Ext4 Verification on `Update_triple_crown_dev_test.img`
1. **Main Image Verifier:**
   ```bash
   /usr/bin/python3 scratch/verify_patched_img.py scratch/Update_triple_crown_dev_test.img
   ```
   Confirms 7/7 checks: 63-amp `BuildAmpNameList`, 95 Triple Crown patches, AMP PNGs, `ShowCPUTime` + `EnableDevAccess`, compressed QML sizes/contents, uncompressed Dev QMLs + 6 QV4 invalidations, and Custom UI stub slots.
2. **Custom FX Detour, Param Bridge, QML, Preset & Ext4 Verifier (`verify_wake_detours.py`):**
   Confirms in `/usr/Evil/Evil`, `/usr/Evil/Scripts/evil`, and extracted `rootfs.ext4`:
   - All **28/28** custom FX `movw/movt/bx|blx` detours match `stub_base + veneer_off` (including `#25` at `0x3a653c`, `#26` at `0x3d47b0`, Delay `0x05a194` -> `+0xac`, Eq/Dyn `0x059e7c` -> `+0xb0`).
   - All 3 `kBoundsPatches` (`0x3ed6c8`, `0x3ee718`, `0x3ef698` = `0xa8`).
   - Lazy `.bss` cloning of all **12** vtables (`6 x {DSPModule, Engine}`) preserving 36-byte negative Itanium ABI prefixes (`[-9..-1]`), OOB-safe `r7=168` `'Input'` save/zero/restore guard in `stub_fxmap_add`, dedicated per-FX `proxy_vec` slots, and all **7** `NAM_HOOK_SLOT_*` env vars in `/usr/Evil/Scripts/evil`.
   - Decompressed `ActiveStomp.qml` (`15288` B) and `BlockDetails.qml` contain all 6 `.replace(...)` rules, all 6 spare PNGs (`Other.png`, `Amp.png`, `Cab.png`, `IR2.png`, `IR (1024)2.png`, `Capo.png`) decode cleanly while stock PNGs remain untouched, all **40** preset `.block` seeders exist, and `e2fsck -fn` on rootfs exits `0`.

---

## 4. Repacking the Windows 7-Zip SFX Updater (`.exe`)

Using `release/HeadRush gigboard Firmware Updater (stock).exe` + `release/7z.exe`:

1. **Split SFX Stub & Payload:** Locate `;!@InstallEnd@!` marker; split `sfx_prefix = stock[:marker + 15]` and `stock_7z = stock[marker + 15:]`.
2. **Strip PE32 Authenticode Signature (CRITICAL):**
   - Without stripping, Windows rejects or corrupts extraction because the signed overlay hash no longer matches the modified 7z payload.
   - Read `e_lfanew` (`[0x3c:0x40]`), assert `"PE\x00\x00"`, `opt_off = e_lfanew + 24`, assert PE32 magic `0x10b`.
   - Zero out `IMAGE_DIRECTORY_ENTRY_SECURITY` (8 bytes at `opt_off + 92 + 4 + 4 * 8` = `opt_off + 128`).
3. **Rebuild Archive in Strict Entry Order:**
   - Extract `stock.7z`, replace `Update.img` with verified patched `.img`.
   - Pack new `.7z` with exact order: `Background.png Config.json FirmwareUpdater.exe Update.img libusb-1.0.dll`.
   - Concatenate `sfx_prefix + new_7z` -> `release/HeadRush gigboard Firmware Updater (<release>).exe`.
4. **Post-Pack Verification:**
   - Run `release/7z.exe t <out.exe>` -> assert `"Everything is Ok"`.
   - Extract `Update.img` from `<out.exe>` and verify byte-exact **SHA-256** match against `scratch/Update_triple_crown_dev_test.img`.

---

## 5. Git & Rollback Hygiene

- Never alter rollback branch `backup/pre-reactive-load` (`e0ff967`) or tag `backup-pre-reactive-load`.
- Only commit tracked source files (`core/*`, `patch/*`, `blobs/trampoline_*.bin`, `scripts/*`, `.agents/skills/*`). Keep `scratch/`, `firmware_rootfs/`, `build-wsl.zip`, and `*.exe` out of commits.
