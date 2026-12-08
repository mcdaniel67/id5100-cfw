/*
 * Platform entry points. Everything here is hand-written and pinned
 * instruction for instruction by tools/target/verify_platform.py.
 *
 *   plat_entry  boot-descriptor slot 0xFFF0047C -> here. Zero the pool
 *               header so no "armed" survives a warm reset, then the stock
 *               app entry. No input, no branch: it cannot divert.
 *   plat_arm    replaces `bsr.w fff62ec3; cmp #1,r6` at 0xFFF63250. Runs
 *               the QUICK+power check first; if it enters the update
 *               listener it never returns, so we never arm. Then arm and
 *               replay the displaced compare (flags feed the beq.s at
 *               0xFFF63255; rts and the filler nop keep them).
 *   dbg_entry   replaces `mov.l r7,r1; bsr.w fff42a6c` at 0xFFF42C2A.
 *               Gate first: unarmed means exactly the stock call.
 *   page_entry  page-handler table word 0xFFFA5278 (stock 0xFFF335D5, the
 *               version page builder) -> here.
 *   tick_entry  both `bsr.a fff42ef2` (SCI5 service, every operating-loop
 *               pass) at 0xFFF63C4F and 0xFFF63D2D -> here. Unarmed: tail-jump
 *               to the stock service. Armed: tick_wrap (C). Unarmed: tail-jump to
 *               the stock builder with every register and the return address
 *               untouched. Armed: page_wrap (C) calls it, then the overlay.
 */
        .equ PLAT_POOL,   0x0001c000
        .equ PLAT_MAGIC,  0x4e49374f
        .equ APP_ENTRY,   0xfff024d3
        .equ QUICK_CHECK, 0xfff62ec3
        .equ STOCK_BYTE,  0xfff42a6c
        .equ PAGE_BUILDER, 0xfff335d5
        .equ SCI5_SERVICE, 0xfff42ef2

        .section .text.entry, "ax"
        .global _plat_entry
_plat_entry:
        mov.l   #PLAT_POOL, r5
        mov.l   #0, [r5]
        mov.l   #0, 4[r5]
        mov.l   #0, 8[r5]
        mov.l   #0, 12[r5]
        mov.l   #APP_ENTRY, r5
        jmp     r5

        .global _plat_arm
_plat_arm:
        mov.l   #QUICK_CHECK, r14
        jsr     r14
        mov.l   #0x1c260, r14
        mov.l   #0, [r14]                /* reset link watchdog after QUICK */
#ifdef BEACON_BUILD
        mov.l   #0xfffcdd08, r14
        jsr     r14                     /* reset our state after QUICK check */
#endif
        mov.l   #PLAT_POOL, r14
        mov.l   #PLAT_MAGIC, r15
        mov.l   r15, [r14]
        cmp     #1, r6
        rts

        .global _dbg_entry
_dbg_entry:
        mov.l   r7, r1
        mov.l   #PLAT_POOL, r14
        mov.l   [r14], r14
        cmp     #PLAT_MAGIC, r14
        beq     1f
        mov.l   #STOCK_BYTE, r14
        jmp     r14                     /* unarmed: tail-call stock */
1:
        bra.a   _dbg_on_byte            /* armed: C, r1 = byte */

        .global _page_entry
_page_entry:
        mov.l   #PLAT_POOL, r14
        mov.l   [r14], r14
        cmp     #PLAT_MAGIC, r14
        beq     1f
        mov.l   #PAGE_BUILDER, r14
        jmp     r14                     /* unarmed: exactly stock */
1:
        bra.a   _page_wrap              /* armed: C wrapper, args untouched */

        .global _tick_entry
_tick_entry:
        mov.l   #PLAT_POOL, r14
        mov.l   [r14], r14
        cmp     #PLAT_MAGIC, r14
        beq     1f
        mov.l   #SCI5_SERVICE, r14
        jmp     r14                     /* unarmed: exactly stock */
1:
        bra.a   _tick_wrap              /* armed: C wrapper */

#ifdef INTEGRATED_BUILD
/* Replaces stock mapper call + mov r1,r5. Replay the register transfer after
 * our wrapper; outside the platform gate call exactly the stock mapper. */
        .global _ui_key_entry
_ui_key_entry:
        mov.l   #PLAT_POOL, r14
        mov.l   [r14], r14
        cmp     #PLAT_MAGIC, r14
        beq     1f
        mov.l   #0xfff3a371, r14
        bra.b   2f
1:
        mov.l   #0xfffcdd10, r14
2:
        jsr     r14
        mov.l   r1, r5
        rts
#endif
