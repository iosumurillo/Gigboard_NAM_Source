// trampoline_wake.S -- Ultra-compact (~780 B) Evil R+E cave veneer table.
// Forwards all 28 Evil custom-FX detours to `g_fx_dispatch_table` inside
// `libnam_hook.so` (which holds unlimited .text/.bss space for all 11+ custom FX).
// Preserves exact entry offsets (+0x08..+0x148) expected by core/elf_patch.c kDetours.

    .syntax unified
    .arm
    .text
    .global _start

_start:
    nop                                // +0x00 (unused)
    nop                                // +0x04 (unused)
    b v_modfac_dispatch                // +0x08: [0]  ModFac_construct @ 0x1e88ac
    b v_dspreg_loop1                   // +0x0c: [1]  DSPRegistry loop 1 @ 0x5d8cc4
    b v_dspreg_loop2                   // +0x10: [2]  DSPRegistry loop 2 @ 0x5d8fb8
    b v_modmenu_push                   // +0x14: [3]  Modulation menu @ 0x5a048
    b v_fxmap_add                      // +0x18: [4]  FX name->ID+cat map @ 0x5bd9ec
    b v_fxdir_add                      // +0x1c: [5]  FX block dir map @ 0x5c354c
    b v_allfx_push                     // +0x20: [6]  g_all_fx_names @ 0x5e8884
    b v_name_7a0dc                     // +0x24: [7]  name_tbl1[r3] @ 0x7a0dc
    b v_name_a0cb4                     // +0x28: [8]  name_tbl1[r3] bounds @ 0xa0cb4
    b v_tag_loop                       // +0x2c: [9]  tag_tbl loop @ 0x3b44e0
    b v_tag_load                       // +0x30: [10] tag_tbl[r10] load @ 0x3b4abc
    b v_fx_ui_desc                     // +0x34: [11] ui_desc_tbl @ 0x3ec9c4 / 0x3ed6ec
    b v_fx_qml                         // +0x38: [12] qml_tbl @ 0x3eca0c / 0x3ed734
    b v_fx_flag_3ee                    // +0x3c: [13] flag_tbl @ 0x3ee7e4
    b v_fx_flag_3ef                    // +0x40: [14] flag_tbl @ 0x3ef764
    b v_dspmod_activate                // +0x44: [15] DSPModule activate @ 0x3a5f30
    b v_dspmod_3aaa68                  // +0x48: [16] DSPModule preset apply @ 0x3aaa68
    b v_dspmod_3abd84                  // +0x4c: [17] DSPModule cleanup @ 0x3abd84
    b v_unk8d28_loop                   // +0x50: [18] unk_8d28 loop @ 0x3b69d8
    b v_unk8d28_load                   // +0x54: [19] unk_8d28 load @ 0x3b69f8
    b v_unk9418_loop                   // +0x58: [20] unk_9418 loop @ 0x3c2314
    b v_unk9418_load                   // +0x5c: [21] unk_9418 load @ 0x3c2334

    // +0x60: .bss slot holding pointer to libnam_hook.so's g_fx_dispatch_table
hdr_dispatch_tbl_slot:
    .word 0                            // +0x60 (patched by elf_patch.c -> alloc.bss_vaddr)
    .space 28                          // +0x64..+0x7c (reserved)

    b v_dspmod_3a653c                  // +0x80: [22] DSPModule slot assign @ 0x3a653c
    b v_proxy_engine_switch            // +0x84: [23] selectActiveEngine @ 0x3d47b0
    .space 36                          // +0x88..+0xa8 (reserved)

    b v_delmenu_push                   // +0xac: [24] Reverb/Delay menu @ 0x05a194
    b v_dynmenu_push                   // +0xb0: [25] Eq/Dynamics menu @ 0x059e7c
    .space 144                         // +0xb4..+0x140 (reserved)

    b v_pg_attach_load                 // +0x144: [26] ParamGroup attach load @ 0x3d26cc
    b v_pg_attached_flag               // +0x148: [27] m_groupAttached guard @ 0x3d2720

// Every Evil detour site enters via `movw/movt ip; bx/blx ip`, so ip (r12) is dead.
.macro VENEER label, idx
\label:
    ldr ip, hdr_dispatch_tbl_slot
    ldr ip, [ip]
    ldr ip, [ip, #(\idx * 4)]
    bx ip
.endm

VENEER v_modfac_dispatch,      0
VENEER v_dspreg_loop1,         1
VENEER v_dspreg_loop2,         2
VENEER v_modmenu_push,         3
VENEER v_fxmap_add,            4
VENEER v_fxdir_add,            5
VENEER v_allfx_push,           6
VENEER v_name_7a0dc,           7
VENEER v_name_a0cb4,           8
VENEER v_tag_loop,             9
VENEER v_tag_load,            10
VENEER v_fx_ui_desc,          11
VENEER v_fx_qml,              12
VENEER v_fx_flag_3ee,         13
VENEER v_fx_flag_3ef,         14
VENEER v_dspmod_activate,     15
VENEER v_dspmod_3aaa68,       16
VENEER v_dspmod_3abd84,       17
VENEER v_unk8d28_loop,        18
VENEER v_unk8d28_load,        19
VENEER v_unk9418_loop,        20
VENEER v_unk9418_load,        21
VENEER v_dspmod_3a653c,       22
VENEER v_proxy_engine_switch, 23
VENEER v_delmenu_push,        24
VENEER v_dynmenu_push,        25
VENEER v_pg_attach_load,      26
VENEER v_pg_attached_flag,    27
