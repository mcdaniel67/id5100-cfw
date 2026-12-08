    .section .text.scheduler,"ax"
    .global _aprs_scheduler_entry
    .type _aprs_scheduler_entry, @function
_aprs_scheduler_entry:
    bsr.a _aprs_ptt_poc_step
    mov.l #0xfff82f43, r5
    jmp r5
