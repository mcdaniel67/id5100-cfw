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
