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
