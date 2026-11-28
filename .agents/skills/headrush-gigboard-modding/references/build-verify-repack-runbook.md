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
Produces:
- `blobs/libnam_hook.so` (stripped, NEON + `-static-libstdc++`)
- `blobs/libnam_preload.so` (stripped)
- `blobs/trampoline_gonk.bin` (32 bytes exact)
- `blobs/trampoline_ui.bin`
- `blobs/trampoline_wake.bin` (<= 2048 bytes, 4-byte aligned)

- **Fast Single-Stub Assembly (Skip Docker/Full Blob Rebuild):** When only `patch/trampoline_wake.S` changed, assemble `blobs/trampoline_wake.bin` directly with `/opt/toolchain/bin/arm-buildroot-linux-gnueabihf-as -mfpu=neon-vfpv4 -mfloat-abi=hard` + `objcopy -O binary`, then `touch blobs/libnam_hook.so blobs/libnam_preload.so blobs/trampoline_gonk.bin blobs/trampoline_ui.bin` so `cmake --build build-wsl --target gui-core-cli -j4` skips Docker and builds in ~2s.

### B. Build Host CLI Patcher & Patch Firmware Image
```bash
PATH="/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:/opt/toolchain/bin" \
  cmake --build build-wsl --target gui-core-cli -j4

./build-wsl/gui-core-cli-wake-chorus \
  scratch/Update.img \
  scratch/Update_triple_crown_dev_test.img \
  --model gigboard --instances 4
```
*(Rebuild `build-wsl/libnam_hook_host.so` as well if any host-testable C++ symbol in `patch/nam_hook.cpp` changed.)*

---

## 3. Mandatory Verification Suite

### A. Host C++ Unit & End-to-End Tests (`scratch/test_*.cpp`)
Build and run all 6 host tests (use `-fsanitize=address,undefined` when changing new DSP math/buffers):
1. `test_analog_bloom` (`patch/ReactiveLoadSimulator.cpp`, `dsp_cab_enhance.h`)
2. `test_cab_pool_isolation` (`dlopen build-wsl/libnam_hook_host.so` - dual chain/pool non-interference)
3. `test_5150_e2e` (5150 Lead/Rhythm gain & clarity)
4. `test_mesa_tc_e2e` (Mesa Triple Crown gain/tightness)
5. `test_irene_dynamics` (IRENE pick transient headroom)
6. `test_ui_desc_e2e` (Custom Amp + Wake Chorus UI descriptors)

### B. Binary & FIT/Ext4 Verification on `Update_triple_crown_dev_test.img`
1. **Main Image Verifier:**
   ```bash
   /usr/bin/python3 scratch/verify_patched_img.py scratch/Update_triple_crown_dev_test.img
   ```
   Confirms 7/7 checks: 63-amp `BuildAmpNameList`, 95 Triple Crown patches, AMP PNGs, `ShowCPUTime` + `EnableDevAccess`, compressed QML sizes/contents, uncompressed Dev QMLs + 6 QV4 invalidations, and Custom UI stub slots.
2. **Wake Chorus Detour, Param Bridge, QML, Preset & Ext4 Verifier:**
   Confirms in `/usr/Evil/Evil`, `/usr/Evil/Scripts/evil`, and extracted `rootfs.ext4`:
   - All **26/26** Wake Chorus `movw/movt/bx|blx` detours match `stub_base + veneer_off` (including `#25` at `0x3a653c` -> `+0x80` and `#26` at `0x3d47b0` -> `+0x84`).
   - All 3 `kBoundsPatches` (`0x3ed6c8`, `0x3ee718`, `0x3ef698`).
   - Stub header words `+0x60..+0x7c` (`proc_slot`, `ui_slot`, `dsp_vt`, `eng_vt`, `sentinel == 0`, `modfac == 92`, `dspmod_slot == proc_slot + 8`, `"Wake Chorus\0"` string VA).
   - Dedicated `wake_proxy_vec` (`.bss+40`) in `stub_fxmap_add` (`add r2, r2, #32`), `stub_fxdir_add` (`add r0, r0, #32`), & `stub_proxy_engine_switch` (`0x00578684`), plus `[r4+120][168]` `'Input'` save/restore (`ldr r6, [r8, #672]`).
   - **36-byte vtable negative prefix (`[-9..-1]`):** `[vt - 36 .. vt - 8]` are all zero words and `[vt - 4]` matches stock RTTI `typeinfo*` (`0x017D9EF4` for `DSPModule`, `0x017E9830` for `Engine`).
   - Patched `dsp_vt[19]` == `stub_base + 0x04`, `eng_vt[8]` == `stub_base + 0x00`, and launcher `env` vars match `proc_slot` / `ui_slot`.
   - Decompressed `ActiveStomp.qml` (`15288` B) and `BlockDetails.qml` contain `.replace("Wake Chorus", "Chorus")`, all 8 `_write_wc` Wake Chorus `.block` presets appear in `/usr/Evil/Scripts/evil`, and `e2fsck -fn` on rootfs exits `0`.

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
