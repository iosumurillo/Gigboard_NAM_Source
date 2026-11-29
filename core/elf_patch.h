/* elf_patch.h -- C port of patch/patch_gonkulator.py: repoint Anxiety OD
 * engine object's process() vtable slot at an injected trampoline.
 *
 * See patch_gonkulator.py's own docstring for the full reverse-engineering
 * rationale -- this port carries none of that narrative, just the same
 * struct-level phdr edits and the same refuse-on-mismatch sanity guards
 * (wrong vtable slot value, wrong segment layout, non-zero "dead space").
 */
#ifndef NAM_GUI_ELF_PATCH_H
#define NAM_GUI_ELF_PATCH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct
{
  uint32_t hook_slot_addr; /* pass to the launcher script as NAM_HOOK_SLOT_GONK_ADDR */
  uint32_t trampoline_vaddr;
} ElfPatchResult;

/* Patches `data` (data_len bytes, a stock Evil binary loaded into memory --
 * modified IN PLACE, so pass a copy if the original must survive) to
 * repoint the AnxietyOD engine vtable's process() slot (engine_vtable +
 * PROCESS_SLOT*4) at a trampoline built from `tramp` (must be exactly 32
 * bytes -- see trampoline_gonk.S). `orig_fn` is both the value the slot
 * must already hold (sanity guard) and the trampoline's fallback target.
 *
 * On success, fills `result` and returns true. On any sanity-check failure
 * (wrong binary / wrong --model / already patched / unexpected layout),
 * writes a human-readable reason into err (up to err_size bytes) and
 * returns false -- same refuse-rather-than-guess behavior as the Python
 * original, never a partial/corrupt patch. */
bool nam_elf_patch_gonkulator(uint8_t* data, size_t data_len, const uint8_t tramp[32], uint32_t engine_vtable,
                               uint32_t orig_fn, uint32_t slot_idx, ElfPatchResult* result, char* err, size_t err_size);

typedef struct
{
  uint32_t ui_desc_slot_addr; /* pass as NAM_HOOK_SLOT_UI_DESC_ADDR */
  uint32_t ui_tag_slot_addr;  /* pass as NAM_HOOK_SLOT_UI_TAG_ADDR */
  uint32_t stub_vaddr;
} AmpUiPatchResult;

/* Injects the custom UI descriptor/tag resolver stub into Evil's R+E code
 * cave, allocates two 4-byte BSS slots in the R+W segment, and rewires the
 * four verified Amp1/Amp2 UI descriptor and tag lookup sites (0x3ece34,
 * 0x3ed2f0, 0x3ece98, 0x3ed354). Refuses cleanly without mutating `data` if
 * any call site holds unexpected instructions or the cave is too small. */
bool nam_elf_patch_amp_ui(uint8_t* data, size_t data_len, const uint8_t* stub_bin, size_t stub_len,
                          AmpUiPatchResult* result, char* err, size_t err_size);

typedef struct
{
  uint32_t process_slot_addr;              /* pass as NAM_HOOK_SLOT_WAKE_CHORUS_ADDR */
  uint32_t ui_desc_slot_addr;              /* pass as NAM_HOOK_SLOT_WAKE_UI_DESC_ADDR */
  uint32_t rockstar_process_slot_addr;     /* pass as NAM_HOOK_SLOT_ROCKSTAR_CHORUS_ADDR */
  uint32_t spacetape_process_slot_addr;    /* pass as NAM_HOOK_SLOT_SPACETAPE_ADDR */
  uint32_t delay2290_process_slot_addr;    /* pass as NAM_HOOK_SLOT_DELAY2290_ADDR */
  uint32_t memorybbd_process_slot_addr;    /* pass as NAM_HOOK_SLOT_MEMORYBBD_ADDR */
  uint32_t hyperluminal_process_slot_addr; /* pass as NAM_HOOK_SLOT_HYPERLUMINAL_ADDR */
  uint32_t stub_vaddr;
  uint32_t dspmodule_vtable_vaddr;
  uint32_t engine_vtable_vaddr;
  uint32_t rockstar_dspmodule_vtable_vaddr;
  uint32_t rockstar_engine_vtable_vaddr;
} WakeChorusPatchResult;

/* Injects the additive Wake Chorus (FX_ID 168, ModFac 92) stub + cloned
 * DSPModule<Chorus> & ChorusEngine vtables into Evil's R+E code cave and
 * rewires the verified ModFac / DSPRegistry / UI / QML / Flag / Category
 * dispatch sites without altering stock Chorus (FX_ID 71) or any 0..167 FX. */
bool nam_elf_patch_wake_chorus(uint8_t* data, size_t data_len, const uint8_t* stub_bin, size_t stub_len,
                               WakeChorusPatchResult* result, char* err, size_t err_size);

#endif
