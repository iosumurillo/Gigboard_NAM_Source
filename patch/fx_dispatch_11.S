// fx_dispatch_11.S -- PIC-safe ARMv7-A custom FX dispatcher linked inside libnam_hook.so.
// Supports 11 standalone custom additive FX pedals (FX_ID 168..178 / ModFac 92..102):
//   0: FX_ID 168 / ModFac  92 : Wake Chorus   (Chorus 71,      Modulation)
//   1: FX_ID 169 / ModFac  93 : RockStar      (Chorus 71,      Modulation)
//   2: FX_ID 170 / ModFac  94 : Space Tape    (Tape Echo 97,   Reverb/Delay)
//   3: FX_ID 171 / ModFac  95 : 2290 Dynamic  (Dyn Delay 105,  Reverb/Delay)
//   4: FX_ID 172 / ModFac  96 : Memory BBD    (BBD Delay 103,  Reverb/Delay)
//   5: FX_ID 173 / ModFac  97 : Hyper Luminal (DynIII Comp 13, Eq/Dynamics)
//   6: FX_ID 174 / ModFac  98 : BigSky MX     (Dyn Delay 105,  Reverb/Delay)
//   7: FX_ID 175 / ModFac  99 : MercuryX      (Dyn Delay 105,  Reverb/Delay)
//   8: FX_ID 176 / ModFac 100 : Golden Verb   (Dyn Delay 105,  Reverb/Delay)
//   9: FX_ID 177 / ModFac 101 : Ventris Dual  (Dyn Delay 105,  Reverb/Delay)
//  10: FX_ID 178 / ModFac 102 : Blackhole     (Dyn Delay 105,  Reverb/Delay)
//
// Zero text relocations: all intra-library symbol loads use PC-relative offsets.
// All Evil calls use `ldr reg, addr_*; blx reg` (no ±32 MB `bl` across binaries).

    .syntax unified
    .arm

    .equ NUM_FX,      13
    .equ MAX_FX_IDX,  12
    .equ MAX_FX_ID,   180

// PIC-safe PC-relative symbol address load (zero textrels, touches only \reg).
.macro LOAD_LOCAL reg, sym
    ldr \reg, 998f
999:
    add \reg, pc, \reg
    b 997f
998:
    .word \sym - (999b + 8)
997:
.endm

// =====================================================================
// .bss: 11x 56-byte FX control blocks + 11x 292-byte lazy vtable pairs
//   block k (g_fx_bss_blocks + 56*k):
//     +0..+31  : 4x { uint32_t owner_sl; uint32_t dspmod_ptr; }
//     +32..+43 : dedicated 12-byte std::vector<ProxyParam*> (proxy_vec)
//     +44..+47 : ParamGroup* pointer saved from OOB-safe r7=168 aliasing
//     +48..+55 : padding
//   vtable pair k (g_fx_bss_vtables + 292*k):
//     +0..+151   : DSPModule vtable (38 words; 36B prefix -> vptr at +36)
//     +152..+291 : Engine vtable (35 words; 36B prefix -> vptr at +188)
// =====================================================================
    .bss
    .balign 8
g_fx_bss_blocks:
    .space (NUM_FX * 56)
    .balign 8
g_fx_bss_vtables:
    .space (NUM_FX * 292)

// =====================================================================
// .data.rel.ro: relocated pointers (resolved by ld.so, zero textrels)
// =====================================================================
    .section .data.rel.ro, "aw", %progbits
    .balign 4
    .global g_fx_dispatch_table
g_fx_dispatch_table:
    .word stub_modfac_dispatch         // [0]
    .word stub_dspreg_loop1            // [1]
    .word stub_dspreg_loop2            // [2]
    .word stub_modmenu_push            // [3]
    .word stub_fxmap_add               // [4]
    .word stub_fxdir_add               // [5]
    .word stub_allfx_push              // [6]
    .word stub_name_7a0dc              // [7]
    .word stub_name_a0cb4              // [8]
    .word stub_tag_loop                // [9]
    .word stub_tag_load                // [10]
    .word stub_fx_ui_desc              // [11]
    .word stub_fx_qml                  // [12]
    .word stub_fx_flag_3ee             // [13]
    .word stub_fx_flag_3ef             // [14]
    .word stub_dspmod_activate         // [15]
    .word stub_dspmod_3aaa68           // [16]
    .word stub_dspmod_3abd84           // [17]
    .word stub_unk8d28_loop            // [18]
    .word stub_unk8d28_load            // [19]
    .word stub_unk9418_loop            // [20]
    .word stub_unk9418_load            // [21]
    .word stub_dspmod_3a653c           // [22]
    .word stub_proxy_engine_switch     // [23]
    .word stub_delmenu_push            // [24]
    .word stub_dynmenu_push            // [25]
    .word stub_pg_attach_load          // [26]
    .word stub_pg_attached_flag        // [27]

// 11x 16-byte ModFac entries for DSPRegistry loop 1 (stride 16 B):
//   +0: sentinel (0), +4: modfac_id (92+k), +8: str_sentinel (0), +12: name_ptr
    .balign 4
g_modfac_entries:
    .word 0,  92, 0, str_wake_chorus
    .word 0,  93, 0, str_rockstar
    .word 0,  94, 0, str_spacetape
    .word 0,  95, 0, str_delay2290
    .word 0,  96, 0, str_memorybbd
    .word 0,  97, 0, str_hyperluminal
    .word 0,  98, 0, str_bigsky_mx
    .word 0,  99, 0, str_mercuryx
    .word 0, 100, 0, str_golden_verb
    .word 0, 101, 0, str_ventris_dual
    .word 0, 102, 0, str_blackhole
    .word 0, 103, 0, str_lead_studio
    .word 0, 104, 0, str_ambient_clean

g_fx_proc_hooks:
    .word nam_process_wake_chorus
    .word nam_process_rockstar_chorus
    .word nam_process_space_tape
    .word nam_process_delay_2290
    .word nam_process_memory_bbd
    .word nam_process_hyper_luminal
    .word nam_process_bigsky_mx
    .word nam_process_mercuryx
    .word nam_process_golden_verb
    .word nam_process_ventris_dual
    .word nam_process_blackhole
    .word nam_process_lead_studio
    .word nam_process_ambient_clean

g_fx_ui_desc_hook:
    .word nam_resolve_fx_ui_desc

g_fx_name_ptrs:
    .word str_wake_chorus, str_rockstar, str_spacetape, str_delay2290
    .word str_memorybbd, str_hyperluminal, str_bigsky_mx, str_mercuryx
    .word str_golden_verb, str_ventris_dual, str_blackhole
    .word str_lead_studio, str_ambient_clean

g_fx_tag_ptrs:
    .word str_wake_chr, str_rockstar_tag, str_spacetape_tag, str_delay2290_tag
    .word str_memorybbd_tag, str_hyperlum_tag, str_bigsky_tag, str_mercuryx_tag
    .word str_golden_tag, str_ventris_tag, str_blackhole_tag
    .word str_lead_tag, str_ambient_tag

g_fx_dir_ptrs:
    .word str_wake_chorus_dir, str_rockstar_dir, str_spacetape_dir, str_delay2290_dir
    .word str_memorybbd_dir, str_hyperluminal_dir, str_bigsky_dir, str_mercuryx_dir
    .word str_golden_dir, str_ventris_dir, str_blackhole_dir
    .word str_lead_dir, str_ambient_dir

g_proc_tramp_ptrs:
    .word wake_process_trampoline, rockstar_process_trampoline, spacetape_process_trampoline
    .word delay2290_process_trampoline, memorybbd_process_trampoline, hyperluminal_process_trampoline
    .word bigsky_process_trampoline, mercuryx_process_trampoline, golden_process_trampoline
    .word ventris_process_trampoline, blackhole_process_trampoline
    .word leadstudio_process_trampoline, ambientclean_process_trampoline

g_slot19_tramp_ptrs:
    .word wake_slot19_trampoline, rockstar_slot19_trampoline, spacetape_slot19_trampoline
    .word delay2290_slot19_trampoline, memorybbd_slot19_trampoline, hyperluminal_slot19_trampoline
    .word bigsky_slot19_trampoline, mercuryx_slot19_trampoline, golden_slot19_trampoline
    .word ventris_slot19_trampoline, blackhole_slot19_trampoline
    .word leadstudio_slot19_trampoline, ambientclean_slot19_trampoline

// =====================================================================
// .text: All 28 Evil detour handlers + 11 process/slot19 trampolines
// =====================================================================
    .text
    .balign 4

// [1] DSPRegistry loop 1 @ 0x5d8cc4 (preserves r4..r9, sl, fp on stock iterations!)
stub_dspreg_loop1:
    LOAD_LOCAL r0, g_modfac_entries
    add r0, r0, #4                 // &entry[0].modfac_id
    mov r2, #0                     // idx 0..10
1:
    add r3, r0, r2, lsl #4         // &entry[idx].modfac_id
    cmp r6, r3
    beq 2f
    add r2, r2, #1
    cmp r2, #NUM_FX
    bne 1b

    ldr r3, addr_modfac_tbl_end
    cmp r6, r3
    ldrne pc, addr_dspreg_loop1_body
    mov r2, #0                     // enter custom idx 0 (ModFac 92)
    b 3f
2:
    cmp r2, #MAX_FX_IDX
    ldreq pc, addr_dspreg_loop1_exit
    add r2, r2, #1                 // advance to next custom idx (1..10)
3:
    add r3, r0, r2, lsl #4         // r3 = &entry[next_idx].modfac_id
    sub r6, r3, #4                 // entry[next_idx].sentinel
    add r8, r3, #4                 // entry[next_idx].str_sentinel
    mov r7, #56
    LOAD_LOCAL ip, g_fx_bss_blocks
    mla r7, r2, r7, ip             // &g_fx_bss_blocks[next_idx]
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

// =====================================================================
// Engine::process & DSPModule::slot[19] trampolines + lazy vtable cloner
// =====================================================================
.macro PROC_TRAMP label, idx
\label:
    LOAD_LOCAL ip, g_fx_proc_hooks
    ldr ip, [ip, #(\idx * 4)]
    bx ip
.endm

PROC_TRAMP wake_process_trampoline,          0
PROC_TRAMP rockstar_process_trampoline,      1
PROC_TRAMP spacetape_process_trampoline,     2
PROC_TRAMP delay2290_process_trampoline,     3
PROC_TRAMP memorybbd_process_trampoline,     4
PROC_TRAMP hyperluminal_process_trampoline,  5
PROC_TRAMP bigsky_process_trampoline,        6
PROC_TRAMP mercuryx_process_trampoline,      7
PROC_TRAMP golden_process_trampoline,        8
PROC_TRAMP ventris_process_trampoline,       9
PROC_TRAMP blackhole_process_trampoline,    10
PROC_TRAMP leadstudio_process_trampoline,   11
PROC_TRAMP ambientclean_process_trampoline, 12

wake_slot19_trampoline:         mov ip, #0;  b common_slot19_tramp
rockstar_slot19_trampoline:     mov ip, #1;  b common_slot19_tramp
spacetape_slot19_trampoline:    mov ip, #2;  b common_slot19_tramp
delay2290_slot19_trampoline:    mov ip, #3;  b common_slot19_tramp
memorybbd_slot19_trampoline:    mov ip, #4;  b common_slot19_tramp
hyperluminal_slot19_trampoline: mov ip, #5;  b common_slot19_tramp
bigsky_slot19_trampoline:       mov ip, #6;  b common_slot19_tramp
mercuryx_slot19_trampoline:     mov ip, #7;  b common_slot19_tramp
golden_slot19_trampoline:       mov ip, #8;  b common_slot19_tramp
ventris_slot19_trampoline:      mov ip, #9;  b common_slot19_tramp
blackhole_slot19_trampoline:    mov ip, #10; b common_slot19_tramp
leadstudio_slot19_trampoline:   mov ip, #11; b common_slot19_tramp
ambientclean_slot19_trampoline: mov ip, #12; b common_slot19_tramp

clone_vtable_if_zero:
    push {r4, r5, lr}
    ldr r4, [r0, r3]
    cmp r4, ip
    popeq {r4, r5, pc}
    sub r4, r1, #36                // 36-byte Itanium ABI vtable prefix [-9..-1]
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
    // r0 = &g_fx_bss_vtables[r6] + 152 + 36 (Engine vtable vptr)
    LOAD_LOCAL r0, g_fx_bss_vtables
    mov r2, #292
    mla r0, r6, r2, r0
    add r0, r0, #188
    adr r1, stock_eng_vt_tbl
    ldr r1, [r1, r6, lsl #2]
    mov r2, #35
    mov r3, #32
    LOAD_LOCAL ip, g_proc_tramp_ptrs
    ldr ip, [ip, r6, lsl #2]
    bl clone_vtable_if_zero
    ldr r3, [r4, #0x270]
    str r0, [r3]
1:
    add sp, sp, #8
    pop {r4, r5, r6, pc}

// [0] ModFac_construct @ 0x1e88ac: dispatch custom 92..102 or stock 0..91
stub_modfac_dispatch:
    sub r2, r1, #92
    cmp r2, #MAX_FX_IDX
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

    // r0 = &g_fx_bss_vtables[r5] + 36 (DSPModule vtable vptr)
    LOAD_LOCAL r0, g_fx_bss_vtables
    mov r2, #292
    mla r0, r5, r2, r0
    add r0, r0, #36
    adr r1, stock_dsp_vt_tbl
    ldr r1, [r1, r5, lsl #2]
    mov r2, #38
    mov r3, #76
    LOAD_LOCAL ip, g_slot19_tramp_ptrs
    ldr ip, [ip, r5, lsl #2]
    bl clone_vtable_if_zero
    mov r1, r0
    pop {r4, r5, r6, lr}
    ldr pc, addr_modfac_tail

modfac_rtti_tbl:
    .word 0x017dc7a8, 0x017dc7a8, 0x017dcba8, 0x017dcb08, 0x017dca88, 0x017dcae8
    .word 0x017dcb08, 0x017dcb08, 0x017dcb08, 0x017dcb08, 0x017dcb08, 0x017dcb08, 0x017dcb08
stock_dsp_vt_tbl:
    .word 0x017de434, 0x017de434, 0x017df634, 0x017df364, 0x017df124, 0x017df2d4
    .word 0x017df364, 0x017df364, 0x017df364, 0x017df364, 0x017df364, 0x017df364, 0x017df364
stock_eng_vt_tbl:
    .word 0x017eba54, 0x017eba54, 0x017eebec, 0x017eeaf0, 0x017ee9f0, 0x017eea70
    .word 0x017eeaf0, 0x017eeaf0, 0x017eeaf0, 0x017eeaf0, 0x017eeaf0, 0x017eeaf0, 0x017eeaf0
orig_slot19_tbl:
    .word 0x00289de8, 0x00289de8, 0x00294fd0, 0x00292b48, 0x002932e8, 0x00297530
    .word 0x00292b48, 0x00292b48, 0x00292b48, 0x00292b48, 0x00292b48, 0x00292b48, 0x00292b48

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
// [2] DSPRegistry loop 2 @ 0x5d8fb8: insert all 11 names + advance r9 by 11
// =====================================================================
stub_dspreg_loop2:
    push {r4, lr}
    mov r4, #0
1:
    mov r0, r4
    bl load_fx_name_r0_idx
    add r0, sp, #256
    ldr ip, addr_stdstr_ctor
    blx ip
    add r1, sp, #256
    add r0, sp, #92
    ldr ip, addr_set_insert_str
    blx ip
    add r1, sp, #256
    add r0, sp, #96
    ldr ip, addr_set_insert_str
    blx ip
    add r0, sp, #256
    ldr ip, addr_stdstr_dtor
    blx ip
    add r4, r4, #1
    cmp r4, #NUM_FX
    bne 1b

    add r9, r9, #NUM_FX
    ldr r1, addr_str_AMP
    add r0, sp, #256
    pop {r4, pc}

// [3] Modulation (0..1), [24] Reverb/Delay (2..4 and 6..10), [25] Eq/Dynamics (5..5)
stub_modmenu_push:
    push {r4, r5, r6, r7, lr}
    sub sp, sp, #28
    add r5, sp, #164
    add r6, sp, #392
    mov r0, #0
    mov r7, #2
    b catmenu_push_common

stub_delmenu_push:
    push {r4, r5, r6, r7, lr}
    sub sp, sp, #28
    add r5, sp, #152
    add r6, sp, #428
    mov r4, r1
    // Push 2..4 (Space Tape, 2290 Dynamic, Memory BBD)
    mov r0, #2
1:
    push {r0, r3}
    bl push_name_to_r5
    pop {r0, r3}
    add r0, r0, #1
    cmp r0, #5
    bne 1b
    // Push 6..10 (BigSky MX, MercuryX, Golden Verb, Ventris Dual, Blackhole)
    mov r0, #6
2:
    push {r0, r3}
    bl push_name_to_r5
    pop {r0, r3}
    add r0, r0, #1
    cmp r0, #NUM_FX
    bne 2b
    mov r0, r6
    mov r1, r4
    mov r2, r5
    ldr ip, addr_catmap_insert
    blx ip
    add sp, sp, #28
    pop {r4, r5, r6, r7, pc}

stub_dynmenu_push:
    push {r4, r5, r6, r7, lr}
    sub sp, sp, #28
    add r5, sp, #176
    add r6, sp, #356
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
    LOAD_LOCAL r1, g_fx_name_ptrs
    ldr r1, [r1, r0, lsl #2]
    bx lr

// [6] g_all_fx_names epilogue @ 0x5e8884: append all 11 custom names to r8
stub_allfx_push:
    push {r0, r1, r2, r3, r4, r5, lr}
    sub sp, sp, #20
    mov r5, r8
    mov r4, #0
1:
    mov r0, r4
    bl push_name_to_r5
    add r4, r4, #1
    cmp r4, #NUM_FX
    bne 1b
    add sp, sp, #20
    pop {r0, r1, r2, r3, r4, r5, lr}
    add sp, sp, #36
    ldrd r4, r5, [sp]
    ldrd r6, r7, [sp, #8]
    ldr pc, addr_allfx_epilogue_cont

// [4] FX name->(id,cat) map @ 0x5bd9ec: OOB-safe r7=168 guard for all 11 FX
stub_fxmap_add:
    push {r4, r5, r6, r7, r8, r9, lr}
    sub sp, sp, #12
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
    mov r2, #168
    str r2, [sp, #4]
    mov r3, #56
    mul r3, r5, r3
    add r2, r3, #32                // proxy_vec
    LOAD_LOCAL r0, g_fx_bss_blocks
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
    LOAD_LOCAL r7, g_fx_bss_blocks
    str r3, [r7, r0]

    add r5, r5, #1
    cmp r5, #NUM_FX
    bne 1b

    add r3, sp, #40
    ldr r0, [r3, #0x360]
    add sp, sp, #12
    pop {r4, r5, r6, r7, r8, r9, pc}

// [5] FX block preset directories @ 0x5c354c: "Chorus/" + 11 custom dirs
stub_fxdir_add:
    push {r4, r5, r6, r7, r8, lr}
    sub sp, sp, #16
    mov r4, r0
    str r5, [sp, #0]
    add r2, sp, #40
    add r2, r2, #864
    ldr ip, addr_fxdir_insert
    blx ip

    mov r6, #0
    adr r7, fx_cat_bss_tbl
    LOAD_LOCAL r8, g_fx_dir_ptrs
1:
    ldr r1, [r8, r6, lsl #2]
    mov r0, r5
    ldr ip, addr_cxx11_str_ctor
    blx ip

    mov r2, #56
    mul r2, r6, r2
    add r2, r2, #32
    LOAD_LOCAL r0, g_fx_bss_blocks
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
    cmp r6, #NUM_FX
    bne 1b

    add sp, sp, #16
    pop {r4, r5, r6, r7, r8, pc}

fx_cat_bss_tbl:
    .word 0x0312cf40, 0x0312cf40, 0x0312d578, 0x0312cc2c, 0x0312cc00, 0x0312d038
    .word 0x0312cc2c, 0x0312cc2c, 0x0312cc2c, 0x0312cc2c, 0x0312cc2c
fx_cat_tbl:
    .byte 7, 7, 11, 15, 11, 8, 15, 15, 15, 15, 15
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

custom_tpl_tbl:
    .byte 71, 71, 97, 105, 103, 13, 105, 105, 105, 105, 105, 105, 105
    .balign 4

// [7] name_tbl1 lookup @ 0x7a0dc
stub_name_7a0dc:
    mov r0, r7
    sub ip, r3, #168
    cmp ip, #MAX_FX_IDX
    bls 1f
    ldr r2, addr_name_tbl1
    ldr r1, [r2, r3, lsl #2]
    bx lr
1:
    LOAD_LOCAL r1, g_fx_name_ptrs
    ldr r1, [r1, ip, lsl #2]
    bx lr

// [8] name_tbl1 bounds lookup @ 0xa0cb4
stub_name_a0cb4:
    sub ip, r3, #168
    cmp ip, #MAX_FX_IDX
    bls 1f
    cmp r3, #166
    ldrls pc, addr_a0d9c
    movw r3, #0x8610
    ldr pc, addr_a0cc0
1:
    LOAD_LOCAL r0, g_fx_name_ptrs
    ldr r1, [r0, ip, lsl #2]
    add r6, sp, #20
    mov r0, r6
    ldr ip, addr_stdstr_ctor
    blx ip
    ldr pc, addr_a0ccc

// [9] tag_tbl name scan loop @ 0x3b44e0
stub_tag_loop:
    add r10, r10, #1
    cmp r10, #167
    moveq r10, #168
    sub r3, r10, #168
    cmp r3, #MAX_FX_IDX
    bls 1f
    cmp r10, #MAX_FX_ID
    ldrhi pc, addr_3b4b1c
    ldr pc, addr_3b44ec
1:
    LOAD_LOCAL ip, g_fx_name_ptrs
    ldr r3, [ip, r3, lsl #2]
    ldr pc, addr_3b44f0

// [10] tag_tbl load @ 0x3b4abc
stub_tag_load:
    sub ip, r10, #168
    cmp ip, #MAX_FX_IDX
    bls 1f
    ldr r3, addr_tag_tbl
    ldr r1, [r3, r10, lsl #2]
    bx lr
1:
    LOAD_LOCAL r3, g_fx_tag_ptrs
    ldr r1, [r3, ip, lsl #2]
    bx lr

// [11] FX ui_desc_tbl @ 0x3ec9c4 & 0x3ed6ec
stub_fx_ui_desc:
    add r1, sp, #312
    sub ip, r7, #168
    cmp ip, #MAX_FX_IDX
    bls 1f
    ldr r3, addr_ui_desc_tbl
    ldr r2, [r3, r7, lsl #2]
    bx lr
1:
    LOAD_LOCAL ip, g_fx_ui_desc_hook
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

// [12] FX qml_tbl @ 0x3eca0c & 0x3ed734 (preserve r2!)
stub_fx_qml:
    ldr r3, addr_qml_tbl
    sub ip, r7, #168
    cmp ip, #MAX_FX_IDX
    bls 1f
    ldr r1, [r3, r7, lsl #2]
    bx lr
1:
    adr r1, custom_tpl_tbl
    ldrb ip, [r1, ip]
    ldr r1, [r3, ip, lsl #2]
    bx lr

// [13] FX flag_tbl @ 0x3ee7e4 & [14] 0x3ef764
stub_fx_flag_3ee:
    ldr r0, [sp, #0x50]
    b 1f
stub_fx_flag_3ef:
    ldr r0, [sp, #0x60]
1:
    sub ip, r2, #168
    cmp ip, #MAX_FX_IDX
    movls r1, #0
    bxls lr
    ldr r3, addr_flag_tbl
    ldr r1, [r3, r2, lsl #2]
    bx lr

// Shared lookup: r3 = sl (DSPRegistry*), r12 = fx_id (168..178) -> returns r0 = mod_ptr
lookup_fx_modptr:
    sub ip, ip, #168
    mov r1, #56
    LOAD_LOCAL r2, g_fx_bss_blocks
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

// [15] DSPModule activate @ 0x3a5f30
stub_dspmod_activate:
    sub ip, r1, #168
    cmp ip, #MAX_FX_IDX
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

// [16] DSPModule preset apply guard @ 0x3aaa68
stub_dspmod_3aaa68:
    sub ip, r2, #168
    cmp ip, #MAX_FX_IDX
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

// [17] DSPModule cleanup/reset guard @ 0x3abd84
stub_dspmod_3abd84:
    sub r3, r6, #168
    cmp r3, #MAX_FX_IDX
    ldrls pc, addr_3abdc8
    sub r3, r6, #1
    cmp r3, #165
    ldrls pc, addr_3abdc8
    ldr pc, addr_3abd90

// [18] unk_8d28 name loop @ 0x3b69d8
stub_unk8d28_loop:
    add r6, r6, #1
    sub r3, r6, #168
    cmp r3, #MAX_FX_IDX
    bls 1f
    cmp r6, #MAX_FX_ID
    ldrhi pc, addr_3b6a2c
    ldr pc, addr_3b69e4
1:
    LOAD_LOCAL ip, g_fx_name_ptrs
    ldr r1, [ip, r3, lsl #2]
    ldr pc, addr_3b69e8

// [19] unk_8d28[r6] load @ 0x3b69f8
stub_unk8d28_load:
    ldr r3, addr_unk8d28
    sub ip, r6, #168
    cmp ip, #MAX_FX_IDX
    bls 1f
    ldr r2, [r3, r6, lsl #2]
    bx lr
1:
    adr r2, custom_tpl_tbl
    ldrb ip, [r2, ip]
    ldr r2, [r3, ip, lsl #2]
    bx lr

// [20] unk_9418 name loop @ 0x3c2314
stub_unk9418_loop:
    add r4, r4, #1
    sub r3, r4, #168
    cmp r3, #MAX_FX_IDX
    bls 1f
    cmp r4, #MAX_FX_ID
    ldrhi pc, addr_3c2368
    ldr pc, addr_3c2320
1:
    LOAD_LOCAL ip, g_fx_name_ptrs
    ldr r1, [ip, r3, lsl #2]
    ldr pc, addr_3c2324

// [21] unk_9418[r4] load @ 0x3c2334
stub_unk9418_load:
    ldr r3, addr_unk9418
    sub ip, r4, #168
    cmp ip, #MAX_FX_IDX
    bls 1f
    ldr r2, [r3, r4, lsl #2]
    bx lr
1:
    adr r2, custom_tpl_tbl
    ldrb ip, [r2, ip]
    ldr r2, [r3, ip, lsl #2]
    bx lr

// [22] DSPModule slot assign @ 0x3a653c
stub_dspmod_3a653c:
    str r3, [sp, #28]
    sub ip, r6, #168
    cmp ip, #MAX_FX_IDX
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

// [23] PatchEngine::selectActiveEngine tail @ 0x3d47b0 (loop 0..9, tail-call 10)
stub_proxy_engine_switch:
    add r0, r0, #4
    ldr ip, addr_proxy_vec_switch
    blx ip

    push {r6, r7}
    LOAD_LOCAL r6, g_fx_bss_blocks
    add r6, r6, #32
    mov r7, #MAX_FX_IDX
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

// [26] PatchEngine ParamGroup attach load @ 0x3d26cc (168..178)
stub_pg_attach_load:
    add r0, r4, #8
    ldr r7, [r2, #28]
    sub ip, r5, #168
    cmp ip, #MAX_FX_IDX
    ldrhi r1, [r1, r5, lsl #2]
    bxhi lr
    mov r1, #56
    mul ip, r1, ip
    LOAD_LOCAL r1, g_fx_bss_blocks
    add r1, r1, ip
    ldr r1, [r1, #44]
    bx lr

// [27] PatchEngine m_groupAttached[fx_id] @ 0x3d2720: skip OOB write for 168..178
stub_pg_attached_flag:
    sub ip, r5, #168
    cmp ip, #MAX_FX_IDX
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

// =====================================================================
// .rodata: Custom FX names, tags, and preset directory names
// =====================================================================
    .section .rodata, "a", %progbits
str_wake_chorus:           .asciz "Wake Chorus"
str_rockstar:              .asciz "RockStar"
str_spacetape:             .asciz "Space Tape"
str_delay2290:             .asciz "2290 Dynamic"
str_memorybbd:             .asciz "Memory BBD"
str_hyperluminal:          .asciz "Hyper Luminal"
str_bigsky_mx:             .asciz "BigSky MX"
str_mercuryx:              .asciz "MercuryX"
str_golden_verb:           .asciz "Golden Verb"
str_ventris_dual:          .asciz "Ventris Dual"
str_blackhole:             .asciz "Blackhole"
str_lead_studio:           .asciz "Lead Studio"
str_ambient_clean:         .asciz "Ambient Clean"

str_wake_chr:              .asciz "Wake Chr"
str_rockstar_tag:          .asciz "RockStar"
str_spacetape_tag:         .asciz "Spc Tape"
str_delay2290_tag:         .asciz "2290 Dyn"
str_memorybbd_tag:         .asciz "Mem BBD"
str_hyperlum_tag:          .asciz "Hyp Lum"
str_bigsky_tag:            .asciz "BigSky"
str_mercuryx_tag:          .asciz "MercuryX"
str_golden_tag:            .asciz "Gld Verb"
str_ventris_tag:           .asciz "Ventris"
str_blackhole_tag:         .asciz "Blkhole"
str_lead_tag:              .asciz "Lead Dly"
str_ambient_tag:           .asciz "Amb Cln"

str_wake_chorus_dir:       .asciz "Wake Chorus/"
str_rockstar_dir:          .asciz "RockStar/"
str_spacetape_dir:         .asciz "Space Tape/"
str_delay2290_dir:         .asciz "2290 Dynamic/"
str_memorybbd_dir:         .asciz "Memory BBD/"
str_hyperluminal_dir:      .asciz "Hyper Luminal/"
str_bigsky_dir:            .asciz "BigSky MX/"
str_mercuryx_dir:          .asciz "MercuryX/"
str_golden_dir:            .asciz "Golden Verb/"
str_ventris_dir:           .asciz "Ventris Dual/"
str_blackhole_dir:         .asciz "Blackhole/"
str_lead_dir:              .asciz "Lead Studio/"
str_ambient_dir:           .asciz "Ambient Clean/"
