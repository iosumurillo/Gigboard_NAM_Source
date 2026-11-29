/* launcher_script.h -- C port of the old Python pipeline's
 * build_launcher_script(), the gonk_env-present ("hijack applied") branch
 * only -- that's the only branch the old pipeline's main() ever exercised,
 * and the only one this GUI pipeline needs (it always patches a real
 * hijack, never produces a diagnostic-only/no-hook image).
 */
#ifndef NAM_GUI_LAUNCHER_SCRIPT_H
#define NAM_GUI_LAUNCHER_SCRIPT_H

#include <stdbool.h>
#include <stddef.h>

/* `stock_script_text` is the stock /usr/Evil/Scripts/evil launcher script,
 * NUL-terminated. `hook_slot_addr_hex` is the NAM_HOOK_SLOT_GONK_ADDR value
 * as a "0x..."-style string (see ElfPatchResult.hook_slot_addr).
 * `hook_slot_v2_addr_hex` is the same for the optional Anxiety OD V2 hijack
 * (NAM_HOOK_SLOT_GONK_V2_ADDR) -- pass NULL to skip it (2-instance mode).
 * `hook_slot_amp_addr_hex` is the same for the Marshall JCM800 Bright hijack
 * (NAM_HOOK_SLOT_AMP_ADDR) -- pass NULL to skip it.
 * *out is malloc'd, NUL-terminated -- caller frees it. Returns false (with a
 * reason in err) if the stock script's expected exec line isn't found
 * exactly once (refuse-on-mismatch, same as the Python original). */
bool nam_build_launcher_script(const char* stock_script_text, const char* hook_slot_addr_hex,
                                const char* hook_slot_v2_addr_hex, const char* hook_slot_amp_addr_hex,
                                const char* hook_slot_cab_addr_hex, const char* hook_slot_ir_addr_hex,
                                const char* hook_slot_ui_desc_addr_hex, const char* hook_slot_ui_tag_addr_hex,
                                const char* hook_slot_wake_chorus_addr_hex,
                                const char* hook_slot_wake_ui_desc_addr_hex,
                                const char* hook_slot_rockstar_chorus_addr_hex,
                                const char* hook_slot_spacetape_addr_hex,
                                const char* hook_slot_delay2290_addr_hex,
                                const char* hook_slot_memorybbd_addr_hex,
                                const char* hook_slot_hyperluminal_addr_hex,
                                char** out, char* err, size_t err_size);

#endif
