/*
 * Recovery guard: the ID-5100's PTT+PF3.
 *
 * Stock Reset (0xFFFFC633) ends with
 *
 *     mov.l #0xffffbfe8, r5 ; mov.l [r5], r4 ; mov.l 124[r4], r5 ; jmp r5
 *
 * so it enters the app through the boot-descriptor word at 0xFFF0047C
 * (stock value 0xFFF024D3). recovery-guard.toml repoints that word here.
 *
 * If MIC_PTT (P86 = PORT8 bit 6, 0x8C048, active low) reads low on every one
 * of GUARD_SAMPLES consecutive samples, we jump to 0xFFFFC66E. That is
 * Reset's own "signature missing" path: port init (0xFFFFE019), DR5 bit 5,
 * SCI1 init (0xFFFFC1BB), then the resident boot server 0xFFFFC6D3, which
 * answers the stock updater on SCI5 and never returns. Otherwise, at the
 * first high sample, we jump to the stock app entry 0xFFF024D3 unchanged.
 *
 * Runs in Reset's context, so the contract is narrow on purpose:
 *   - no stack, no RAM, no peripheral writes: only reads PORT8;
 *   - clobbers r2-r5 only. The app entry overwrites r3/r4 and sets
 *     ISP/USP itself; nothing it reaches reads r1-r5 first
 *     (notes/BOOT-BLOCK.md);
 *   - P86 reads correctly from reset state: DDR8 bit 6 resets to input, and
 *     the stock app reads PORT8 bit 6 without ever enabling ICR8.
 *
 * Normal boot (PTT released) costs one PORT read and one branch.
 */

        .equ PORT8,          0x0008c048
        .equ MIC_PTT_BIT,    6
        .equ BOOT_SERVER,    0xffffc66e   /* Reset's signature-mismatch path */
        .equ APP_ENTRY,      0xfff024d3   /* stock [0xFFF00400 + 0x7C]        */

        /* At most 100 MHz ICLK and >= 4 cycles per inner pass, so each sample
         * is >= 1 ms apart and the hold time is >= 50 ms. A slower clock
         * only makes it longer. A slow-rising pull-up at power-on fails the
         * "all low" test and boots the app. */
        .equ GUARD_SAMPLES,  50
        .equ GUARD_SPIN,     25000

        .section .text.guard, "ax"
        .global _recovery_guard
_recovery_guard:
        mov.l   #PORT8, r4
        mov.l   #GUARD_SAMPLES, r3
1:
        btst    #MIC_PTT_BIT, [r4].b
        bne     2f                      /* high = released: boot the app */
        mov.l   #GUARD_SPIN, r2
3:
        sub     #1, r2
        bne     3b
        sub     #1, r3
        bne     1b
        mov.l   #BOOT_SERVER, r5        /* held for the whole window */
        jmp     r5
2:
        mov.l   #APP_ENTRY, r5
        jmp     r5
