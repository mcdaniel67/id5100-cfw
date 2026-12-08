/* Fixed API: platform variant calls tick/reset; TPU3 vector calls ISR.
 * All are normal ABI calls under the existing stock dispatchers. */
.section .text.api,"ax"
.global _beacon_isr_entry, _beacon_tick_entry, _beacon_reset_entry
_beacon_isr_entry:
    bra.a _aprs_tgi3a_entry
_beacon_tick_entry:
#ifdef BEACON_AUTO
    bra.a _beacon_auto_tick
#else
    bra.a _aprs_ptt_poc_step
#endif
_beacon_reset_entry:
    bra.a _aprs_beacon_reset

/* BEACON_AUTO: the autonomous runner rides the platform's proven periodic hook
 * (0xFFFCDD04, called from tick_wrap ~1216x/s) instead of hooking a main-image
 * site. The scheduler-hook build (0xFFF63E2A) hung the radio on every boot and
 * its byte order/replay target could not be settled from the export, so that
 * site stays stock until it is proven separately. */
#ifdef BEACON_AUTO
.section .text.api,"ax"
.global _beacon_auto_tick
_beacon_auto_tick:
    bsr.a _aprs_run_step
    bra.a _aprs_ptt_poc_step
#endif
