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
- `blobs/trampoline_wake.bin` (`<= 3300` bytes; `3288` B for the 6-pedal suite with `30` detours & lazy `.bss` vtables, 4-byte aligned)

- **Mandatory Post-Compile Sanity Check:** Run `arm-buildroot-linux-gnueabihf-readelf -S blobs/libnam_hook.so` and confirm `.data < 2 MB` (`libnam_hook.so ~3.3 MB`, never `40+ MB` from accidental `.data` ring-buffer bloat), and disassemble `stub_dspreg_loop1` in `blobs/trampoline_wake.bin` to confirm `r7` is untouched on stock iterations (`adr r0, loop1_mf_w_off`) and `idx=0` jumps directly to `ldrb`.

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
   - All **30/30** custom FX `movw/movt/bx|blx` detours match `stub_base + veneer_off` (including `#25` at `0x3a653c`, `#26` at `0x3d47b0`, Delay `0x05a194` -> `+0xac`, Eq/Dyn `0x059e7c` -> `+0xb0`, `0x3d26cc` -> `+0x144`, `0x3d2720` -> `+0x148`).
   - All 3 `kBoundsPatches` (`0x3ed6c8`, `0x3ee718`, `0x3ef698` = `0xa8`).
   - Lazy `.bss` cloning of all **12** vtables (`6 x {DSPModule, Engine}`) preserving 36-byte negative Itanium ABI prefixes (`[-9..-1]`), OOB-safe `r7=168` `'Input'` save/zero/restore guard in `stub_fxmap_add`, dedicated per-FX `proxy_vec` slots, and all **7** `NAM_HOOK_SLOT_*` env vars in `/usr/Evil/Scripts/evil`.
   - Decompressed `ActiveStomp.qml` (`15288` B) and `BlockDetails.qml` contain all 6 `.replace(...)` rules, all 6 spare PNGs (`Other.png`, `Amp.png`, `Cab.png`, `IR2.png`, `IR (1024)2.png`, `Capo.png`) decode cleanly while stock PNGs remain untouched, all **40** preset `.block` seeders exist, and `e2fsck -fn` on rootfs exits `0`.

---

## 4. Repacking the Windows 7-Zip SFX Updater (Versioned & No-Overwrite `.exe`)

Always use `python tools/repack_release_exe.py` (which uses `release/HeadRush gigboard Firmware Updater (stock).exe` + `release/7z.exe`) — **never overwrite an existing `.exe` in `release/`**:

```bash
python tools/repack_release_exe.py --bump patch --notes "<summary of changes>"
# Optional flags: --version X.Y.Z, --bump major|minor|patch, --label "<tag>", --input-img <path>
```

Internal steps performed atomically by `tools/repack_release_exe.py`:
1. **Resolve Version & Collision-Safe Name:** Reads `<release-dir>/RELEASES.json` (defaults to `1.0.0`, otherwise bumps `major`/`minor`/`patch` unless `--version` is given) and names the output `HeadRush gigboard Firmware Updater (<label>) v<X.Y.Z> (<YYYYMMDD>-<git_sha>).exe`, appending `_r2`, `_r3`, ... if that filename already exists.
2. **Split SFX Stub & Strip PE32 Authenticode Signature (CRITICAL):**
   - Locate `;!@InstallEnd@!` marker; split `sfx_prefix = stock[:marker + 15]` and `stock_7z = stock[marker + 15:]`.
   - Read `e_lfanew` (`[0x3c:0x40]`), assert `"PE\x00\x00"`, `opt_off = e_lfanew + 24`, assert PE32 magic `0x10b`, and zero out `IMAGE_DIRECTORY_ENTRY_SECURITY` (8 bytes at `opt_off + 128`). Without stripping, Windows rejects or corrupts extraction because the signed overlay hash no longer matches.
3. **Rebuild Archive in Strict Entry Order & Verify Before Promoting:**
   - Extract `stock.7z`, replace `Update.img` with the verified patched `.img`, and pack `new.7z` in exact order: `Background.png Config.json FirmwareUpdater.exe Update.img libusb-1.0.dll`.
   - Write `sfx_prefix + new_7z` to a temporary `.exe` in `scratch/repack_work_versioned`, assert `release/7z.exe t` returns `"Everything is Ok"`, and verify extracted `Update.img` SHA-256 matches `--input-img` byte-for-byte BEFORE moving to `release/`.
4. **Update Release History:** Appends metadata (`version`, `timestamp`, `branch`, `commit`, `exe_bytes`, `update_img_bytes`, `update_img_sha256`, `notes`) to `release/RELEASES.json` and regenerates newest-first `release/HISTORY.md`.

---

## 5. Git & Rollback Hygiene

- Never alter rollback branch `backup/pre-reactive-load` (`e0ff967`) or tag `backup-pre-reactive-load`.
- Only commit tracked source files (`core/*`, `patch/*`, `blobs/trampoline_*.bin`, `scripts/*`, `.agents/skills/*`). Keep `scratch/`, `firmware_rootfs/`, `build-wsl.zip`, and `*.exe` out of commits.
