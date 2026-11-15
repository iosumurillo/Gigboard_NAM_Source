// trampoline_ui.S -- ARM32 stubs injected into Evil's R+E code cave to route
// Amp1 / Amp2 UI descriptor and tag lookups through libnam_hook.so resolvers.
//
// Fixed 16-byte header at offset 0 (relocated in place by nam_elf_patch_amp_ui):
//   +0x00: b stub_ui_desc        (entry called from 0x3ece34 / 0x3ed2f0 via blx ip)
//   +0x04: b stub_ui_tag         (entry called from 0x3ece98 / 0x3ed354 via blx ip)
//   +0x08: hook_slot_ui_desc_lit (.word VA of BSS slot filled by libnam_preload.so)
//   +0x0c: hook_slot_ui_tag_lit  (.word VA of BSS slot filled by libnam_preload.so)
//
// Input register: r5 = UI_ID (uint32_t).
// Output register: r2 = AmpUiSlot* (stub_ui_desc), r1 = const char* tag (stub_ui_tag).
// Preserves r5, callee-saved regs, and all non-output caller-saved regs.

    .syntax unified
    .arm
    .text
    .global _start
_start:
    b     stub_ui_desc
    b     stub_ui_tag
hook_slot_ui_desc_lit:
    .word 0x00000000
hook_slot_ui_tag_lit:
    .word 0x00000000

stub_ui_desc:
    stmdb sp!, {r0, r1, r3, lr}
    ldr   r0, hook_slot_ui_desc_lit
    ldr   ip, [r0]
    cmp   ip, #0
    beq   1f
    mov   r0, r5
    blx   ip
    mov   r2, r0
    ldmia sp!, {r0, r1, r3, pc}
1:
    cmp   r5, #53
    movcs r1, #0x0f
    movcc r1, r5
    mov   r0, #364
    movw  r3, #0xf09c
    movt  r3, #0x0315
    mla   r2, r1, r0, r3
    ldmia sp!, {r0, r1, r3, pc}

stub_ui_tag:
    stmdb sp!, {r0, r2, r3, lr}
    ldr   r0, hook_slot_ui_tag_lit
    ldr   ip, [r0]
    cmp   ip, #0
    beq   2f
    mov   r0, r5
    blx   ip
    mov   r1, r0
    ldmia sp!, {r0, r2, r3, pc}
2:
    cmp   r5, #53
    movcs r2, #0x0f
    movcc r2, r5
    movw  r3, #0xb990
    movt  r3, #0x0181
    ldr   r1, [r3, r2, lsl #2]
    ldmia sp!, {r0, r2, r3, pc}
