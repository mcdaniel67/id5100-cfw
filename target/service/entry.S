.section .text.api,"ax"
.global _beacon_isr_entry, _beacon_tick_entry, _beacon_reset_entry, _integrated_page_entry
_beacon_isr_entry:
    bra.a _aprs_tgi3a_entry
_beacon_tick_entry:
    bra.a _integrated_tick
_beacon_reset_entry:
    bra.a _integrated_reset
_integrated_page_entry:
    bra.a _integrated_page
.global _integrated_ui_action_entry
_integrated_ui_action_entry:
    bra.a _aprs_ui_action
/* Page-handler table word for screen 1 (top MENU, stock FFF2E062). Unarmed:
 * exactly stock, every register and the return address untouched (same gate
 * as the platform's page_entry). Armed: build the stock page, then label the
 * APRS item. */
.global _integrated_menu_entry
_integrated_menu_entry:
    bra.a _integrated_menu_gate

.section .text,"ax"
.global _integrated_menu_gate
_integrated_menu_gate:
    mov.l #0x0001c000, r14
    mov.l [r14], r14
    cmp #0x4e49374f, r14
    beq 1f
    mov.l #0xfff2e062, r14
    jmp r14
1:
    bra.a _aprs_menu_page

/* FFF3B6E5 replaces movu.b r7,r1 and the call to FFF3D2F0. At the
 * call site r4 is the band and r9 is the previous raw dial counter.
 * The stock routine has already consumed the current counter.
 * Keep the stock argument registers intact on the fallback path. */
.global _aprs_dial_entry, _aprs_dial_entry_end, _aprs_dial_steps
_aprs_dial_entry:
    mov.l #0x1c000, r14
    mov.l [r14], r14
    cmp #0x4e49374f, r14
    bne 1f
    cmp #1, r4
    bgtu 1f
    mov.l #_aprs_dial_owner, r14
    movu.b [r14], r14
    cmp r4, r14
    bne 1f
    mov.l #0x13983, r14
    movu.w [r14], r14
    cmp #0, r14
    bne 1f
    mov.l #0x139d7, r14
    movu.b [r14], r14
    cmp #0, r14
    bne 1f
    mov.l #0xacfc, r14
    movu.b [r14], r14
    cmp #0, r14
    bne 1f
    mov.l #0xcfc, r14
    btst #6, [r14].b
    beq 1f
    mov.l #0xce9, r14
    movu.b [r14], r14
    sub #1, r14
    cmp #3, r14
    bgtu 1f
    mov.l #0x12005, r14
    movu.b [r4, r14], r1
    sub r9, r1
    mov.b r1, r1
    mov.l #_aprs_dial_steps, r14
    mov.b [r4, r14], r2
    add r2, r1
    min #127, r1
    max #-127, r1
    mov.b r1, [r4, r14]
    rts
1:
    movu.b r7, r1
    mov.l #0xfff3d2f0, r14
    jmp r14
_aprs_dial_entry_end:

.section .bss.aprs_dial_steps, "aw", @nobits
_aprs_dial_steps:
    .space 2

#ifdef APRS_F_SWAP
/* Direct branches, no call frames. Only r1..r3 participate in the copy.
 * Both continuations overwrite the flags before any conditional branch. */
.section .text.fswap,"ax"
.macro frow back
    mov.l #0x1c000, r3
    mov.l [r3], r3
    cmp #0x4e49374f, r3
    bne 2f
    cmp #0xfffbe862, r2
    beq 1f
    cmp #0xfffbe867, r2
    beq 1f
    cmp #0xfffbe86c, r2
    bne 2f
1:
    add #0x1c7e0-0xfffbe862, r2
    mov.l #5, r3
    smovf
    add #0xfffbe862-0x1c7e0, r2
    bra.a \back
2:
    mov.l #5, r3
    smovf
    bra.a \back
.endm
.global _f_home_row, _f_list_row
_f_home_row:
    mov.l r7, r1
    frow _f_home_back
_f_list_row:
    frow _f_list_back
#endif
