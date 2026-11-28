// trampoline_wake.S -- ARMv7-A stub + vtable helpers for additive Wake Chorus
// (FX_ID 168, ModFac 92) on HeadRush Gigboard 2.7 (`Evil`).
//
// Assembled to flat raw binary blobs/trampoline_wake.bin via:
//   arm-buildroot-linux-gnueabihf-as -mfpu=neon-vfpv4 -mfloat-abi=hard \
//       patch/trampoline_wake.S -o trampoline_wake.o
//   arm-buildroot-linux-gnueabihf-objcopy -O binary trampoline_wake.o blobs/trampoline_wake.bin
//
// Entry table at +0x00..+0x5c (24x 4-byte ARM `b` veneers) + patcher-filled
// 32-bit header slots at +0x60..+0x7c. All branches into Evil use full
// 32-bit `ldr pc` / `blx ip` because PT_LOAD0 cave distance exceeds +-32 MB.

    .syntax unified
    .arm
    .text
    .global _start

_start:
    b wake_process_trampoline      // +0x00: [0]  WakeChorusEngine::process (vtable[8])
    b wake_slot19_trampoline       // +0x04: [1]  DSPModule<WakeChorus>::create (vtable[19])
    b stub_modfac_dispatch         // +0x08: [2]  ModFac_construct @ 0x1e88ac
    b stub_dspreg_loop1            // +0x0c: [3]  DSPRegistry loop 1 @ 0x5d8cc4
    b stub_dspreg_loop2            // +0x10: [4]  DSPRegistry loop 2 @ 0x5d8fb8
    b stub_modmenu_push            // +0x14: [5]  Modulation menu vector @ 0x5a048
    b stub_fxmap_add               // +0x18: [6]  FX name->ID+cat map @ 0x5bd9ec
    b stub_fxdir_add               // +0x1c: [7]  FX block dir map @ 0x5c354c
    b stub_allfx_push              // +0x20: [8]  g_all_fx_names epilogue @ 0x5e8884
    b stub_name_7a0dc              // +0x24: [9]  name_tbl1[r3] @ 0x7a0dc
    b stub_name_a0cb4              // +0x28: [10] name_tbl1[r3] bounds @ 0xa0cb4
    b stub_tag_loop                // +0x2c: [11] tag_tbl name loop @ 0x3b44e0
    b stub_tag_load                // +0x30: [12] tag_tbl[r10] load @ 0x3b4abc
    b stub_fx_ui_desc              // +0x34: [13] ui_desc_tbl @ 0x3ec9c4 / 0x3ed6ec
    b stub_fx_qml                  // +0x38: [14] qml_tbl @ 0x3eca0c / 0x3ed734
    b stub_fx_flag_3ee             // +0x3c: [15] flag_tbl @ 0x3ee7e4
    b stub_fx_flag_3ef             // +0x40: [16] flag_tbl @ 0x3ef764
    b stub_dspmod_activate         // +0x44: [17] DSPModule activate @ 0x3a5f30
    b stub_dspmod_3aaa68           // +0x48: [18] DSPModule preset apply guard @ 0x3aaa68
    b stub_dspmod_3abd84           // +0x4c: [19] DSPModule cleanup/reset guard @ 0x3abd84
    b stub_unk8d28_loop            // +0x50: [20] unk_8d28 name loop @ 0x3b69d8
    b stub_unk8d28_load            // +0x54: [21] unk_8d28[r6] load @ 0x3b69f8
    b stub_unk9418_loop            // +0x58: [22] unk_9418 name loop @ 0x3c2314
    b stub_unk9418_load            // +0x5c: [23] unk_9418[r4] load @ 0x3c2334

    // Patcher-populated 32-bit words (relative to start of trampoline_wake.bin):
hdr_hook_slot_wake_chorus:     .word 0 // +0x60: .bss+0 -> nam_process_wake_chorus
hdr_hook_slot_fx_ui_desc:      .word 0 // +0x64: .bss+4 -> nam_resolve_fx_ui_desc
hdr_wake_dspmodule_vt:         .word 0 // +0x68: cloned DSPModule<Chorus> vtable ptr in cave
hdr_wake_engine_vt:            .word 0 // +0x6c: cloned ChorusEngine vtable ptr in cave
hdr_modfac_sentinel:           .word 0 // +0x70: sentinel before hdr_modfac_92
hdr_modfac_92:                 .word 92 // +0x74: ModFac ID = 92
hdr_wake_dspmodule_ptr_slot:   .word 0 // +0x78: .bss+8 -> Wake Chorus DSPModule* (before str VA)
hdr_str_wake_chorus_offset:    .word (str_wake_chorus - _start) // +0x7c: rel offset -> patcher converts to VA!
    b stub_dspmod_3a653c           // +0x80: [24] DSPModule slot assign @ 0x3a653c
    b stub_proxy_engine_switch     // +0x84: [25] PatchEngine::selectActiveEngine tail @ 0x3d47b0

// [0] WakeChorusEngine::process (8 args on entry, tail-call through hook_slot)
wake_process_trampoline:
    ldr ip, hdr_hook_slot_wake_chorus
    ldr ip, [ip]
    cmp ip, #0
    bxne ip
    ldr pc, addr_orig_chorus_process // fallback if LD_PRELOAD absent

// [1] DSPModule<WakeChorus>::slot[19] (constructs Engine, then swaps vtable)
wake_slot19_trampoline:
    push {r4, r5, lr}
    sub sp, sp, #4                 // 16 bytes pushed -> 8-byte SP alignment
    mov r4, r0                     // preserve DSPModule*
    ldr r5, [sp, #16]              // forward 5th stack arg to 0x289de8
    str r5, [sp, #0]
    ldr ip, addr_orig_chorus_slot19
    blx ip
    ldr r3, [r4, #0x270]           // Engine* allocated & stored by 0x289de8
    cmp r3, #0
    ldrne r2, hdr_wake_engine_vt
    strne r2, [r3]
    add sp, sp, #4
    pop {r4, r5, pc}

// [2] ModFac_construct @ 0x1e88ac: dispatch case 92 or stock switch 0..91
stub_modfac_dispatch:
    cmp r1, #92
    beq modfac_case92
    cmp r1, #91
    ldrls ip, addr_modfac_jump_table
    ldrls pc, [ip, r1, lsl #2]
    ldr pc, addr_modfac_default
modfac_case92:
    mov r0, #640
    ldr ip, addr_Znwj
    blx ip
    mov r11, r0
    ldr r3, addr_vtable_base
    ldr r1, addr_param_rtti
    str r3, [r0]
    ldr ip, addr_base_ctor
    blx ip
    ldr r1, hdr_wake_dspmodule_vt
    ldr pc, addr_modfac_tail

// [3] DSPRegistry loop 1 @ 0x5d8cc4: execute extra iteration for (ModFac=92, "Wake Chorus")
// Uses a 4-entry {owner_sl, mod_ptr} table at hdr_wake_dspmodule_ptr_slot (.bss+8..+39)
// so dual audio-engine DSPRegistry instances never overwrite or release each other's DSPModule*.
stub_dspreg_loop1:
    adr r3, hdr_modfac_92
    cmp r6, r3
    ldreq pc, addr_dspreg_loop1_exit
    ldr r3, addr_modfac_tbl_end
    cmp r6, r3
    ldrne pc, addr_dspreg_loop1_body
    // Finished stock index 166; claim/match per-DSPRegistry (sl = r10) slot, then feed ModFac 92
    ldr r7, hdr_wake_dspmodule_ptr_slot
    mov r2, #4
1:
    ldr r3, [r7]
    cmp r3, #0
    cmpne r3, sl
    beq 2f
    add r7, r7, #8
    subs r2, r2, #1
    bne 1b
    sub r7, r7, #8                 // table-full fallback -> reuse entry 3
2:
    str sl, [r7]                   // [r7, #4] is mod_ptr; 0x5d8ca8 does ldr r0, [r7, #4]!
    adr r6, hdr_modfac_sentinel
    adr r8, hdr_wake_dspmodule_ptr_slot // +4 is +0x7c (patched to VA of "Wake Chorus")!
    ldr pc, addr_dspreg_loop1_body

// [4] DSPRegistry loop 2 @ 0x5d8fb8: insert "Wake Chorus" into both sp+84 (Type) & sp+88 (Action)
// Note: SP+8 inside pushes -> caller sp+84 = sp+92, caller sp+88 = sp+96, caller sp+248 = sp+256.
// Also increments r9 so "NoAction" enum index stays synchronized in Action set (sp+88).
stub_dspreg_loop2:
    push {r4, lr}                  // +8 SP
    add r0, sp, #256               // caller sp+248
    ldr r1, hdr_str_wake_chorus_offset
    ldr ip, addr_stdstr_ctor
    blx ip
    add r1, sp, #256
    add r0, sp, #92                // caller sp+84 (11-slot Type enum set)
    ldr ip, addr_set_insert_str
    blx ip
    add r1, sp, #256
    add r0, sp, #96                // caller sp+88 (Action enum set)
    ldr ip, addr_set_insert_str
    blx ip
    add r9, r9, #1                 // adjust NoAction index for Wake Chorus inserted before it
    add r0, sp, #256
    ldr ip, addr_stdstr_dtor
    blx ip
    // Replay replaced 3 insns at 0x5d8fb8..0x5d8fc0 before returning to 0x5d8fc4
    ldr r1, addr_str_AMP
    add r0, sp, #256
    pop {r4, pc}

// [5] Modulation category menu @ 0x5a048: append "Wake Chorus" to vec_23
// Note: vec_23 uses __cxx11 SSO 24-byte strings (ctor 0x577eb4); _M_realloc_insert
// (0x0a50c4) moves tmp out and resets [sp] to empty SSO (no dtor needed).
stub_modmenu_push:
    push {r4, r5, r6, lr}
    sub sp, sp, #32                // +48 total; caller sp = sp+48, [sp..sp+24) = temp __cxx11::string
    mov r4, r1                     // preserve "Modulation" char*
    add r5, sp, #164               // caller sp+116 (std::vector<__cxx11::string>*)
    add r6, sp, #392               // caller sp+344 (category map*)
    mov r0, sp
    adr r1, str_wake_chorus
    ldr ip, addr_cxx11_str_ctor
    blx ip
    mov r0, r5
    ldr r1, [r5, #4]               // vec._M_finish
    mov r2, sp
    ldr ip, addr_vec_realloc_insert
    blx ip
    mov r0, r6
    mov r1, r4
    mov r2, r5
    ldr ip, addr_catmap_insert
    blx ip
    add sp, sp, #32
    pop {r4, r5, r6, pc}

// [6] FX name->(id,cat) map @ 0x5bd9ec: run stock Chorus (71,7) + add Wake Chorus (168,7)
// Uses dedicated wake_proxy_vec (.bss+40 = hdr_wake_dspmodule_ptr_slot + 32) so Wake Chorus
// ProxyParam* entries do not append to Chorus's vector, and saves/restores [r4+120][168]
// (stock 'Input' group pointer) while keeping Wake Chorus's ParamGroup* at .bss+52.
stub_fxmap_add:
    push {r4, r5, r6, r7, r8, lr}
    sub sp, sp, #16                // +40 total; caller sp = sp+40
    ldr r6, [sp, #40]              // cat=7 (preserve r3 = 0x0312cf40!)
    ldr r7, [sp, #44]              // fx_id=71
    str r6, [sp, #0]
    str r7, [sp, #4]
    mov r0, r4                     // replay replaced insn @ 0x5bd9ec (fxmap*)
    // r1 = caller sp+864, r2 = [caller sp+0x1f8], r3 = 0x0312cf40
    ldr ip, addr_fxmap_insert
    blx ip
    // Reassign caller sp+864 (__cxx11 SSO "Chorus") to "Wake Chorus" (11 chars <= 15 SSO)
    add r0, sp, #40
    add r0, r0, #864
    adr r1, str_wake_chorus
    ldr ip, addr_cxx11_str_ctor
    blx ip
    // Preserve [r4 + 120][168] ('Input') and zero it so 0x55e4b0 does not release 'Input'
    ldr r8, [r4, #120]
    ldr r6, [r8, #(168 * 4)]
    mov r3, #0
    str r3, [r8, #(168 * 4)]
    mov r3, #7
    str r3, [sp, #0]
    mov r3, #168
    str r3, [sp, #4]
    mov r0, r4
    add r1, sp, #40
    add r1, r1, #864
    ldr r2, hdr_wake_dspmodule_ptr_slot
    add r2, r2, #32                // .bss+40: dedicated wake_proxy_vec
    ldr r3, addr_str_modulation_bss
    ldr ip, addr_fxmap_insert
    blx ip
    // Save Wake Chorus ParamGroup* (.bss+52) and restore [r4 + 120][168] ('Input')
    ldr r8, [r4, #120]
    ldr r3, [r8, #(168 * 4)]
    str r6, [r8, #(168 * 4)]
    ldr r7, hdr_wake_dspmodule_ptr_slot
    str r3, [r7, #44]
    // Replay replaced insn @ 0x5bd9f4: ldr r0, [caller_sp + 0x360]
    add r3, sp, #40
    ldr r0, [r3, #0x360]
    add sp, sp, #16
    pop {r4, r5, r6, r7, r8, pc}

// [7] FX block preset directory @ 0x5c354c: run stock "Chorus/" + add "Wake Chorus/"
stub_fxdir_add:
    push {r4, r5, r6, lr}
    sub sp, sp, #16                // +32 total; caller sp = sp+32
    mov r4, r0                     // save Controller* ([sp+0x1f8])
    str r5, [sp, #0]
    add r2, sp, #32
    add r2, r2, #864
    ldr ip, addr_fxdir_insert
    blx ip
    mov r0, r5
    adr r1, str_wake_chorus_dir
    ldr ip, addr_cxx11_str_ctor
    blx ip
    ldr r0, hdr_wake_dspmodule_ptr_slot
    add r0, r0, #32                // .bss+40: dedicated wake_proxy_vec
    ldr r1, addr_str_modulation_bss
    add r2, sp, #32
    add r2, r2, #864
    add r3, sp, #32
    add r3, r3, #840
    str r5, [sp, #0]
    ldr ip, addr_fxdir_insert
    blx ip
    add sp, sp, #16
    pop {r4, r5, r6, pc}

// [8] g_all_fx_names epilogue @ 0x5e8884: append "Wake Chorus" (__cxx11 SSO) then run epilogue
stub_allfx_push:
    push {r0, r1, r2, r3, r4, lr}
    sub sp, sp, #24
    mov r0, sp
    adr r1, str_wake_chorus
    ldr ip, addr_cxx11_str_ctor
    blx ip
    mov r0, r8
    ldr r1, [r8, #4]
    mov r2, sp
    ldr ip, addr_vec_realloc_insert
    blx ip
    add sp, sp, #24
    pop {r0, r1, r2, r3, r4, lr}
    add sp, sp, #36
    ldrd r4, r5, [sp]
    ldrd r6, r7, [sp, #8]
    ldr pc, addr_allfx_epilogue_cont

// [9] name_tbl1 lookup @ 0x7a0dc (replaces 4 insns: 0x7a0dc..0x7a0e8)
stub_name_7a0dc:
    mov r0, r7
    cmp r3, #168
    adreq r1, str_wake_chorus
    bxeq lr
    ldr r2, addr_name_tbl1
    ldr r1, [r2, r3, lsl #2]
    bx lr

// [10] name_tbl1 bounds lookup @ 0xa0cb4 (replaces 3 insns: 0xa0cb4..0xa0cbc)
stub_name_a0cb4:
    cmp r3, #168
    beq 1f
    cmp r3, #166
    ldrls pc, addr_a0d9c
    movw r3, #0x8610
    ldr pc, addr_a0cc0
1:
    add r6, sp, #20
    mov r0, r6
    adr r1, str_wake_chorus
    ldr ip, addr_stdstr_ctor
    blx ip
    ldr pc, addr_a0ccc

// [11] tag_tbl name scan loop @ 0x3b44e0 (replaces 3 insns: 0x3b44e0..0x3b44e8)
stub_tag_loop:
    add r10, r10, #1
    cmp r10, #167
    beq 1f
    cmp r10, #168
    ldrhi pc, addr_3b4b1c
    ldr pc, addr_3b44ec
1:
    mov r10, #168
    adr r3, str_wake_chorus
    ldr pc, addr_3b44f0

// [12] tag_tbl load @ 0x3b4abc (replaces 3 insns: 0x3b4abc..0x3b4ac4)
stub_tag_load:
    cmp r10, #168
    adreq r1, str_wake_chr
    bxeq lr
    ldr r3, addr_tag_tbl
    ldr r1, [r3, r10, lsl #2]
    bx lr

// [13] FX ui_desc_tbl @ 0x3ec9c4 & 0x3ed6ec (replaces 4 insns: movw/movt/add r1/ldr r2)
stub_fx_ui_desc:
    add r1, sp, #312
    cmp r7, #168
    beq 1f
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
    ldr r3, addr_ui_desc_tbl
    ldr r2, [r3, #(71 * 4)]        // fallback: stock Chorus UI[71]
    bx lr

// [14] FX qml_tbl @ 0x3eca0c & 0x3ed734 (replaces 3 insns: movw/movt/ldr r1)
stub_fx_qml:
    ldr r3, addr_qml_tbl
    cmp r7, #168
    ldreq r1, [r3, #(71 * 4)]      // "../Pages/ModuleEditors/Chorus"
    ldrne r1, [r3, r7, lsl #2]
    bx lr

// [15] FX flag_tbl @ 0x3ee7e4 (replaces 4 insns: movw/movt/ldr r0,[sp,#0x50]/ldr r1)
stub_fx_flag_3ee:
    ldr r0, [sp, #0x50]
    b 1f
// [16] FX flag_tbl @ 0x3ef764 (replaces 4 insns: movw/movt/ldr r0,[sp,#0x60]/ldr r1)
stub_fx_flag_3ef:
    ldr r0, [sp, #0x60]
1:
    cmp r2, #168
    moveq r1, #0
    bxeq lr
    ldr r3, addr_flag_tbl
    ldr r1, [r3, r2, lsl #2]
    bx lr

    .ltorg

addr_orig_chorus_process:  .word 0x002df3c0
addr_orig_chorus_slot19:   .word 0x00289de8
addr_modfac_jump_table:    .word 0x001e88b8
addr_modfac_default:       .word 0x001ea3c0
addr_Znwj:                 .word 0x00017638
addr_vtable_base:          .word 0x015cbfc8
addr_param_rtti:           .word 0x017dc7a8
addr_base_ctor:            .word 0x00458980
addr_modfac_tail:          .word 0x001e8a48
addr_modfac_tbl_end:       .word 0x02d1d5ac
addr_dspreg_loop1_body:    .word 0x005d8cd0
addr_dspreg_loop1_exit:    .word 0x005d8ddc
addr_stdstr_ctor:          .word 0x00075010
addr_stdstr_dtor:          .word 0x00075058
addr_set_insert_str:       .word 0x0009f1f8
addr_str_AMP:              .word 0x0156f488
addr_vec_realloc_insert:   .word 0x000a50c4
addr_catmap_insert:        .word 0x0006ac44
addr_fxmap_insert:         .word 0x0055e38c
addr_fxdir_insert:         .word 0x0055b8cc
addr_cxx11_str_ctor:       .word 0x00577eb4
addr_str_modulation_bss:   .word 0x0312cf40
addr_allfx_epilogue_cont:  .word 0x005e8890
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

str_wake_chorus:           .asciz "Wake Chorus"
    .balign 4
str_wake_chr:              .asciz "Wake Chr"
    .balign 4
str_wake_chorus_dir:       .asciz "Wake Chorus/"
    .balign 4

// [17] DSPModule activate @ 0x3a5f30 (replaces ldr r2,[r0,#0x55c]; mov r3,r1; push {lr})
stub_dspmod_activate:
    cmp r1, #168
    beq 1f
    ldr r2, [r0, #1372]
    mov r3, r1
    push {lr}
    ldr pc, addr_3a5f3c
1:
    ldr r3, hdr_wake_dspmodule_ptr_slot
    mov r2, #4
    ldr r1, [r3, #4]               // fallback: entry[0].mod_ptr
2:
    ldr ip, [r3], #8
    cmp ip, #0
    beq 3f
    cmp ip, r0
    ldreq r1, [r3, #-4]
    beq 3f
    subs r2, r2, #1
    bne 2b
3:
    movs r0, r1
    bxeq lr
    mov r1, #1
    mov r2, #0
    mov r3, #0
    ldr ip, [r0]
    ldr ip, [ip, #64]              // DSPModule::vtable[16]
    bx ip

// [18] DSPModule preset apply guard @ 0x3aaa68 (replaces cmp r2,#166; cmple r3,#0; beq 0x3aaedc)
stub_dspmod_3aaa68:
    cmp r2, #168
    beq 1f
    cmp r2, #166
    cmple r3, #0
    ldreq pc, addr_3aaedc
    ldr pc, addr_3aaa74
1:
    cmp r3, #0
    ldrne pc, addr_3aaa7c
    ldr r1, hdr_wake_dspmodule_ptr_slot
    mov r2, #4
    ldr r0, [r1, #4]               // fallback: entry[0].mod_ptr
2:
    ldr r3, [r1], #8
    cmp r3, #0
    beq 3f
    cmp r3, r4
    ldreq r0, [r1, #-4]
    beq 3f
    subs r2, r2, #1
    bne 2b
3:
    cmp r0, #0
    ldreq pc, addr_3aaef0
    ldr r3, [r0]
    ldr r3, [r3, #68]              // DSPModule::vtable[17]
    push {r4, lr}
    blx r3
    pop {r4, lr}
    ldr pc, addr_3aaef0

// [19] DSPModule cleanup/reset guard @ 0x3abd84 (replaces sub r3,r6,#1; cmp r3,#165; bls 0x3abdc8)
stub_dspmod_3abd84:
    cmp r6, #168
    ldreq pc, addr_3abdc8
    sub r3, r6, #1
    cmp r3, #165
    ldrls pc, addr_3abdc8
    ldr pc, addr_3abd90

// [20] unk_8d28 name loop @ 0x3b69d8 (replaces add r6,r6,#1; cmp r6,#168; beq 0x3b6a2c)
stub_unk8d28_loop:
    add r6, r6, #1
    cmp r6, #168
    beq 1f
    ldrhi pc, addr_3b6a2c
    ldr pc, addr_3b69e4
1:
    ldr r1, hdr_str_wake_chorus_offset
    ldr pc, addr_3b69e8

// [21] unk_8d28[r6] load @ 0x3b69f8 (replaces movw r3,#0x8d28; movt r3,#0x181; ldr r2,[r3,r6,lsl #2])
stub_unk8d28_load:
    ldr r3, addr_unk8d28
    cmp r6, #168
    ldreq r2, [r3, #(71 * 4)]
    ldrne r2, [r3, r6, lsl #2]
    bx lr

// [22] unk_9418 name loop @ 0x3c2314 (replaces add r4,r4,#1; cmp r4,#168; beq 0x3c2368)
stub_unk9418_loop:
    add r4, r4, #1
    cmp r4, #168
    beq 1f
    ldrhi pc, addr_3c2368
    ldr pc, addr_3c2320
1:
    ldr r1, hdr_str_wake_chorus_offset
    ldr pc, addr_3c2324

// [23] unk_9418[r4] load @ 0x3c2334 (replaces movw r3,#0x9418; movt r3,#0x181; ldr r2,[r3,r4,lsl #2])
stub_unk9418_load:
    ldr r3, addr_unk9418
    cmp r4, #168
    ldreq r2, [r3, #(71 * 4)]
    ldrne r2, [r3, r4, lsl #2]
    bx lr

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

// [24] DSPModule slot assign @ 0x3a653c (replaces cmp r8,#0; str r3,[sp,#28]; add r3,r4,r3,lsl #2; ldr sl,[r3,#340])
stub_dspmod_3a653c:
    str r3, [sp, #28]
    cmp r6, #168
    beq 1f
    add r3, r4, r3, lsl #2
    ldr sl, [r3, #340]
    cmp r8, #0
    bx lr
1:
    ldr r2, hdr_wake_dspmodule_ptr_slot
    mov r3, #4
    ldr sl, [r2, #4]               // fallback: entry[0].mod_ptr
2:
    ldr ip, [r2], #8
    cmp ip, #0
    beq 3f
    cmp ip, r4
    ldreq sl, [r2, #-4]
    beq 3f
    subs r3, r3, #1
    bne 2b
3:
    cmp r8, #0                     // restore CPSR flags for 0x3a654c: beq 0x3a65e8
    bx lr

// [25] PatchEngine::selectActiveEngine tail @ 0x3d47b0
// Replaces: add r0,r0,#4; ldrd r4,[sp]; add sp,sp,#24; b 0x578684
// Switches final stock vector (r6+0x8e4), then switches wake_proxy_vec (.bss+40)
// so ProxyParam::[+120] binds at boot (0x5c6480) and on rig switch (0xbfcc0).
stub_proxy_engine_switch:
    add r0, r0, #4
    ldr ip, addr_proxy_vec_switch
    blx ip
    ldr r0, hdr_wake_dspmodule_ptr_slot
    add r0, r0, #32                // .bss+40: wake_proxy_vec
    mov r1, r4                     // engine_idx
    mov r2, r5                     // notify
    ldrd r4, [sp, #0]              // restore saved {r4, r5}
    ldr lr, [sp, #20]              // restore saved lr
    add sp, sp, #24                // unwind 0x3d3a74 stack frame
    ldr pc, addr_proxy_vec_switch  // tail-call 0x00578684(wake_proxy_vec, r1, r2)

addr_proxy_vec_switch:     .word 0x00578684
