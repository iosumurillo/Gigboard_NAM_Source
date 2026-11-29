// trampoline_wake.S -- Ultra-compact ARMv7-A stub + lazy .bss vtable cloner for 6 pedals
// on HeadRush Gigboard 2.7 (`Evil`), fitting inside remaining ~3300 B R+E cave:
//   FX_ID 168 / ModFac 92 : Wake Chorus   (Chorus template 71)
//   FX_ID 169 / ModFac 93 : RockStar      (Chorus template 71)
//   FX_ID 170 / ModFac 94 : Space Tape    (Tape Echo template 97)
//   FX_ID 171 / ModFac 95 : 2290 Dynamic  (Dyn Delay template 105)
//   FX_ID 172 / ModFac 96 : Memory BBD    (BBD Delay template 103)
//   FX_ID 173 / ModFac 97 : Hyper Luminal (DynIII Comp template 13)
//
// Assembled to flat raw binary blobs/trampoline_wake.bin via:
//   arm-buildroot-linux-gnueabihf-as -mfpu=neon-vfpv4 -mfloat-abi=hard \
//       patch/trampoline_wake.S -o trampoline_wake.o
//   arm-buildroot-linux-gnueabihf-objcopy -O binary trampoline_wake.o blobs/trampoline_wake.bin

    .syntax unified
    .arm
    .text
    .global _start

_start:
    b wake_process_trampoline          // +0x00: [0]  WakeChorusEngine::process (vtable[8])
    b wake_slot19_trampoline           // +0x04: [1]  DSPModule<WakeChorus>::create (vtable[19])
    b stub_modfac_dispatch             // +0x08: [2]  ModFac_construct @ 0x1e88ac
    b stub_dspreg_loop1                // +0x0c: [3]  DSPRegistry loop 1 @ 0x5d8cc4
    b stub_dspreg_loop2                // +0x10: [4]  DSPRegistry loop 2 @ 0x5d8fb8
    b stub_modmenu_push                // +0x14: [5]  Modulation menu vector @ 0x5a048
    b stub_fxmap_add                   // +0x18: [6]  FX name->ID+cat map @ 0x5bd9ec
    b stub_fxdir_add                   // +0x1c: [7]  FX block dir map @ 0x5c354c
    b stub_allfx_push                  // +0x20: [8]  g_all_fx_names epilogue @ 0x5e8884
    b stub_name_7a0dc                  // +0x24: [9]  name_tbl1[r3] @ 0x7a0dc
    b stub_name_a0cb4                  // +0x28: [10] name_tbl1[r3] bounds @ 0xa0cb4
    b stub_tag_loop                    // +0x2c: [11] tag_tbl name loop @ 0x3b44e0
    b stub_tag_load                    // +0x30: [12] tag_tbl[r10] load @ 0x3b4abc
    b stub_fx_ui_desc                  // +0x34: [13] ui_desc_tbl @ 0x3ec9c4 / 0x3ed6ec
    b stub_fx_qml                      // +0x38: [14] qml_tbl @ 0x3eca0c / 0x3ed734
    b stub_fx_flag_3ee                 // +0x3c: [15] flag_tbl @ 0x3ee7e4
    b stub_fx_flag_3ef                 // +0x40: [16] flag_tbl @ 0x3ef764
    b stub_dspmod_activate             // +0x44: [17] DSPModule activate @ 0x3a5f30
    b stub_dspmod_3aaa68               // +0x48: [18] DSPModule preset apply guard @ 0x3aaa68
    b stub_dspmod_3abd84               // +0x4c: [19] DSPModule cleanup/reset guard @ 0x3abd84
    b stub_unk8d28_loop                // +0x50: [20] unk_8d28 name loop @ 0x3b69d8
    b stub_unk8d28_load                // +0x54: [21] unk_8d28[r6] load @ 0x3b69f8
    b stub_unk9418_loop                // +0x58: [22] unk_9418 name loop @ 0x3c2314
    b stub_unk9418_load                // +0x5c: [23] unk_9418[r4] load @ 0x3c2334

    // Wake Chorus (FX_ID 168, ModFac 92) header words (+0x60..+0x7c)
hdr_hook_slot_wake_chorus:     .word 0 // +0x60
hdr_hook_slot_fx_ui_desc:      .word 0 // +0x64
hdr_wake_dspmodule_vt:         .word 0 // +0x68
hdr_wake_engine_vt:            .word 0 // +0x6c
hdr_modfac_sentinel:           .word 0 // +0x70
hdr_modfac_92:                 .word 92 // +0x74
hdr_wake_dspmodule_ptr_slot:   .word 0 // +0x78
hdr_str_wake_chorus_offset:    .word (str_wake_chorus - _start) // +0x7c

    b stub_dspmod_3a653c               // +0x80: [24] DSPModule slot assign @ 0x3a653c
    b stub_proxy_engine_switch         // +0x84: [25] PatchEngine::selectActiveEngine tail @ 0x3d47b0
    b rockstar_process_trampoline      // +0x88: [26] RockStarEngine::process (vtable[8])
    b rockstar_slot19_trampoline       // +0x8c: [27] DSPModule<RockStar>::create (vtable[19])

    // RockStar (FX_ID 169, ModFac 93) header words (+0x90..+0xa8)
hdr_hook_slot_rockstar_chorus: .word 0 // +0x90
hdr_rockstar_dspmodule_vt:     .word 0 // +0x94
hdr_rockstar_engine_vt:        .word 0 // +0x98
hdr_modfac_sentinel_rs:        .word 0 // +0x9c
hdr_modfac_93:                 .word 93 // +0xa0
hdr_str_rs_sentinel:           .word 0 // +0xa4
hdr_str_rockstar_offset:       .word (str_rockstar - _start) // +0xa8

    // Additive Delay + Hyper Luminal veneers (+0xac..+0xd0)
    b stub_delmenu_push                // +0xac: [28] Reverb/Delay menu vector @ 0x05a194
    b stub_dynmenu_push                // +0xb0: [29] Eq/Dynamics menu vector @ 0x059e7c
    b spacetape_process_trampoline     // +0xb4: [30] SpaceTapeEngine::process (vtable[8])
    b spacetape_slot19_trampoline      // +0xb8: [31] DSPModule<SpaceTape>::create (vtable[19])
    b delay2290_process_trampoline     // +0xbc: [32] Delay2290Engine::process (vtable[8])
    b delay2290_slot19_trampoline      // +0xc0: [33] DSPModule<Delay2290>::create (vtable[19])
    b memorybbd_process_trampoline     // +0xc4: [34] MemoryBBDEngine::process (vtable[8])
    b memorybbd_slot19_trampoline      // +0xc8: [35] DSPModule<MemoryBBD>::create (vtable[19])
    b hyperluminal_process_trampoline  // +0xcc: [36] HyperLuminalEngine::process (vtable[8])
    b hyperluminal_slot19_trampoline   // +0xd0: [37] DSPModule<HyperLuminal>::create (vtable[19])

    // Space Tape (FX_ID 170, ModFac 94) header words (+0xd4..+0xec)
hdr_hook_slot_spacetape:       .word 0 // +0xd4
hdr_spacetape_dspmodule_vt:    .word 0 // +0xd8
hdr_spacetape_engine_vt:       .word 0 // +0xdc
hdr_modfac_sentinel_st:        .word 0 // +0xe0
hdr_modfac_94:                 .word 94 // +0xe4
hdr_str_st_sentinel:           .word 0 // +0xe8
hdr_str_spacetape_offset:      .word (str_spacetape - _start) // +0xec

    // 2290 Dynamic (FX_ID 171, ModFac 95) header words (+0xf0..+0x108)
hdr_hook_slot_delay2290:       .word 0 // +0xf0
hdr_delay2290_dspmodule_vt:    .word 0 // +0xf4
hdr_delay2290_engine_vt:       .word 0 // +0xf8
hdr_modfac_sentinel_d2:        .word 0 // +0xfc
hdr_modfac_95:                 .word 95 // +0x100
hdr_str_d2_sentinel:           .word 0 // +0x104
hdr_str_delay2290_offset:      .word (str_delay2290 - _start) // +0x108

    // Memory BBD (FX_ID 172, ModFac 96) header words (+0x10c..+0x124)
hdr_hook_slot_memorybbd:       .word 0 // +0x10c
hdr_memorybbd_dspmodule_vt:    .word 0 // +0x110
hdr_memorybbd_engine_vt:       .word 0 // +0x114
hdr_modfac_sentinel_mb:        .word 0 // +0x118
hdr_modfac_96:                 .word 96 // +0x11c
hdr_str_mb_sentinel:           .word 0 // +0x120
hdr_str_memorybbd_offset:      .word (str_memorybbd - _start) // +0x124

    // Hyper Luminal (FX_ID 173, ModFac 97) header words (+0x128..+0x140)
hdr_hook_slot_hyperluminal:    .word 0 // +0x128
hdr_hyperluminal_dspmodule_vt: .word 0 // +0x12c
hdr_hyperluminal_engine_vt:    .word 0 // +0x130
hdr_modfac_sentinel_hl:        .word 0 // +0x134
hdr_modfac_97:                 .word 97 // +0x138
hdr_str_hl_sentinel:           .word 0 // +0x13c
hdr_str_hyperluminal_offset:   .word (str_hyperluminal - _start) // +0x140
    b stub_pg_attach_load              // +0x144: [38] PatchEngine ParamGroup attach load @ 0x3d26cc
    b stub_pg_attached_flag            // +0x148: [39] PatchEngine m_groupAttached OOB guard @ 0x3d2720

// =====================================================================
// [3] Compact DSPRegistry loop 1 (table-driven over 6 hdr_modfac_* blocks)
// Uses ONLY r0, r2, r3, ip on stock iterations (preserves r4..r9, sl, fp).
// =====================================================================
stub_dspreg_loop1:
    adr r0, loop1_mf_w_off
    adr ip, _start
    mov r2, #0                     // idx 0..5
1:
    ldrb r3, [r0, r2]
    add r3, ip, r3, lsl #2         // &hdr_modfac_(92+idx)
    cmp r6, r3
    beq 2f
    add r2, r2, #1
    cmp r2, #6
    bne 1b

    ldr r3, addr_modfac_tbl_end
    cmp r6, r3
    ldrne pc, addr_dspreg_loop1_body
    mov r2, #0                     // start custom idx 0 (ModFac 92)
    b 3f
2:
    cmp r2, #5
    ldreq pc, addr_dspreg_loop1_exit
    add r2, r2, #1                 // advance to next custom idx (1..5)
3:
    ldrb r3, [r0, r2]
    add r3, ip, r3, lsl #2         // r3 = &hdr_modfac_(92+next_idx)
    sub r6, r3, #4                 // hdr_modfac_sentinel_* (r6)
    add r8, r3, #4                 // hdr_str_*_sentinel / slot (r8)
    mov r7, #56
    ldr ip, hdr_wake_dspmodule_ptr_slot
    mla r7, r2, r7, ip             // slot + 56 * next_idx
    mov r2, #4
10:
    ldr r3, [r7]
    cmp r3, #0
    cmpne r3, sl
    beq 11f
    add r7, r7, #8
    subs r2, r2, #1
    bne 10b
    sub r7, r7, #8
11:
    str sl, [r7]
    ldr pc, addr_dspreg_loop1_body

loop1_mf_w_off:
    .byte (hdr_modfac_92 - _start) / 4
    .byte (hdr_modfac_93 - _start) / 4
    .byte (hdr_modfac_94 - _start) / 4
    .byte (hdr_modfac_95 - _start) / 4
    .byte (hdr_modfac_96 - _start) / 4
    .byte (hdr_modfac_97 - _start) / 4
    .balign 4

// =====================================================================
// Engine::process & DSPModule::slot[19] dispatch + lazy .bss vtable cloner
// =====================================================================
.macro PROC_TRAMP label, slot_hdr, orig_addr
\label:
    ldr ip, \slot_hdr
    ldr ip, [ip]
    cmp ip, #0
    bxne ip
    ldr pc, \orig_addr
.endm

PROC_TRAMP wake_process_trampoline,         hdr_hook_slot_wake_chorus,     addr_orig_chorus_process
PROC_TRAMP rockstar_process_trampoline,     hdr_hook_slot_rockstar_chorus, addr_orig_chorus_process
PROC_TRAMP spacetape_process_trampoline,    hdr_hook_slot_spacetape,       addr_orig_tapeecho_process
PROC_TRAMP delay2290_process_trampoline,    hdr_hook_slot_delay2290,       addr_orig_dyndelay_process
PROC_TRAMP memorybbd_process_trampoline,    hdr_hook_slot_memorybbd,       addr_orig_bbddelay_process
PROC_TRAMP hyperluminal_process_trampoline, hdr_hook_slot_hyperluminal,    addr_orig_dyn3comp_process

wake_slot19_trampoline:         mov ip, #0; b common_slot19_tramp
rockstar_slot19_trampoline:     mov ip, #1; b common_slot19_tramp
spacetape_slot19_trampoline:    mov ip, #2; b common_slot19_tramp
delay2290_slot19_trampoline:    mov ip, #3; b common_slot19_tramp
memorybbd_slot19_trampoline:    mov ip, #4; b common_slot19_tramp
hyperluminal_slot19_trampoline: mov ip, #5; b common_slot19_tramp

clone_vtable_if_zero:
    push {r4, r5, lr}
    ldr r4, [r0, r3]
    cmp r4, ip
    popeq {r4, r5, pc}
    sub r4, r1, #36
    sub r5, r0, #36
1:
    ldr lr, [r4], #4
    str lr, [r5], #4
    subs r2, r2, #1
    bne 1b
    str ip, [r0, r3]
    pop {r4, r5, pc}

common_slot19_tramp:
    push {r4, r5, r6, lr}
    sub sp, sp, #8
    mov r4, r0
    mov r6, ip
    ldr r5, [sp, #24]
    str r5, [sp, #0]
    adr ip, orig_slot19_tbl
    ldr ip, [ip, r6, lsl #2]
    blx ip
    ldr r3, [r4, #0x270]
    cmp r3, #0
    beq 1f
    adr r2, eng_vt_hdr_w_tbl
    ldrb r2, [r2, r6]
    adr r0, _start
    ldr r0, [r0, r2, lsl #2]
    adr r1, stock_eng_vt_tbl
    ldr r1, [r1, r6, lsl #2]
    mov r2, #35
    mov r3, #32
    adr ip, proc_tramp_off_tbl
    ldrb ip, [ip, r6]
    adr r5, wake_process_trampoline
    add ip, r5, ip, lsl #2
    bl clone_vtable_if_zero
    ldr r3, [r4, #0x270]
    str r0, [r3]
1:
    add sp, sp, #8
    pop {r4, r5, r6, pc}

// [2] ModFac_construct @ 0x1e88ac: dispatch custom 92..97 or stock 0..91
stub_modfac_dispatch:
    sub r2, r1, #92
    cmp r2, #5
    bls modfac_custom
    cmp r1, #91
    ldrls ip, addr_modfac_jump_table
    ldrls pc, [ip, r1, lsl #2]
    ldr pc, addr_modfac_default

modfac_custom:
    push {r4, r5, r6, lr}
    mov r4, r1
    mov r0, #640
    ldr ip, addr_Znwj
    blx ip
    mov r11, r0
    sub r5, r4, #92
    adr r3, modfac_rtti_tbl
    ldr r1, [r3, r5, lsl #2]
    ldr r3, addr_vtable_base
    str r3, [r0]
    ldr ip, addr_base_ctor
    blx ip

    adr r2, dsp_vt_hdr_w_tbl
    ldrb r2, [r2, r5]
    adr r0, _start
    ldr r0, [r0, r2, lsl #2]
    adr r1, stock_dsp_vt_tbl
    ldr r1, [r1, r5, lsl #2]
    mov r2, #38
    mov r3, #76
    adr ip, slot19_tramp_off_tbl
    ldrb ip, [ip, r5]
    adr r6, wake_slot19_trampoline
    add ip, r6, ip, lsl #2
    bl clone_vtable_if_zero
    mov r1, r0
    pop {r4, r5, r6, lr}
    ldr pc, addr_modfac_tail

dsp_vt_hdr_w_tbl:
    .byte (hdr_wake_dspmodule_vt - _start) / 4
    .byte (hdr_rockstar_dspmodule_vt - _start) / 4
    .byte (hdr_spacetape_dspmodule_vt - _start) / 4
    .byte (hdr_delay2290_dspmodule_vt - _start) / 4
    .byte (hdr_memorybbd_dspmodule_vt - _start) / 4
    .byte (hdr_hyperluminal_dspmodule_vt - _start) / 4
    .balign 4
eng_vt_hdr_w_tbl:
    .byte (hdr_wake_engine_vt - _start) / 4
    .byte (hdr_rockstar_engine_vt - _start) / 4
    .byte (hdr_spacetape_engine_vt - _start) / 4
    .byte (hdr_delay2290_engine_vt - _start) / 4
    .byte (hdr_memorybbd_engine_vt - _start) / 4
    .byte (hdr_hyperluminal_engine_vt - _start) / 4
    .balign 4
slot19_tramp_off_tbl:
    .byte (wake_slot19_trampoline - wake_slot19_trampoline) / 4
    .byte (rockstar_slot19_trampoline - wake_slot19_trampoline) / 4
    .byte (spacetape_slot19_trampoline - wake_slot19_trampoline) / 4
    .byte (delay2290_slot19_trampoline - wake_slot19_trampoline) / 4
    .byte (memorybbd_slot19_trampoline - wake_slot19_trampoline) / 4
    .byte (hyperluminal_slot19_trampoline - wake_slot19_trampoline) / 4
    .balign 4
proc_tramp_off_tbl:
    .byte (wake_process_trampoline - wake_process_trampoline) / 4
    .byte (rockstar_process_trampoline - wake_process_trampoline) / 4
    .byte (spacetape_process_trampoline - wake_process_trampoline) / 4
    .byte (delay2290_process_trampoline - wake_process_trampoline) / 4
    .byte (memorybbd_process_trampoline - wake_process_trampoline) / 4
    .byte (hyperluminal_process_trampoline - wake_process_trampoline) / 4
    .balign 4

modfac_rtti_tbl:
    .word 0x017dc7a8, 0x017dc7a8, 0x017dcba8, 0x017dcb08, 0x017dca88, 0x017dcae8
stock_dsp_vt_tbl:
    .word 0x017de434, 0x017de434, 0x017df634, 0x017df364, 0x017df124, 0x017df2d4
stock_eng_vt_tbl:
    .word 0x017eba54, 0x017eba54, 0x017eebec, 0x017eeaf0, 0x017ee9f0, 0x017eea70
orig_slot19_tbl:
    .word 0x00289de8, 0x00289de8, 0x00294fd0, 0x00292b48, 0x002932e8, 0x00297530

addr_orig_chorus_process:   .word 0x002df3c0
addr_orig_tapeecho_process: .word 0x002e9558
addr_orig_dyndelay_process: .word 0x002e5800
addr_orig_bbddelay_process: .word 0x002e6438
addr_orig_dyn3comp_process: .word 0x002eca60
addr_modfac_jump_table:     .word 0x001e88b8
addr_modfac_default:        .word 0x001ea3c0
addr_Znwj:                  .word 0x00017638
addr_vtable_base:           .word 0x015cbfc8
addr_base_ctor:             .word 0x00458980
addr_modfac_tail:           .word 0x001e8a48
addr_modfac_tbl_end:        .word 0x02d1d5ac
addr_dspreg_loop1_body:     .word 0x005d8cd0
addr_dspreg_loop1_exit:     .word 0x005d8ddc

// =====================================================================
// [4] DSPRegistry loop 2 @ 0x5d8fb8: insert all 6 names into Type/Action sets
// =====================================================================
stub_dspreg_loop2:
    push {r4, lr}
    mov r4, #0
1:
    mov r0, r4
    bl load_fx_name_r0_idx
    add r0, sp, #256               // caller sp+248
    ldr ip, addr_stdstr_ctor
    blx ip
    add r1, sp, #256
    add r0, sp, #92                // caller sp+84
    ldr ip, addr_set_insert_str
    blx ip
    add r1, sp, #256
    add r0, sp, #96                // caller sp+88
    ldr ip, addr_set_insert_str
    blx ip
    add r0, sp, #256
    ldr ip, addr_stdstr_dtor
    blx ip
    add r4, r4, #1
    cmp r4, #6
    bne 1b

    add r9, r9, #6
    ldr r1, addr_str_AMP
    add r0, sp, #256
    pop {r4, pc}

// [5] Modulation (0..1), [28] Reverb/Delay (2..4), [29] Eq/Dynamics (5..5)
stub_modmenu_push:
    push {r4, r5, r6, r7, lr}
    sub sp, sp, #28                // +48 total
    add r5, sp, #164               // caller sp+116
    add r6, sp, #392               // caller sp+344
    mov r0, #0
    mov r7, #2
    b catmenu_push_common

stub_delmenu_push:
    push {r4, r5, r6, r7, lr}
    sub sp, sp, #28                // +48 total
    add r5, sp, #152               // caller sp+104
    add r6, sp, #428               // caller sp+380
    mov r0, #2
    mov r7, #5
    b catmenu_push_common

stub_dynmenu_push:
    push {r4, r5, r6, r7, lr}
    sub sp, sp, #28                // +48 total
    add r5, sp, #176               // caller sp+128
    add r6, sp, #356               // caller sp+308
    mov r0, #5
    mov r7, #6

catmenu_push_common:
    mov r4, r1
1:
    cmp r0, r7
    bge 2f
    push {r0, r3}
    bl push_name_to_r5
    pop {r0, r3}
    add r0, r0, #1
    b 1b
2:
    mov r0, r6
    mov r1, r4
    mov r2, r5
    ldr ip, addr_catmap_insert
    blx ip
    add sp, sp, #28
    pop {r4, r5, r6, r7, pc}

push_name_to_r5:
    push {r4, lr}
    sub sp, sp, #32
    bl load_fx_name_r0_idx
    mov r0, sp
    ldr ip, addr_cxx11_str_ctor
    blx ip
    mov r0, r5
    ldr r1, [r5, #4]
    mov r2, sp
    ldr ip, addr_vec_realloc_insert
    blx ip
    add sp, sp, #32
    pop {r4, pc}

load_fx_name_r0_idx:
    adr r1, custom_name_off_tbl
    ldrb r0, [r1, r0]
    add r1, r1, r0
    bx lr

// [8] g_all_fx_names epilogue @ 0x5e8884: append all 6 custom names to r8
stub_allfx_push:
    push {r0, r1, r2, r3, r4, r5, lr}
    sub sp, sp, #20
    mov r5, r8
    mov r4, #0
1:
    mov r0, r4
    bl push_name_to_r5
    add r4, r4, #1
    cmp r4, #6
    bne 1b
    add sp, sp, #20
    pop {r0, r1, r2, r3, r4, r5, lr}
    add sp, sp, #36
    ldrd r4, r5, [sp]
    ldrd r6, r7, [sp, #8]
    ldr pc, addr_allfx_epilogue_cont

// [6] FX name->(id,cat) map @ 0x5bd9ec: Chorus (71,7) + 6 custom FX (OOB-safe r7=168 guard!)
stub_fxmap_add:
    push {r4, r5, r6, r7, r8, r9, lr}
    sub sp, sp, #12                // +40 total
    ldr r6, [sp, #40]
    ldr r7, [sp, #44]
    str r6, [sp, #0]
    str r7, [sp, #4]
    mov r0, r4
    ldr ip, addr_fxmap_insert
    blx ip

    mov r5, #0
1:
    mov r0, r5
    bl load_fx_name_r0_idx
    add r0, sp, #40
    add r0, r0, #864
    ldr ip, addr_cxx11_str_ctor
    blx ip

    ldr r8, [r4, #120]
    ldr r6, [r8, #(168 * 4)]
    mov r3, #0
    str r3, [r8, #(168 * 4)]

    adr r2, fx_cat_tbl
    ldrb r0, [r2, r5]
    str r0, [sp, #0]
    mov r2, #168                   // OOB-safe guard slot 168
    str r2, [sp, #4]
    mov r3, #56
    mul r3, r5, r3                 // slot_off = 56 * idx
    add r2, r3, #32                // proxy_vec
    ldr r0, hdr_wake_dspmodule_ptr_slot
    add r2, r0, r2
    adr r9, fx_cat_bss_tbl
    ldr r3, [r9, r5, lsl #2]
    mov r0, r4
    add r1, sp, #40
    add r1, r1, #864
    ldr ip, addr_fxmap_insert
    blx ip

    ldr r8, [r4, #120]
    ldr r3, [r8, #(168 * 4)]
    str r6, [r8, #(168 * 4)]
    mov r2, #56
    mul r0, r5, r2
    add r0, r0, #44                // param_group_ptr
    ldr r7, hdr_wake_dspmodule_ptr_slot
    str r3, [r7, r0]

    add r5, r5, #1
    cmp r5, #6
    bne 1b

    add r3, sp, #40
    ldr r0, [r3, #0x360]
    add sp, sp, #12
    pop {r4, r5, r6, r7, r8, r9, pc}

// [7] FX block preset directories @ 0x5c354c: "Chorus/" + 6 custom dirs
stub_fxdir_add:
    push {r4, r5, r6, r7, r8, lr}
    sub sp, sp, #16                // +40 total
    mov r4, r0
    str r5, [sp, #0]
    add r2, sp, #40
    add r2, r2, #864
    ldr ip, addr_fxdir_insert
    blx ip

    mov r6, #0
    adr r7, fx_cat_bss_tbl
    adr r8, fx_dir_off_tbl
1:
    ldrb r1, [r8, r6]
    add r1, r8, r1
    mov r0, r5
    ldr ip, addr_cxx11_str_ctor
    blx ip

    mov r2, #56
    mul r2, r6, r2
    add r2, r2, #32
    ldr r0, hdr_wake_dspmodule_ptr_slot
    add r0, r0, r2
    ldr r1, [r7, r6, lsl #2]
    add r2, sp, #40
    add r2, r2, #864
    add r3, sp, #40
    add r3, r3, #840
    str r5, [sp, #0]
    ldr ip, addr_fxdir_insert
    blx ip

    add r6, r6, #1
    cmp r6, #6
    bne 1b

    add sp, sp, #16
    pop {r4, r5, r6, r7, r8, pc}

fx_cat_bss_tbl:
    .word 0x0312cf40, 0x0312cf40, 0x0312d578, 0x0312cc2c, 0x0312cc00, 0x0312d038
fx_cat_tbl:
    .byte 7, 7, 11, 15, 11, 8
    .balign 4

fx_dir_off_tbl:
    .byte (str_wake_chorus_dir - fx_dir_off_tbl)
    .byte (str_rockstar_dir - fx_dir_off_tbl)
    .byte (str_spacetape_dir - fx_dir_off_tbl)
    .byte (str_delay2290_dir - fx_dir_off_tbl)
    .byte (str_memorybbd_dir - fx_dir_off_tbl)
    .byte (str_hyperluminal_dir - fx_dir_off_tbl)

str_wake_chorus_dir:       .asciz "Wake Chorus/"
str_rockstar_dir:          .asciz "RockStar/"
str_spacetape_dir:         .asciz "Space Tape/"
str_delay2290_dir:         .asciz "2290 Dynamic/"
str_memorybbd_dir:         .asciz "Memory BBD/"
str_hyperluminal_dir:      .asciz "Hyper Luminal/"
    .balign 4

addr_stdstr_ctor:          .word 0x00075010
addr_stdstr_dtor:          .word 0x00075058
addr_set_insert_str:       .word 0x0009f1f8
addr_str_AMP:              .word 0x0156f488
addr_vec_realloc_insert:   .word 0x000a50c4
addr_catmap_insert:        .word 0x0006ac44
addr_fxmap_insert:         .word 0x0055e38c
addr_fxdir_insert:         .word 0x0055b8cc
addr_cxx11_str_ctor:       .word 0x00577eb4
addr_allfx_epilogue_cont:  .word 0x005e8890

// =====================================================================
// Compact byte-indexed name/tag/template tables + lookup & DSPModule stubs
// =====================================================================
custom_name_off_tbl:
    .byte (str_wake_chorus - custom_name_off_tbl)
    .byte (str_rockstar - custom_name_off_tbl)
    .byte (str_spacetape - custom_name_off_tbl)
    .byte (str_delay2290 - custom_name_off_tbl)
    .byte (str_memorybbd - custom_name_off_tbl)
    .byte (str_hyperluminal - custom_name_off_tbl)
    .balign 4

custom_tag_off_tbl:
    .byte (str_wake_chr - custom_tag_off_tbl)
    .byte (str_rockstar_tag - custom_tag_off_tbl)
    .byte (str_spacetape_tag - custom_tag_off_tbl)
    .byte (str_delay2290_tag - custom_tag_off_tbl)
    .byte (str_memorybbd_tag - custom_tag_off_tbl)
    .byte (str_hyperlum_tag - custom_tag_off_tbl)
    .balign 4

str_wake_chorus:           .asciz "Wake Chorus"
str_rockstar:              .asciz "RockStar"
str_spacetape:             .asciz "Space Tape"
str_delay2290:             .asciz "2290 Dynamic"
str_memorybbd:             .asciz "Memory BBD"
str_hyperluminal:          .asciz "Hyper Luminal"
str_wake_chr:              .asciz "Wake Chr"
str_rockstar_tag:          .asciz "RockStar"
str_spacetape_tag:         .asciz "Spc Tape"
str_delay2290_tag:         .asciz "2290 Dyn"
str_memorybbd_tag:         .asciz "Mem BBD"
str_hyperlum_tag:          .asciz "Hyp Lum"
    .balign 4

custom_tpl_tbl:
    .byte 71, 71, 97, 105, 103, 13
    .balign 4

// [9] name_tbl1 lookup @ 0x7a0dc
stub_name_7a0dc:
    mov r0, r7
    sub ip, r3, #168
    cmp ip, #5
    bls 1f
    ldr r2, addr_name_tbl1
    ldr r1, [r2, r3, lsl #2]
    bx lr
1:
    adr r1, custom_name_off_tbl
    ldrb ip, [r1, ip]
    add r1, r1, ip
    bx lr

// [10] name_tbl1 bounds lookup @ 0xa0cb4
stub_name_a0cb4:
    sub ip, r3, #168
    cmp ip, #5
    bls 1f
    cmp r3, #166
    ldrls pc, addr_a0d9c
    movw r3, #0x8610
    ldr pc, addr_a0cc0
1:
    adr r0, custom_name_off_tbl
    ldrb r1, [r0, ip]
    add r1, r0, r1
    add r6, sp, #20
    mov r0, r6
    ldr ip, addr_stdstr_ctor
    blx ip
    ldr pc, addr_a0ccc

// [11] tag_tbl name scan loop @ 0x3b44e0
stub_tag_loop:
    add r10, r10, #1
    cmp r10, #167
    moveq r10, #168
    sub r3, r10, #168
    cmp r3, #5
    bls 1f
    cmp r10, #173
    ldrhi pc, addr_3b4b1c
    ldr pc, addr_3b44ec
1:
    adr ip, custom_name_off_tbl
    ldrb r3, [ip, r3]
    add r3, ip, r3
    ldr pc, addr_3b44f0

// [12] tag_tbl load @ 0x3b4abc
stub_tag_load:
    sub ip, r10, #168
    cmp ip, #5
    bls 1f
    ldr r3, addr_tag_tbl
    ldr r1, [r3, r10, lsl #2]
    bx lr
1:
    adr r3, custom_tag_off_tbl
    ldrb r1, [r3, ip]
    add r1, r3, r1
    bx lr

// [13] FX ui_desc_tbl @ 0x3ec9c4 & 0x3ed6ec
stub_fx_ui_desc:
    add r1, sp, #312
    sub ip, r7, #168
    cmp ip, #5
    bls 1f
    ldr r3, addr_ui_desc_tbl
    ldr r2, [r3, r7, lsl #2]
    bx lr
1:
    ldr ip, hdr_hook_slot_fx_ui_desc
    ldr ip, [ip]
    cmp ip, #0
    beq 2f
    push {r0, r1, r3, lr}
    mov r0, r7
    ldr r1, addr_ui_desc_tbl
    blx ip
    mov r2, r0
    pop {r0, r1, r3, lr}
    bx lr
2:
    adr ip, custom_tpl_tbl
    sub r2, r7, #168
    ldrb ip, [ip, r2]
    ldr r3, addr_ui_desc_tbl
    ldr r2, [r3, ip, lsl #2]
    bx lr

// [14] FX qml_tbl @ 0x3eca0c & 0x3ed734 (preserve r2!)
stub_fx_qml:
    ldr r3, addr_qml_tbl
    sub ip, r7, #168
    cmp ip, #5
    bls 1f
    ldr r1, [r3, r7, lsl #2]
    bx lr
1:
    adr r1, custom_tpl_tbl
    ldrb ip, [r1, ip]
    ldr r1, [r3, ip, lsl #2]
    bx lr

// [15] FX flag_tbl @ 0x3ee7e4 & [16] 0x3ef764
stub_fx_flag_3ee:
    ldr r0, [sp, #0x50]
    b 1f
stub_fx_flag_3ef:
    ldr r0, [sp, #0x60]
1:
    sub ip, r2, #168
    cmp ip, #5
    movls r1, #0
    bxls lr
    ldr r3, addr_flag_tbl
    ldr r1, [r3, r2, lsl #2]
    bx lr

// Shared lookup helper: r3 = sl (DSPRegistry*), r12 = fx_id (168..173) -> returns r0 = mod_ptr
lookup_fx_modptr:
    sub ip, ip, #168
    mov r1, #56
    ldr r2, hdr_wake_dspmodule_ptr_slot
    mla r2, ip, r1, r2
    ldr r0, [r2, #4]
    mov ip, #4
1:
    ldr r1, [r2], #8
    cmp r1, #0
    bxeq lr
    cmp r1, r3
    ldreq r0, [r2, #-4]
    bxeq lr
    subs ip, ip, #1
    bne 1b
    bx lr

// [17] DSPModule activate @ 0x3a5f30
stub_dspmod_activate:
    sub ip, r1, #168
    cmp ip, #5
    bls 1f
    ldr r2, [r0, #1372]
    mov r3, r1
    push {lr}
    ldr pc, addr_3a5f3c
1:
    push {lr}
    mov r3, r0
    mov ip, r1
    bl lookup_fx_modptr
    pop {lr}
    cmp r0, #0
    bxeq lr
    mov r1, #1
    mov r2, #0
    mov r3, #0
    ldr ip, [r0]
    ldr ip, [ip, #64]
    bx ip

// [18] DSPModule preset apply guard @ 0x3aaa68
stub_dspmod_3aaa68:
    sub ip, r2, #168
    cmp ip, #5
    bls 1f
    cmp r2, #166
    cmple r3, #0
    ldreq pc, addr_3aaedc
    ldr pc, addr_3aaa74
1:
    cmp r3, #0
    ldrne pc, addr_3aaa7c
    push {r4, lr}
    mov r3, r4
    mov ip, r2
    bl lookup_fx_modptr
    cmp r0, #0
    beq 2f
    ldr r3, [r0]
    ldr r3, [r3, #68]
    blx r3
2:
    pop {r4, lr}
    ldr pc, addr_3aaef0

// [19] DSPModule cleanup/reset guard @ 0x3abd84
stub_dspmod_3abd84:
    sub r3, r6, #168
    cmp r3, #5
    ldrls pc, addr_3abdc8
    sub r3, r6, #1
    cmp r3, #165
    ldrls pc, addr_3abdc8
    ldr pc, addr_3abd90

// [20] unk_8d28 name loop @ 0x3b69d8
stub_unk8d28_loop:
    add r6, r6, #1
    sub r3, r6, #168
    cmp r3, #5
    bls 1f
    cmp r6, #173
    ldrhi pc, addr_3b6a2c
    ldr pc, addr_3b69e4
1:
    adr ip, custom_name_off_tbl
    ldrb r1, [ip, r3]
    add r1, ip, r1
    ldr pc, addr_3b69e8

// [21] unk_8d28[r6] load @ 0x3b69f8
stub_unk8d28_load:
    ldr r3, addr_unk8d28
    sub ip, r6, #168
    cmp ip, #5
    bls 1f
    ldr r2, [r3, r6, lsl #2]
    bx lr
1:
    adr r2, custom_tpl_tbl
    ldrb ip, [r2, ip]
    ldr r2, [r3, ip, lsl #2]
    bx lr

// [22] unk_9418 name loop @ 0x3c2314
stub_unk9418_loop:
    add r4, r4, #1
    sub r3, r4, #168
    cmp r3, #5
    bls 1f
    cmp r4, #173
    ldrhi pc, addr_3c2368
    ldr pc, addr_3c2320
1:
    adr ip, custom_name_off_tbl
    ldrb r1, [ip, r3]
    add r1, ip, r1
    ldr pc, addr_3c2324

// [23] unk_9418[r4] load @ 0x3c2334
stub_unk9418_load:
    ldr r3, addr_unk9418
    sub ip, r4, #168
    cmp ip, #5
    bls 1f
    ldr r2, [r3, r4, lsl #2]
    bx lr
1:
    adr r2, custom_tpl_tbl
    ldrb ip, [r2, ip]
    ldr r2, [r3, ip, lsl #2]
    bx lr

// [24] DSPModule slot assign @ 0x3a653c
stub_dspmod_3a653c:
    str r3, [sp, #28]
    sub ip, r6, #168
    cmp ip, #5
    bls 1f
    add r3, r4, r3, lsl #2
    ldr sl, [r3, #340]
    cmp r8, #0
    bx lr
1:
    push {lr}
    mov r3, r4
    mov ip, r6
    bl lookup_fx_modptr
    pop {lr}
    mov sl, r0
    cmp r8, #0
    bx lr

// [25] PatchEngine::selectActiveEngine tail @ 0x3d47b0 (loop 0..4, tail-call 5)
stub_proxy_engine_switch:
    add r0, r0, #4
    ldr ip, addr_proxy_vec_switch
    blx ip

    push {r6, r7}
    ldr r6, hdr_wake_dspmodule_ptr_slot
    add r6, r6, #32
    mov r7, #5
1:
    mov r0, r6
    mov r1, r4
    mov r2, r5
    ldr ip, addr_proxy_vec_switch
    blx ip
    add r6, r6, #56
    subs r7, r7, #1
    bne 1b

    mov r0, r6
    pop {r6, r7}
    mov r1, r4
    mov r2, r5
    ldrd r4, [sp, #0]
    ldr lr, [sp, #20]
    add sp, sp, #24
    ldr pc, addr_proxy_vec_switch

// [38] PatchEngine ParamGroup attach load @ 0x3d26cc: return saved .bss ParamGroup* for 168..173
stub_pg_attach_load:
    add r0, r4, #8
    ldr r7, [r2, #28]
    sub ip, r5, #168
    cmp ip, #5
    ldrhi r1, [r1, r5, lsl #2]
    bxhi lr
    mov r1, #56
    mul ip, r1, ip
    ldr r1, hdr_wake_dspmodule_ptr_slot
    add r1, r1, ip
    ldr r1, [r1, #44]
    bx lr

// [39] PatchEngine m_groupAttached[fx_id] @ 0x3d2720: skip OOB write past 167 for 168..173
stub_pg_attached_flag:
    sub ip, r5, #168
    cmp ip, #5
    bxls lr
    add r5, r4, r5
    mov r3, #1
    strb r3, [r5, #2452]
    bx lr

    .ltorg

addr_name_tbl1:            .word 0x015c5448
addr_a0d9c:                .word 0x000a0d9c
addr_a0cc0:                .word 0x000a0cc0
addr_a0ccc:                .word 0x000a0ccc
addr_3b4b1c:               .word 0x003b4b1c
addr_3b44ec:               .word 0x003b44ec
addr_3b44f0:               .word 0x003b44f0
addr_tag_tbl:              .word 0x01818fc8
addr_ui_desc_tbl:          .word 0x0181bfa8
addr_qml_tbl:              .word 0x0181bd08
addr_flag_tbl:             .word 0x0181ba68
addr_3a5f3c:               .word 0x003a5f3c
addr_3aaedc:               .word 0x003aaedc
addr_3aaa74:               .word 0x003aaa74
addr_3aaa7c:               .word 0x003aaa7c
addr_3aaef0:               .word 0x003aaef0
addr_3abdc8:               .word 0x003abdc8
addr_3abd90:               .word 0x003abd90
addr_3b6a2c:               .word 0x003b6a2c
addr_3b69e4:               .word 0x003b69e4
addr_3b69e8:               .word 0x003b69e8
addr_unk8d28:              .word 0x01818d28
addr_3c2368:               .word 0x003c2368
addr_3c2320:               .word 0x003c2320
addr_3c2324:               .word 0x003c2324
addr_unk9418:              .word 0x01819418
addr_proxy_vec_switch:     .word 0x00578684
