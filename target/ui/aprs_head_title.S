#include "aprs_head_title.h"

.syntax unified
.cpu cortex-m3
.thumb

/* Replaces the BL to the title painter at 0803EA3C. r4 is the published
 * settings block, and r0-r3 plus two stack arguments are the original call.
 * Tail-branch so the stock painter sees the same stack and return address. */
.section .text.aprs_title, "ax", %progbits
.thumb_func
.global aprs_title
aprs_title:
    ldrb.w  r12, [r4, #0x88]
    cmp.w   r12, #9
    bne     1f
    ldrb.w  r12, [r4, #0x89]
    cmp.w   r12, #85
    bne     1f
    ldrb.w  r12, [r4, #0x8a]
    cmp.w   r12, #0
    bne     1f
    ldrh.w  r12, [r4, #0x8e]
    sub.w   r12, r12, #APRS_HEAD_TITLE_TAG_LO
    cmp.w   r12, #(APRS_HEAD_TITLE_TAG_HI << 8)
    bne     1f
    adr     r0, aprs_caption
1:  b.w     stock_title
.balign 4
aprs_caption:
    .ascii  "APRS\0"
.balign 4

.section .head_hook, "ax", %progbits
.thumb_func
.global title_hook
title_hook:
    bl      aprs_title
