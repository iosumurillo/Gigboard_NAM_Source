# HeadRush Gigboard FW 2.7 -> 2.8 Complete Evolution Blueprint

## 1. Complete Stock FX_ID Catalog (0..167, `name_tbl1` @ VA `0x312d688`)

Stock FX are indexed by ID `0..167`. They are logically paired in slots `(2k+1, 2k+2)` to support dual-instance architecture (Slot 1 / Slot 2).

### FX_ID Reference Table

| ID Range | FX Name | ID Range | FX Name |
| :--- | :--- | :--- | :--- |
| **0** | Empty Slot | **97-98** | Tape Echo |
| **1-2** | Amp / Amp 2 | **99-100** | Time Warp |
| **3-4** | Cab / Cab 2 | **101-102** | Reverse Delay |
| **5-6** | IR / IR 2 | **103-104** | BBD Delay |
| **7-8** | IR (1024) / IR (1024) 2 | **105-106** | Dyn Delay |
| **9-10** | Volume | **107-108** | AIR Reverb |
| **11-12** | Gray Comp | **109-110** | Eleven Reverb |
| **13-14** | DynIII Comp | **111-112** | Spring Reverb |
| **15-16** | Side Comp | **113-114** | Shine Wah |
| **17-18** | Noise Filter | **115-116** | Black Wah |
| **19-20** | Gate | **117-118** | More Wah |
| **21-22** | Stereo Doubler | **119-120** | Wham |
| **23-24** | Green JRC-OD | **121-122** | Harm |
| **25-26** | White Boost | **123-124** | Panner |
| **27-28** | Tri Fuzz | **125-126** | Octaves |
| **29-30** | B Dist 7000 | **127-128** | Octaves Up |
| **31-32** | Oct Fuzz | **129-130** | Tron Filter |
| **33-34** | Anxiety OD | **131-132** | Smart Harm |
| **35-36** | Anxiety OD V2 | **133-134** | Env Filter |
| **37-38** | D1 Dist | **135-136** | Reso Delay |
| **39-40** | S1 Drive | **137-138** | Auto Swell |
| **41-42** | B2 Drive | **139-140** | Ring Mod |
| **43-44** | D250 Drive | **141-142** | AIR Delay |
| **45-46** | Round Fuzz | **143-144** | Shimmer |
| **47-48** | MX Dist | **145-146** | Chord Wham |
| **49-50** | K Drive | **147-148** | Drop Tune |
| **51-52** | Acoust Sim | **149-150** | Feedback |
| **53-54** | Black OP | **151-152** | Pitch Delay |
| **55-56** | DC Distort | **153-154** | Detune |
| **57-58** | 8-Bit Crush | **155-156** | Sustain |
| **59-60** | Bass EQ | **157-158** | Hold |
| **61-62** | Graphic EQ | **159-160** | Ambi Verb |
| **63-64** | Ten Freq EQ | **161-162** | Party Verb |
| **65-66** | Acoustic Pre | **163-164** | White Bass Wah |
| **67-68** | Para EQ | **165-166** | Glorious Drive |
| **69-70** | AIR Filter | **167** | FX-Loop |
| **71-72** | Chorus | | |
| **73-74** | Multi Chorus | | |
| **75-76** | Dim Chorus | | |
| **77-78** | Flanger | | |
| **79-80** | AIR Flanger | | |
| **81-82** | Vibe Phaser | | |
| **83-84** | Orange Phaser | | |
| **85-86** | Tron Phaser | | |
| **87-88** | Stone Phaser | | |
| **89-90** | Vibrato | | |
| **91-92** | Rotary | | |
| **93-94** | Tremolo | | |
| **95-96** | AIR Vibrato | | |

### Category Menu Push Sites
These addresses define the 7 category menus. The push site is located at `bl 0x06ac44` with a 3-word detour at `bl - 8`.

| Category | Address |
| :--- | :--- |
| CustomIR | `0x059c14` |
| Distortion | `0x059d88` |
| Eq/Dynamics | `0x059e7c` |
| Modulation | `0x05a048` |
| Reverb/Delay | `0x05a194` |
| Expression | `0x05a274` |
| Unreleased | `0x05a2b8` |

### Key Lookup Table Base Addresses
*   `name_tbl1`: `0x312d688`
*   `tag_tbl`: `0x3037004`
*   `ui_desc_tbl` site: `0x3ec9c4`
*   `qml_tbl` site: `0x3eca0c`

---

## 2. Custom Knob Renaming (`AmpUiSlot` 28-byte ARM32 ABI) & Additive Amps `#63+`

### `AmpUiSlot` Struct Definition
Located in `patch/nam_hook.cpp`, this is a 28-byte ARM32 ABI structure used to override UI labels for knobs and OLED scribble strips.

```cpp
struct AmpUiSlot {
    const char* label_full;
    const char* label_med;
    const char* label_short;
    const char* label_line1;
    const char* label_line2;
    const char* prop_name;
    uintptr_t flags;
};
```

### UI Description Resolution Logic
The system resolves UI descriptions via `nam_resolve_fx_ui_desc(fx_id, stock_fx_ui_tbl)`.
1.  **Cloning**: `ensure_wake_ui_desc_initialized(tbl)` clones the template's `AmpUiSlot[]` array.
2.  **Override**: Custom C++ code overrides specific knob labels and OLED text without modifying the QML engine directly.

### Adding Additive Amps (ID #63+)
To add a new Amp (e.g., #63), follow this recipe. No trampoline changes are required for the logic itself, only the data structures.

1.  **Increment Count**: Increase `kUiCustomAmpCount`.
2.  **Append Profile**: Add a `CustomUiProfile` entry to `kCustomUiProfiles`. This includes:
    *   `tag`
    *   `gain`
    *   `master`
    *   `level`
    *   `toggle`
    *   `UiLabelSet`s
3.  **Expand Descriptors**: Append the new entry to `g_custom_ui_descs` and increment `kUiCustomCount`.
4.  **Assets**: Add the artwork PNG patch or ext4 asset.
5.  **Model Mapping**: Map the new NAM model in `nam_hook.cpp`.

### Trampoline Hooks
Existing trampoline hooks for UI descriptions:
*   **Desc**: `0x3ece34` / `0x3ed2f0`
*   **Tag**: `0x3ece98` / `0x3ed354`
*   **File**: `trampoline_ui.S` (148 B)

---

## 3. System UI, Global Settings, CPU Meter, Firmware Version (`2.7.0` -> `2.8.0`) & Splash

### Firmware Version Patch
*   **Target**: Change `"2.7.0"` to `"2.8.0"`.
*   **Location**: File offsets `0x155ce48` and `0x155ce7c` in `Evil`.
*   **Method**: In-place 5-byte patch.

### Lock/Boot Splash
*   **String**: `LockScreenLogo` @ `0x15730b4`.
*   **Default Image**: `/usr/Evil/LockScreenLogo.png`.
*   **User Override**: `/media/az01-internal/Evil/usb_mnt/LockScreenLogo.png`.

### CPU Meter & Dev UI
*   **Header**: `core/dev_ui_cpu_patch.h`.
*   **Flag**: `ShowCPUTime` @ `0x5e3e78`.
    *   **Patch**: 1-byte XOR flip `0x00` -> `0x01`.
*   **QML Payload**: `EngineInfo` @ `0x181fdfc` (721 B).

### Global Settings UI
*   **Header**: `core/global_settings_patch.h`.
*   **String**: `GlobalSettings.qml` @ `0x156bbe8`.
*   **Payload**: Patched QML @ `0x185e891` (4,650 B).

### ActiveStomp / BlockDetails & QV4 Invalidation
*   **ActiveStomp.qml**: 2735 B (zlib) / 15288 B (raw).
*   **BlockDetails.qml**: 4624 B total.
*   **QV4 Path Patch**: `+64` `'A'` -> `'X'`.
*   **QV4 CData Patch**: `+3` `'c'` -> `'x'`.

---

## 4. Exact Code Cave Budget & Hard Scaling Ceilings

### Code Cave Budget
*   **Region**: `0x2fedcf4` .. `0x2feeaf8` (RX->RW alignment).
*   **Total Size**: **3,588 bytes (`0xe04`)**.

### Current Compiled Blob Footprint
*   `trampoline_gonk.bin`: 32 B x 5 hooks (Anxiety v1/v2, Amp, Cab, IR) = ~160 B.
*   `trampoline_ui.bin`: 148 B.
*   `trampoline_wake.bin`: 28 veneers = 780 B.
*   **Total Used**: ~1,088 B.
*   **Remaining FREE**: ~2,500 B.
*   **Capacity**: Enough for ~100+ new veneers/hooks.

### Hard Scaling Ceilings
*   **Limit**: `NUM_FX` in `kBoundsPatches[]` (`0x3ed6c8`, `0x3ee718`, `0x3ef698`).
*   **Mechanism**: ARM 8-bit immediate `cmp r2/r3, #(0xa2 + NUM_FX)`.
*   **Max Value**: `0xff` (255).
*   **Result**: `NUM_FX <= 93` custom FX allowed (FX_ID 168..260) without changing instruction encoding.
*   **Cost Analysis**:
    *   Adding FX in existing category: **0 bytes** ELF code cave (grows `fx_dispatch_11.S` / `libnam_hook.so`).
    *   Adding new category: **1 veneer (~20 B)** in `trampoline_wake.S` + 1 entry in `kDetours[]`.
    *   `.bss` usage: `g_fx_bss_blocks` (56 B/FX) + `g_fx_bss_vtables` (292 B/FX) = **348 B/FX**. Lives in `libnam_hook.so` (RAM-bound, practically unlimited).

---

## 5. Complete Platform Subsystems Map (for FW 2.8 Features)

### Audio Engine & I/O
*   **Modules**: `RtApiAlsa`, `airAudioDevice`, `airIdentifiedAudioDevice`.
*   **IRQ Configuration** (in `runevil`):
    *   `ffb20000` / `ff540000`: Priority 99.
    *   `ff580000`: Priority 80.
    *   IRQ 27/28: Affinity `1-1`.

### MIDI Subsystem
*   **Core Modules**: `airMidiDevice`, `airMidiInDevice`, `airMidiOutDevice`, `MidiController`, `MidiReceiver`, `MidiDeviceEnumerator`, `LinuxMidiDeviceIdentifier`.
*   **QML Scriptable Components**: `airAssignments::Midi::{ScriptRoot, DeviceAdapter, QmlMidiDevice, MidiSync, OutputAssignment, MidiAssignmentItem}`.
*   **Config**: `/usr/Evil/Assignments/*.qml`.

### Looper Subsystem
*   **Modules**: `LooperController`, `Gui::Pages::LooperPage`.
*   **Storage**: WAV files in `/media/az01-internal/Evil/usb_mnt/Loops/`.

### Signal Chain, Rigs & Database
*   **Database**: `EvilDB::DB` (`/media/az01-internal/Evil/evil.db`, seeded from `/usr/Evil/Content/evil.db`).
*   **Tables**: `EvilDB::Tables::{Setlists, SetlistRigs}`.
*   **Engine**: `PresetController`, `SetlistBankNavigator`, `PatchEngine`, `DSPRegistry`.

### Hardware Controls
*   **Switches**: `RawFootswitches`, `FootSwitchController`, `Evil::IFootswitchClient`.
*   **Encoders**: `PushEncoderController`, `Gui::Pages::PageStatePushEncoder`.
*   **Expression**: `FakeExpression`.
*   **Touch**: I2C device `4-0041`.

---

## 6. FW 2.8 Evolution Decision Matrix

| Goal | Files / Offsets to Modify |
| :--- | :--- |
| **New FX in existing category** | `fx_dispatch_11.S` (logic), `libnam_hook.so` (bss), `kBoundsPatches[]` (if limit reached) |
| **New FX in Distortion/Expression** | `kDetours[]`, `trampoline_wake.S` (1 veneer), `kCustomUiProfiles` |
| **Custom knob labels** | `patch/nam_hook.cpp` (`AmpUiSlot` struct), `kCustomUiProfiles` |
| **New Amp #63+** | `kUiCustomAmpCount`, `g_custom_ui_descs`, `nam_hook.cpp` (model mapping), Asset system |
| **Custom artwork** | Asset system (ext4/PNG patch), `LockScreenLogo` path override |
| **Rename FW to 2.8.0** | `Evil` (offsets `0x155ce48`, `0x155ce7c`) |
| **New Global Setting / UI tweak** | `core/global_settings_patch.h`, `0x185e891` (QML payload) |
| **MIDI/Looper hook** | `airAssignments::Midi` QML files, `LooperController` logic, `/usr/Evil/Assignments/*.qml` |
