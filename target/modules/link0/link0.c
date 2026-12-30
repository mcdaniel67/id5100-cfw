/* NI7O4 tick module: the companion link to the XIAO on SCI4 (notes/LINK.md).
 * Embedded as link4.bin by a --companion build; also loadable over the debug cable.
 *
 * Outbound (CP322 TxD4 -> XIAO D7), in priority order:
 *   LINK_T_AX25    committed ARX1 receiver slots
 *   replies        receipts, remote-input and phone frame results
 *   LINK_T_HELLO   polls; everything the XIAO says is an answer to one (P05)
 *   LINK_T_STATE   both sides, ~5 Hz while remote control is on
 *   LINK_T_RUN     changed 48-byte chunks of the 0x444-byte display block MAIN
 *                sends the head (RAM 0xC94), found by checksum
 *   LINK_T_COMMIT  after a sweep that sent runs: the receiver publishes a snapshot
 *   LINK_T_RUN     background refresh, one chunk per ~100 ms, so a XIAO that
 *                rebooted or lost bytes converges without being asked
 *   LINK_T_STATS   counters every ~2 s
 *
 * Quiet until something needs it: SCI4 and the DTC are released after ~1 s idle.
 * Unload through tools/link0.py, which stops both after clearing the pointer.
 * The display block is built by foreground code (stock sender FFF8F81C and
 * our home builder), and this tick runs in the foreground too, so a run never
 * straddles a half-built block. */
#include "../../platform/plat.h"
#include "../aprsrx/afsk.h"
#include "../../../hardware/xiao-kiss/main/frames.h"

#define BLOCK_ADDR 0xc94u
#define BLK(i) R(BLOCK_ADDR + (i))
#define REFRESH_TICKS 113u /* ~100 ms at ~1130 passes/s */
#define STATS_TICKS 2260u  /* ~2 s */
#define IDLE_OFF 1130u     /* return SCI4 to module stop after ~1 s idle */

#ifdef MODULE_HOST_TEST
#define R(a) registers[a]
#define L(a) words[(a) / 4]
#define ADC16(a) ((uint16_t)(registers[a] << 8 | registers[(a) + 1]))
#define SLOTS(base) fake_slots
void host_tx(uint8_t b);
void host_tdr(uint8_t b); /* the test checks the CPU never writes TDR under the DTC */
#define TDR_WRITE(b) host_tdr(b)
#else
#define R(a) (*(volatile uint8_t *)(a))
#define L(a) (*(volatile uint32_t *)(a))
#define ADC16(a) (*(volatile uint16_t *)(a))
#define SLOTS(base) ((const volatile struct afsk_frame *)(base))
#define TDR_WRITE(b) (R(0x88263) = (b))
#endif
#include "../../link_msg.h"
#include "../../link_companion.h"
#include "../../ais_tap.h"
#define COMP ((struct link_companion *)&R(LINK_COMP_ADDR))
#define BOX ((volatile struct link_msg_box *)&R(LINK_MSG_BOX_ADDR))
#define MSGST ((volatile struct link_msg_state *)&R(LINK_MSG_STATE_ADDR))
#define OFFER_WINDOW 3000u /* passes: a paced ~100-byte offer takes ~0.3 s */
#define STOP (1u << 27)
#define MSTP L(0x80014)
#define SCR R(0x88262)
#define SSR R(0x88264)
#define BRR R(0x88261)

struct link {
    /* ARX1 follower */
    uint32_t base, next;
    /* output */
    unsigned n, pos, wait, idle;
    uint8_t saved, on, dirty, commit_due, gen;
    /* display */
    unsigned cursor, refresh_at;
    uint32_t passes, last_refresh, last_stats;
    uint32_t ax_lost, ax_sent, runs, commits, refreshes, wire_lost;
    uint8_t run[3 + LINK_RUN_MAX];
};
static struct link k;
/* link3 (LINK_INPUT) would overflow into the display shadow at 0x1E000, so its
 * transmit buffer lives outside the image in free module-window RAM, like the
 * shadow: 0x1E448..0x1E6DF, below the message box at 0x1E700. Every frame is
 * fully encoded before it is sent, so it needs no initialization. */
#define WIRE_ADDR 0x1e448u
typedef char wire_below_box[WIRE_ADDR + MAX_WIRE <= 0x1e700u ? 1 : -1];
#define WIRE ((uint8_t *)&R(WIRE_ADDR)) /* foreground-only buffer */
/* link4: MAIN -> XIAO through the DTC (notes/LINK.md "link4"). When the DTC
 * is busy or stalled the CPU sends one byte per pass at the same baud rate.
 * No CPU interrupt: TXI4 (vector 232) activates the DTC, whose vector table
 * base is this image (DTCVBR must be 4 KB aligned; link4.ld puts the TXI4 word
 * at +3A0h). IPR stays 0, so the completion request never reaches the CPU.
 * The XIAO paces its bytes for this foreground reader. Stop the DTC
 * before unloading: tools/link0.py unload does. */
#define ISELR232 0x871e8u
#define IR232 0x870e8u
#define IER1D 0x8721du
#define DTC_CR 0x87400u
#define DTC_VBR 0x87404u
#define DTC_ADMOD 0x87408u
#define DTC_ST 0x8740cu
#define MSTPA L(0x80010)
#define MSTPA27 (1u << 27)
#define VEC_BASE 0x1d000u
#define TDR_ADDR 0x88263u
#define DTC_RETRY 67800u   /* ~60 s before trying the DTC again after a failure */
#define DTC_WAIT (256u * (153600u / LINK_BAUD)) /* passes one DTC frame may take (664 B is ~49 at 153,600) */
#define STALL_IDLE 4u      /* passes of an idle transmitter with bytes left: stalled */
struct dtc_rec { uint8_t mra, mrb; uint16_t reserved; uint32_t sar, dar; uint16_t cra, crb; };
/* Written back by the DTC after every transfer: every access must be a real
 * load or store, in program order. */
static volatile struct dtc_rec txrec __attribute__((aligned(4)));
#ifdef MODULE_HOST_TEST
#define DEV(p) ((uint32_t)((const uint8_t *)(p) - registers))
static void host_dtc_kick(void);
#else
#define DEV(p) ((uint32_t)(p))
__attribute__((section(".dtcv232"), used)) const uint32_t dtc_vector_txi4 = (uint32_t)(uintptr_t)&txrec;
#endif
static struct { /* tools/link0.py decodes this (20 bytes) */
    uint32_t fail_at, kicks, refused, stalls;
    uint8_t on, was_stopped, idle;
} dtc;
/* What the hardware looked like when the last DTC frame stalled (24 bytes).
 * Only the debug cable reads it: volatile + used, or -Os drops the stores. */
static volatile struct {
    uint32_t passes, sar, kicks;
    uint16_t cra, n;
    uint8_t ssr, scr, ier1d, iselr, ir, dtcst;
} stall __attribute__((used));
static int dtc_free(void) { return !(R(DTC_ST) & 1); }
/* No display shadow: a Fletcher-style 32-bit sum per LINK_RUN_MAX chunk
 * (92 bytes instead of 0x444; link4's code needs the room). A changed chunk
 * is sent whole; a sum collision is repaired by the background refresh. */
#define CHUNKS ((LINK_BLOCK + LINK_RUN_MAX - 1) / LINK_RUN_MAX)
#define CHUNKS_PER_TICK 3u
static uint32_t sums[CHUNKS];
static unsigned chunk_len(unsigned c) {
    unsigned at = c * LINK_RUN_MAX;
    return LINK_BLOCK - at < LINK_RUN_MAX ? LINK_BLOCK - at : LINK_RUN_MAX;
}
static uint32_t chunk_sum(unsigned c) {
    uint16_t a = 0x5a5a, b = 0;
    for (unsigned i = c * LINK_RUN_MAX, end = i + chunk_len(c); i < end; i++) {
        a = (uint16_t)(a + BLK(i));
        b = (uint16_t)(b + a);
    }
    return (uint32_t)b << 16 | a;
}
static void force_resend(void) { /* every chunk differs: the next sweep sends all */
    for (unsigned c = 0; c < CHUNKS; c++)
        sums[c] = ~chunk_sum(c);
    k.cursor = 0;
}
static __attribute__((noinline)) void txi_off(void) { /* end of a frame: TIE, then TXI4's IER bit, then routing */
    SCR &= (uint8_t)~0x80u;
    R(IER1D) &= (uint8_t)~1u;
    R(ISELR232) = 0;
    R(IR232) = 0;
}
static void dtc_stop(void) { /* TXI4 and the DTC back to the stock state */
    txi_off();
    if ((R(DTC_ST) & 1) && L(DTC_VBR) == VEC_BASE) {
        R(DTC_ST) = 0;
        if (dtc.was_stopped) MSTPA |= MSTPA27;
    }
    txrec.cra = 0;
    dtc.on = 0;
}
static void dtc_start(void) { /* between frames, SCI4 running */
    if (!dtc_free()) { /* someone else owns the DTC */
        dtc.refused++;
        dtc.fail_at = k.passes;
        return;
    }
    dtc.was_stopped = (MSTPA & MSTPA27) != 0;
    MSTPA &= ~MSTPA27;
    R(DTC_ADMOD) = 0; /* full-address records */
    L(DTC_VBR) = VEC_BASE;
    R(ISELR232) = 0;
    R(IR232) = 0;
    txrec.cra = 0;
    R(DTC_ST) = 1;
    dtc.on = 1;
}
/* A frame that does not finish is abandoned, never repaired: record what the
 * hardware looked like, quiesce TXI4 and the DTC, and send by CPU for a while. */
static void dtc_stall(void) {
    stall.passes = k.passes;
    stall.sar = txrec.sar;
    stall.cra = txrec.cra;
    stall.kicks = dtc.kicks;
    stall.n = (uint16_t)k.n;
    stall.ssr = SSR;
    stall.scr = SCR;
    stall.ier1d = R(IER1D);
    stall.iselr = R(ISELR232);
    stall.ir = R(IR232);
    stall.dtcst = R(DTC_ST);
    dtc.stalls++;
    dtc.fail_at = k.passes;
    k.wire_lost++;
    k.n = 0;
    dtc_stop();
    force_resend();
}
/* TXI fires only on TDRE's rising edge with TIE already set (live: six stalls,
 * all with TIE, IEN0 and ISELR set, IR 0 and the DTC at byte 1). At 153,600
 * the first byte reaches the shift register ~6.5 us after the TDR write, so a
 * stock interrupt between the TDR write and TIE lost the edge. Both happen
 * with interrupts masked. */
#ifdef MODULE_HOST_TEST
static int host_irq_off;
static uint32_t irq_lock(void) { host_irq_off = 1; return 0; }
static void irq_unlock(uint32_t psw) { (void)psw; host_irq_off = 0; }
#else
static uint32_t irq_lock(void) {
    uint32_t psw;
    __asm__ volatile("mvfc psw, %0\n\tclrpsw i" : "=r"(psw) :: "memory");
    return psw;
}
static void irq_unlock(uint32_t psw) {
    if (psw & (1u << 16)) __asm__ volatile("setpsw i" ::: "memory");
}
#endif
static void dtc_kick(unsigned n) { /* n >= 2, routing is off and TDRE is set */
    txrec.mra = 0x08u; /* normal mode, byte, source incremented */
    txrec.mrb = 0x00u; /* no chain, DISEL 0, destination fixed */
    txrec.reserved = 0;
    txrec.sar = DEV(WIRE + 1);
    txrec.dar = TDR_ADDR;
    txrec.crb = 0;
    txrec.cra = (uint16_t)(n - 1);
    (void)txrec.cra; /* read back: the record is in RAM before TXI4 can fire */
    __asm__ volatile("" ::: "memory");
    /* ICU rule: change ISELR and clear IR only while the IER bit is 0
     * (txi_off left it 0 after the previous frame). */
    R(IER1D) &= (uint8_t)~1u;
    R(IR232) = 0;
    R(ISELR232) = 1;
    dtc.idle = 0;
    /* TIE first, TDR last: the TDRE edge from byte 0 then always finds TIE
     * set. rx4 wrote TDR first and still lost the edge after 38 frames with
     * interrupts masked (the SCR access landed after TDRE rose). Setting TIE
     * while TDRE is 1 raised no TXI live; any request it did raise is cleared
     * while IER is still 0, so the DTC can never send ahead of byte 0. */
    uint32_t psw = irq_lock();
    SCR |= 0x80u;
    (void)SCR;
    R(IR232) = 0;
    R(IER1D) |= 1u;
    TDR_WRITE(WIRE[0]);
    irq_unlock(psw);
    dtc.kicks++;
#ifdef MODULE_HOST_TEST
    host_dtc_kick();
#endif
}
/* Poll a single, tightly scoped reply. The input never reaches dbg_feed
 * or a radio command handler. The peer paces bytes for foreground service. */
/* Local debug cable only. Quiet follows APRS without periodic UART traffic.
 * A probe is consumed once, leaving the module in quiet mode. */
enum { QUIET = 0, MIRROR = 1, PROBE = 2 };
static volatile uint8_t link_mode;
static struct parser input;
static struct {
    uint32_t last, accepted, errors, invalid;
    uint8_t seq[4], pending, receipt, phone;
    uint32_t last_ok; /* last accepted poll reply */
} peer;
/* A reply to our outstanding poll: same sequence, within `window` passes. */
__attribute__((noinline)) static int reply_ok(const uint8_t *b, uint32_t window) {
    return peer.pending && k.passes - peer.last <= window &&
        b[2] == peer.seq[0] && b[3] == peer.seq[1] && b[4] == peer.seq[2] && b[5] == peer.seq[3];
}

/* Phone frame transport. The module never decides anything about a frame:
 * it copies a well-formed offer into the mailbox (only when the mailbox holds no
 * offered or accepted request) and reports the resident's verdicts back. */
static struct {
    uint16_t req_id, synth_id;
    uint8_t reported, resend, synth;
    uint32_t offers, offer_invalid, offer_busy, results;
} mb;

static int msg_authorized(void) {
    return MSGST->magic == LINK_MSG_STATE_MAGIC && MSGST->authorized;
}
static int box_holds_request(void) {
    return BOX->magic == LINK_MSG_BOX_MAGIC &&
        (BOX->state == LINK_BOX_OFFERED || BOX->state == LINK_BOX_ACCEPTED);
}
static uint16_t req_crc(const volatile struct link_msg_req *q) {
    uint16_t crc = 0xffff;
    for (unsigned i = 0; i < sizeof *q; i++)
        crc = update_crc(crc, ((const volatile uint8_t *)q)[i]);
    return (uint16_t)(crc ^ 0xffff);
}
/* b: whole body (type .. frame). Returns 1 if it was a valid, current offer. */
static int take_offer(const uint8_t *b, unsigned len) {
    unsigned n = len - LINK_MSG_OFFER_FIXED;
    if (len <= LINK_MSG_OFFER_FIXED || n > LINK_FRAME_MAX || b[1] != LINK_MSG_OFFER || !reply_ok(b, OFFER_WINDOW))
        return 0;
    uint16_t id = (uint16_t)(b[6] << 8 | b[7]);
    peer.pending = 0;
    peer.phone = 1;
    peer.receipt = 1;
    peer.accepted++;
    if (BOX->magic == LINK_MSG_BOX_MAGIC && BOX->req_id == id && mb.req_id == id) {
        mb.resend = 1; /* the XIAO re-offered: report where it stands */
        return 1;
    }
    if (box_holds_request()) {
        mb.synth = 1; /* never overwrite an offered or accepted request */
        mb.synth_id = id;
        mb.offer_busy++;
        return 1;
    }
    volatile struct link_msg_req *q = &BOX->req;
    BOX->magic = 0;
    q->len = (uint8_t)n;
    for (unsigned i = 0; i < LINK_FRAME_MAX; i++) q->frame[i] = i < n ? b[LINK_MSG_OFFER_FIXED + i] : 0;
    BOX->crc = req_crc(q);
    BOX->req_id = id;
    BOX->result = 0;
    BOX->state = LINK_BOX_OFFERED;
    BOX->magic = LINK_MSG_BOX_MAGIC; /* publish last */
    mb.req_id = id;
    mb.reported = LINK_BOX_OFFERED;
    mb.offers++;
    return 1;
}
static unsigned result_frame(void) {
    uint8_t r[5];
    r[0] = LINK_MSG_RESULT;
    if (mb.synth) {
        mb.synth = 0;
        r[1] = (uint8_t)(mb.synth_id >> 8); r[2] = (uint8_t)mb.synth_id;
        r[3] = LINK_BOX_REJECTED; r[4] = LINK_MSG_BUSY;
    } else {
        if (BOX->magic != LINK_MSG_BOX_MAGIC || BOX->req_id != mb.req_id) { mb.resend = 0; return 0; }
        uint8_t s = BOX->state;
        if (!mb.resend && (s == mb.reported || s == LINK_BOX_OFFERED || s == LINK_BOX_EMPTY)) return 0;
        mb.resend = 0;
        mb.reported = s;
        r[1] = (uint8_t)(mb.req_id >> 8); r[2] = (uint8_t)mb.req_id;
        r[3] = s; r[4] = BOX->result;
    }
    mb.results++;
    return encode_typed(WIRE, LINK_T_MSG, r, sizeof r, 0, 0);
}
/* Remote head input: a tap decoded by the head firmware (live.py) or a
 * whitelisted hard key, written where the real head writes its event pair and
 * released on a timer. Off until the debug cable writes remote_grant
 * (tools/link0.py remote-auth); expires after the granted passes. */
#define HEAD_EVT 0x12046u
#define REMOTE_POLL 113u                 /* ~0.1 s polls while remote control is on */
#define REMOTE_POLL_FAST 57u             /* ~50 ms with the DTC: above the XIAO turnaround (~31 ms
                                          * in test_fast.c); never over a reply in flight */
#define HOLD_MIN_MS 80u
#define HOLD_MAX_MS 300u
volatile uint32_t remote_grant;          /* written by the host; consumed here */
static struct {
    uint32_t until, release_at, applied, refused, busy, unauthorized;
    uint16_t id, result_id;
    uint8_t on, active, cls, code, result_due, result;
    uint8_t set_wait, was_on, stats_due;           /* appended: link0.py reads on/active/cls by offset */
} rin;
static int remote_active(void) {
    return rin.on && (int32_t)(rin.until - k.passes) > 0;
}
static unsigned remote_poll(void) {
    if (dtc.on) return REMOTE_POLL_FAST;
    return REMOTE_POLL;
}
static int radio_tx(void) { return (R(0x12422u) & 0x80u) || R(0x11fddu); }
/* The flash form (and the host model) has room for STATE version 3 and for the
 * label check; the all-RAM bench form has 12 bytes to spare and has neither. */
#if defined(LINK_TAG) || defined(MODULE_HOST_TEST)
#define LINK_FULL 1
#endif
/* Home soft keys (touch classes 1-4, codes 13..17 left to right): only keys
 * that cannot transmit or write a memory may be pressed from outside. FFF39B15
 * is what stock itself asks which five keys a press would land on; the numbers
 * are its label indices: blank, V/M, CALL, SCAN, MONI, SKIP, LOW, GPS, DUP,
 * TONE, REC, SCOPE, SKIP (scan pages). Not MW (3), DTMF (7), VOICE (8). */
#ifdef LINK_FULL
#ifdef MODULE_HOST_TEST
#define HOST_HOME_KEYS 0x8f000u /* the model's five label indices */
#define HOME_KEYS(p) __builtin_memcpy(p, &registers[HOST_HOME_KEYS], 5)
#else
#define HOME_KEYS(p) (((void (*)(uint8_t *))0xfff39b15u)(p))
#endif
#define SOFTKEY_OK (1u << 0 | 1u << 1 | 1u << 2 | 1u << 4 | 1u << 5 | 1u << 6 | 1u << 9 | \
                    1u << 10 | 1u << 11 | 1u << 12 | 1u << 14 | 1u << 15 | 1u << 21)
static int softkey_allowed(uint8_t cls, uint8_t code) {
    if (cls > 4 || (uint8_t)(code - 0x13u) > 4) return 1;
    uint8_t label[8]; /* stock clears it a word at a time off the Home screen */
    HOME_KEYS(label);
    uint8_t n = label[code - 0x13u];
    return n < 32 && (SOFTKEY_OK >> n & 1);
}
#endif
/* noipa: GCC takes a constant address below 4 KB for a null pointer. */
static __attribute__((noipa)) uint8_t *copy_ram(uint8_t *p, uint32_t from, unsigned n) {
    while (n--) *p++ = R(from++);
    return p;
}
/* Screen touches, and on screen class 1D only MENU: our APRS and Modchip pages
 * live there, where QUICK or a touch can arm the beacon or the phone TNC. The
 * radio's own screen decides, whatever class the offer names. */
static int input_allowed(uint8_t cls, uint8_t code) {
#ifdef LINK_FULL
    uint8_t shown;
    if (!cls || !code) return 0;
    copy_ram(&shown, BLOCK_ADDR + 0x55u, 1);
    if (cls != 0x1d && shown != 0x1d) return cls < 0x20;
#else
    if (cls != 0x1d) return 0; /* all-RAM bench form: no screen touches */
#endif
    return code == 0x01;
}
static void input_release(void) {
    if (!rin.active) return;
    if (R(HEAD_EVT) == rin.cls && R(HEAD_EVT + 1) == rin.code) {
        R(HEAD_EVT) = 0;
        R(HEAD_EVT + 1) = 0;
    }
    rin.active = 0;
}
static void input_tick(void) {
    if (remote_grant) {
        rin.until = k.passes + remote_grant;
        rin.on = 1;
        remote_grant = 0;
    }
    if (rin.on && !remote_active()) rin.on = 0;
    /* Grant ended (expiry or remote-revoke): one stats frame tells the XIAO,
     * because quiet mode stops streaming once the grant is gone. */
    if (rin.was_on && !rin.on) rin.stats_due = 1;
    rin.was_on = rin.on;
    if (rin.active && (int32_t)(k.passes - rin.release_at) >= 0) input_release();
}
/* A knob turned from outside: add to the running click counter the real head
 * sends (0x12049 + side). Stock consumes it (0x12005 + side follows), with its
 * own guards. One change at a time: in memory mode stock moves one channel per
 * change, however large, and never on top of clicks still waiting or a transmission. */
static uint8_t dial_turn(unsigned side, int8_t steps) {
    if (!steps || steps > LINK_DIAL_MAX || steps < -LINK_DIAL_MAX) return LINK_IN_REFUSED;
    if ((R(0x13981u + side) & 0xd8u) != 0x08u && steps != 1 && steps != -1) return LINK_IN_REFUSED;
    if (R(0x12049u + side) != R(0x12005u + side) || radio_tx()) return LINK_IN_BUSY;
    R(0x12049u + side) += (uint8_t)steps;
    return LINK_IN_APPLIED;
}
static int take_input(const uint8_t *b, unsigned len) {
    unsigned set = b[1] == LINK_INPUT_SET;
    if (len != (set ? LINK_INPUT_SET_LEN : LINK_INPUT_OFFER_LEN) || (!set && b[1] != LINK_INPUT_OFFER) || !reply_ok(b, 1000))
        return 0;
    peer.pending = 0;
    peer.receipt = 1;
    peer.accepted++;
    uint16_t id = (uint16_t)(b[6] << 8 | b[7]);
    unsigned hold = (unsigned)b[10] << 8 | b[11];
    rin.result_id = id;
    rin.result_due = 1;
    if (set && id == rin.id) { /* offered again: what became of it, also when the grant has ended since */
        rin.result_due = COMP->set_state == LINK_SET_DONE;
        rin.result = COMP->set_result;
        return 1;
    }
    if (!remote_active()) { rin.result = LINK_IN_UNAUTHORIZED; rin.unauthorized++; return 1; }
    if (set) { /* the resident does it (target/radio_set.c); comp_tick reports back */
        if (COMP->set_state == LINK_SET_REQUESTED) {
            rin.result = LINK_IN_BUSY;
        } else {
            uint8_t *v = (uint8_t *)&COMP->set_value;
            for (unsigned i = 0; i < 4; i++) v[i] = b[10 + i];
            COMP->set_what = b[8];
            COMP->set_side = b[9];
            COMP->set_state = LINK_SET_REQUESTED;
            rin.id = id;
            rin.set_wait = 1;
            rin.result_due = 0;
        }
        return 1;
    }
    if ((b[8] & 0xfeu) == LINK_IN_DIAL && id != rin.id) {
        rin.result = dial_turn(b[8] & 1u, (int8_t)b[9]);
        if (rin.result == LINK_IN_APPLIED) { rin.id = id; rin.applied++; }
        else if (rin.result == LINK_IN_BUSY) rin.busy++;
        else rin.refused++;
        return 1;
    }
    if ((b[8] & 0xfeu) == LINK_IN_DIAL) { rin.result = LINK_IN_APPLIED; return 1; } /* re-offer */
    if (!input_allowed(b[8], b[9]) || hold < HOLD_MIN_MS || hold > HOLD_MAX_MS
#ifdef LINK_FULL
        || (id != rin.id && !softkey_allowed(b[8], b[9])) /* a re-offer keeps its answer */
#endif
    ) {
        rin.result = LINK_IN_REFUSED; rin.refused++; return 1;
    }
    /* Never talk over the real head: only when its event pair is idle. */
    if (rin.active || R(HEAD_EVT) || R(HEAD_EVT + 1) || id == rin.id) {
        rin.result = id == rin.id ? LINK_IN_APPLIED : LINK_IN_BUSY; /* a re-offer is not re-applied */
        if (rin.result == LINK_IN_BUSY) rin.busy++;
        return 1;
    }
    rin.id = id;
    rin.cls = b[8];
    rin.code = b[9];
    R(HEAD_EVT) = rin.cls;
    R(HEAD_EVT + 1) = rin.code;
    rin.active = 1;
    rin.release_at = k.passes + hold * 1130u / 1000u;
    rin.result = LINK_IN_APPLIED;
    rin.applied++;
    return 1;
}
static unsigned input_result_frame(void) {
    if (!rin.result_due) return 0;
    rin.result_due = 0;
    uint8_t r[4] = {LINK_INPUT_RESULT, (uint8_t)(rin.result_id >> 8), (uint8_t)rin.result_id, rin.result};
    return encode_typed(WIRE, LINK_T_INPUT, r, sizeof r, 0, 0);
}
/* MENU > Modchip (notes/LINK.md "Modchip menu"): status out, grant and
 * revoke in, through the block in ../../link_companion.h. Only the radio's
 * own front panel writes a request; the XIAO cannot reach this block. The
 * image is nearly full, so this code lives below the DTC vector (LOWTEXT). */
typedef char comp_after_box[LINK_COMP_ADDR >= LINK_MSG_BOX_ADDR + sizeof(struct link_msg_box) &&
                            LINK_COMP_ADDR + sizeof(struct link_companion) <= LINK_MSG_WINDOW_END ? 1 : -1];
#define COMP_CODE __attribute__((section("LOWTEXT"), noinline))
#define COMP_GRANT_MAX (240u * 60u * LINK_COMP_PASSES_PER_S) /* link0.py's limit */
#define WATCH_HOLD 3390u    /* ~3 s after the page last asked */
#define WATCH_POLL 565u     /* ~0.5 s: under IDLE_OFF, so SCI4 stays up */
#define INFO_EVERY 33900u   /* ~30 s between identity requests while watched */
static struct {
    uint32_t watched_at, info_at;
    uint8_t started, watched, info_pending;
} comp;
COMP_CODE static void comp_tick(void) {
    struct link_companion *c = COMP;
    uint32_t req = c->request;
    if (!comp.started) { /* whatever an earlier module left grants nothing */
        comp.started = 1;
        req = c->info = c->watch = c->set_state = 0;
        c->list_len = 0;
    }
    c->request = 0;
    if (rin.set_wait && c->set_state == LINK_SET_DONE) {
        rin.set_wait = 0;
        rin.result = c->set_result;
        rin.result_due = 1;
    }
    if (req == LINK_COMP_REVOKE) {
        rin.until = k.passes;    /* expire: input_tick ends it and tells the XIAO */
    } else if (req && req <= COMP_GRANT_MAX) {
        remote_grant = req;      /* the same path as tools/link0.py remote-auth */
    }
    if (c->watch) {
        c->watch = 0;
        comp.watched = 1;
        comp.watched_at = k.passes;
    }
    if (k.passes - comp.watched_at > WATCH_HOLD) comp.watched = 0;
    c->passes = k.passes;
    c->grant_left = remote_active() ? rin.until - k.passes : 0;
    /* last_ok moves on every accepted reply that proves the XIAO is there */
    c->peer_age = peer.accepted ? k.passes - peer.last_ok : LINK_COMP_NEVER;
    c->link = k.on ? LINK_COMP_ACTIVE : LINK_COMP_IDLE;
    c->phone = peer.phone;
#ifdef LINK_FULL
    c->accepted = peer.accepted;
    c->errors = peer.errors;
    c->invalid = peer.invalid;
    c->diagnostics_pass = (uint16_t)k.passes;
    c->version = LINK_COMP_DIAGNOSTICS;
#else
    c->version = 0;
#endif
    c->magic = LINK_COMP_MAGIC;
}
/* Polls while the page is open; every INFO_EVERY one of them asks who the
 * XIAO is instead (an older XIAO leaves it unanswered). */
COMP_CODE static unsigned comp_poll_type(void) {
    if (comp.info_pending) {         /* unanswered: an older XIAO, or a lost frame */
        comp.info_pending = 0;
        comp.info_at = k.passes;     /* do not ask again for INFO_EVERY */
    } else if (comp.watched && peer.accepted && (!comp.info_at || k.passes - comp.info_at >= INFO_EVERY)) {
        comp.info_pending = 1;
        return LINK_T_INFO;
    }
    return LINK_T_HELLO;
}
/* Memories or settings the resident read (target/radio_set.c). */
typedef char wire_below_list[WIRE_ADDR + MAX_WIRE <= LINK_LIST_ADDR ? 1 : -1];
typedef char list_types[(int)LINK_LIST_MEMORIES == (int)LINK_T_MEMORIES && (int)LINK_LIST_SETTINGS == (int)LINK_T_SETTINGS &&
                        (int)LINK_LIST_RECORD == (int)LINK_T_RECORD ? 1 : -1];
static unsigned list_frame(void) {
    unsigned n = COMP->list_len;
    COMP->list_len = 0;
    return encode_typed(WIRE, COMP->list_type, 0, 0, &R(LINK_LIST_ADDR), n);
}
static void receive_byte(uint8_t);
static void receive(void) {
    uint8_t status = SSR;
    if (status & 0x38) {
        if (status & 64) (void)R(0x88265);
        SSR = (uint8_t)(status & ~0x38u);
        (void)SSR;
        input.active = 0;
#ifdef LINK_FULL
        /* The discarded byte may have been END. Retire this challenge
         * and release the partial-frame poll gate even if no tail follows. */
        input.n = peer.pending = 0;
        peer.last = k.passes;
#endif
        peer.errors++;
        return;
    }
    if (status & 64) {
#ifdef LINK_FULL
        /* While draining a damaged reply, leave a poll interval of silence. */
        if (!input.active && !peer.pending) peer.last = k.passes;
#endif
        receive_byte(R(0x88265));
    }
}
static void receive_byte(uint8_t byte) {
    unsigned len = feed(&input, byte);
    if (!len) return;
    uint8_t *b = input.data;
    if (b[0] == LINK_T_INPUT) {
        if (!take_input(b, len)) peer.invalid++;
        return;
    }
    if (b[0] == LINK_T_MSG) {
        if (!take_offer(b, len)) { peer.invalid++; mb.offer_invalid++; }
        return;
    }
    /* An identity reply answers the poll it replaced: keep the 12 identity
     * bytes, then accept it like an ordinary reply (phone state unchanged). */
    if (b[0] == LINK_T_INFO && len == LINK_INFO_REPLY_LEN && b[1] == LINK_INFO_REPLY &&
        comp.info_pending && reply_ok(b, 1000)) {
        uint8_t *id = COMP->ip;      /* ip[4] then xver[8]; the radio filters the text */
        for (unsigned i = 0; i < 12; i++) id[i] = b[6 + i];
        COMP->info = 1;
        comp.info_pending = 0;
        comp.info_at = k.passes;
        b[0] = LINK_T_HELLO;         /* b[1]: LINK_INFO_REPLY == LINK_REPLY */
        b[6] = peer.phone;
        len = 7;
    }
    if (len != 7 || b[0] != LINK_T_HELLO || b[1] != LINK_REPLY || b[6] > 1 || !reply_ok(b, 1000)) {
        peer.invalid++;
        return;
    }
    peer.phone = b[6];
    peer.pending = 0;
    peer.receipt = 1;
    peer.accepted++;
    peer.last_ok = k.passes;
}
void tick(void);
#ifdef LINK_TAG
/* The code is in flash (link4flash.ld). RAM keeps this entry, which does
 * nothing unless the flash holds the code this RAM image was built with. */
__attribute__((section(".linktag"), used)) const uint32_t link_tag = LINK_TAG;
__attribute__((section(".ramtext"), used, noinline)) void tick_ram(void) {
    void (*run)(void) = tick;
    __asm__("" : "+r"(run));   /* RAM to flash: an indirect call, not a relative one */
    if (*(const volatile uint32_t *)&link_tag == LINK_TAG) run();
}
MODULE_HEADER_HOOKS(1, 0, tick_ram);
#else
MODULE_HEADER_HOOKS(1, 0, tick);
#endif

static void put32(uint8_t *p, uint32_t v) {
    p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v;
}

static unsigned take_ax(void) {
    if (L(0x1b700) != 0x41525831 || R(0x1b705) != 1) {
        k.base = 0;
        return 0;
    }
    uint32_t base = L(0x1b724), wr = L(0x1b728);
    const volatile struct afsk_frame *slots = SLOTS(base);
    if ((base & 1) || base < 0x1e800 || base > 0x1f800 - AFSK_SLOTS * sizeof(*slots)) {
        k.base = 0;
        return 0;
    }
    if (k.base != base || wr - k.next > 0x7fffffffu) { /* attach: skip old slots */
        k.base = base;
        k.next = wr;
        return 0;
    }
    if (k.next == wr)
        return 0;
    if (wr - k.next > AFSK_SLOTS) {
        k.ax_lost += wr - k.next - AFSK_SLOTS;
        k.next = wr - AFSK_SLOTS;
    }
    uint32_t seq = k.next++;
    const volatile struct afsk_frame *f = slots + seq % AFSK_SLOTS;
    unsigned len = f->len;
    if (f->seq == (uint16_t)seq && len >= 16 && len <= MAX_AX) {
        unsigned n = encode_typed(WIRE, LINK_T_AX25, 0, 0, f->data, len);
        if (f->len == len && f->seq == (uint16_t)seq) { /* slot not overwritten meanwhile */
            k.ax_sent++;
            return n;
        }
    }
    k.ax_lost++;
    return 0;
}

/* Copy display bytes at..at+len-1 into the run buffer and the shadow, then frame them. */
static unsigned chunk_frame(unsigned c) {
    unsigned at = c * LINK_RUN_MAX, n = chunk_len(c);
    k.run[0] = k.gen;
    k.run[1] = at >> 8;
    k.run[2] = at;
    for (unsigned i = 0; i < n; i++)
        k.run[3 + i] = BLK(at + i);
    return encode_typed(WIRE, LINK_T_RUN, k.run, 3 + n, 0, 0);
}

static unsigned commit_frame(void) {
    uint8_t g = k.gen++;
    k.commits++;
    k.commit_due = k.dirty = 0;
    return encode_typed(WIRE, LINK_T_COMMIT, &g, 1, 0, 0);
}

static unsigned display(void) {
    for (unsigned i = 0; i < CHUNKS_PER_TICK && k.cursor < CHUNKS; i++) {
        unsigned c = k.cursor++;
        uint32_t s = chunk_sum(c);
        if (s != sums[c]) {
            sums[c] = s;
            k.dirty = 1;
            k.runs++;
            return chunk_frame(c);
        }
    }
    if (k.cursor < CHUNKS)
        return 0;
    k.cursor = 0; /* sweep complete */
    if (k.dirty || k.commit_due)
        return commit_frame();
    if (k.passes - k.last_refresh >= REFRESH_TICKS) {
        unsigned c = k.refresh_at;
        k.refresh_at = c + 1 >= CHUNKS ? 0 : c + 1;
        k.last_refresh = k.passes;
        k.refreshes++;
        k.commit_due = 1;
        return chunk_frame(c);
    }
    return 0;
}

#ifdef LINK_FULL
/* An AIS burst for the XIAO (../../ais_tap.h), one piece at a time. */
static uint8_t burst_piece;
static uint16_t burst_id;
static unsigned burst_frame(void) {
    volatile struct ais_tap *t = (volatile struct ais_tap *)&R(AIS_TAP_ADDR);
    uint32_t at = t->addr;
    if (!t->ready || at < 0x1e800u || at > 0x1f800u - AIS_TAP_N) { burst_piece = 0; return 0; }
    if (burst_id != t->id) { burst_id = t->id; burst_piece = 0; }
    uint8_t h[8] = {(uint8_t)(burst_id >> 8), (uint8_t)burst_id, burst_piece, t->side, (uint8_t)(t->start >> 8), (uint8_t)t->start,
                    (uint8_t)(t->signal >> 8), (uint8_t)t->signal};
    unsigned n = encode_typed(WIRE, LINK_T_BURST, h, sizeof h, &R(at + burst_piece * AIS_TAP_CHUNK), AIS_TAP_CHUNK);
    if (++burst_piece == AIS_TAP_N / AIS_TAP_CHUNK) { burst_piece = 0; t->ready = 0; }
    return n;
}
#endif
static unsigned stats_frame(void) {
    uint8_t s[sizeof(struct link_stats)];
    s[0] = 0;
    s[1] = k.on;
    if (remote_active()) s[1] |= 2;      /* bit1: remote control granted */
    rin.stats_due = 0;
    put32(s + 2, k.ax_lost);
    put32(s + 6, k.ax_sent);
    put32(s + 10, k.runs);
    put32(s + 14, k.commits);
    put32(s + 18, k.refreshes);
    put32(s + 22, k.wire_lost);
    k.last_stats = k.passes;
    return encode_typed(WIRE, LINK_T_STATS, s, sizeof s, 0, 0);
}

/* Both sides as the radio has them. Names and memory labels are the text in the
 * display block, so they are what the head shows (stale while in VFO mode). */
#define STATE_TICKS 226u /* ~0.2 s */
static uint32_t last_state;
#ifdef LINK_FULL
#ifdef MODULE_HOST_TEST
#define ROM8(a) registers[0x8f100u + ((a) & 0xffu)] /* the two tables do not overlap there */
#else
#define ROM8(a) R(a)
#endif
/* Stock's step for a raw volume or squelch level: the first entry not below it. */
static uint8_t level_step(uint32_t table, uint8_t raw) {
    uint8_t i = 0;
    while (i < 32u && ROM8(table + i) < raw) i++;
    return i;
}
/* What STATE versions 3 and 4 add (frames.h): raw working record bytes, the
 * XIAO decodes them. */
static uint8_t *state_extra(uint8_t *p) {
    for (unsigned side = 0; side < 2; side++) {
        p = copy_ram(p, 0x122a5u + 57u * side, 11);
        *p++ = R(0x1397fu + side) >> 6 & 1;
        uint32_t q = (R(0x13981u + side) & 4u ? 0x12337u : 0x1233bu) + 2u * side;
        unsigned n = (unsigned)R(q) << 8 | R(q + 1), bit = 1u << (n & 7u);
        *p++ = n >= 1000 ? 0 : R(0x1045fu + n / 8u) & bit ? 2 : R(0x103e2u + n / 8u) & bit ? 1 : 0;
    }
    p = copy_ram(p, 0x1396bu, 2);                  /* TX power: VHF, UHF */
    *p++ = R(0x1397du) >> 7 | (R(0x1397eu) >> 7) << 1; /* scanning: bit 0 A, bit 1 B */
    copy_ram(p, 0xb44u, 1);
    *p = *p ? 1 : R(0x13ed6u) ? 2 : 0;             /* pop-up, or entry screen */
    p++;
    for (unsigned side = 0; side < 2; side++) {
        *p++ = R(0x122b0u + 57u * side);
        *p++ = level_step(0xfffbdcc9u, R(0x13d79u + side));
        *p++ = level_step(0xfffc9c91u, R(0x13d7bu + side));
    }
    return p;
}
#define STATE_BODY_LEN LINK_STATE4_LEN
#define STATE_VERSION LINK_STATE_V4
#else
#define STATE_BODY_LEN LINK_STATE_LEN
#define STATE_VERSION LINK_STATE_V
#endif
static unsigned state_frame(void) {
    uint8_t s[STATE_BODY_LEN - 1], *p = s;
    uint8_t aprs = R(0x1c3c8u) == 1 && R(0x1c3c9u) == 1;
    *p++ = STATE_VERSION;
    p = copy_ram(p, BLOCK_ADDR + 0x55u, 1);
    *p++ = (R(0x1397bu) & 0x40u ? LINK_STATE_MAIN_B : 0) | (radio_tx() ? LINK_STATE_TX : 0) |
        (aprs ? LINK_STATE_APRS : 0) | (aprs && R(0x1c3cau) ? LINK_STATE_APRS_B : 0) |
        (L(0x1c318u) ? LINK_STATE_ARMED : 0) | LINK_STATE_EDIT_SURE;
    for (unsigned side = 0; side < 2; side++) {
        p = copy_ram(p, 0x670u + 0x20u * side, 4);
        *p++ = R(0x13981u + side);
        p = copy_ram(p, 0x685u + 0x20u * side, 1);
        p[-1] >>= 7;
        uint16_t signal = ADC16(0x880a2u - 0x5eu * side); /* one 16-bit read: the converter runs */
        *p++ = signal >> 8;
        *p++ = (uint8_t)signal;
        p = copy_ram(p, BLOCK_ADDR + 0xa6u + 0x84u * side, 22);
        p = copy_ram(p, (R(0x13981u + side) & 4u ? 0x12337u : 0x1233bu) + 2u * side, 2); /* bank mode has its own */
    }
#ifdef LINK_FULL
    p = state_extra(p);
#endif
    last_state = k.passes;
    return encode_typed(WIRE, LINK_T_STATE, s, sizeof s, 0, 0);
}

static unsigned next_frame(void) {
    unsigned n = take_ax();
    if (n)
        return n;
    if (peer.receipt) {
        uint8_t kind = LINK_RECEIPT;
        peer.receipt = 0;
        return encode_typed(WIRE, LINK_T_HELLO, &kind, 1, peer.seq, 4);
    }
    {
        unsigned n = input_result_frame();
        if (n) return n;
    }
    {
        unsigned n = result_frame();
        if (n) return n;
    }
    /* Quiet stays quiet unless the phone TNC is switched on at the radio. */
    int msg_poll = msg_authorized() && k.passes - peer.last >= STATS_TICKS;
    if (remote_active() && !input.n && k.passes - peer.last >= remote_poll()) msg_poll = 1;
    if (comp.watched && k.passes - peer.last >= WATCH_POLL) msg_poll = 1; /* page open */
    unsigned mode = link_mode;
    if (mode == PROBE || msg_poll || (mode == MIRROR && k.passes - peer.last >= STATS_TICKS)) {
        if (mode == PROBE) link_mode = QUIET;
        uint8_t kind = LINK_POLL, type = LINK_T_HELLO;
        type = (uint8_t)comp_poll_type();
        if (type == LINK_T_INFO) kind = LINK_INFO_REQUEST;
        peer.last = k.passes;
        put32(peer.seq, k.passes);
        peer.pending = 1;
        return encode_typed(WIRE, type, &kind, 1, peer.seq, 4);
    }
#ifdef LINK_FULL
    { unsigned n = burst_frame(); if (n) return n; }
#endif
    if (rin.stats_due) return stats_frame();
    if (mode != MIRROR && !remote_active()) return 0; /* remote control needs the live screen */
    /* Half as often while the CPU carries the link (one byte per pass), so the
     * longer version 3 body does not crowd out the screen. */
    if (remote_active() && k.passes - last_state >= (dtc.on ? STATE_TICKS : STATE_TICKS * 2u)) return state_frame();
    if (COMP->list_len) return list_frame();
    if (k.passes - k.last_stats >= STATS_TICKS)
        return stats_frame();
    return display();
}

static void sci_off(void) {
    SCR = 0;
    dtc_stop();
    R(0x8c060) &= ~0x20u;
    input.active = peer.pending = 0;
    BRR = k.saved;
    MSTP |= STOP;
    k.on = 0;
}

/* Turning the radio off at the panel can leave the CPU's peripherals as they
 * were (live: P05 input enable set, SCR 30h, SCI4 clock stopped). Taken for
 * another owner, that locked the link out until DC was removed. With the clock
 * stopped and neither pin driven nobody is using SCI4: start from clean. */
static int sci_on(void) {
    if (!(MSTP & STOP) || (R(0x8c000) & 0x30))
        return 0; /* someone else owns SCI4 or its pins */
    txi_off();
    if ((R(DTC_ST) & 1) && L(DTC_VBR) == VEC_BASE) R(DTC_ST) = 0;
    R(0x8c060) &= ~0x20u;
    MSTP &= ~STOP;
    if (MSTP & STOP)
        return 0;
    SCR = 0; /* writable only with the clock running */
    if (SCR || R(0x88260) || (R(0x88266) & 1)) {
        MSTP |= STOP;
        return 0;
    }
    k.saved = BRR;
    BRR = LINK_BRR;
    k.on = 1;
    force_resend(); /* the XIAO may have restarted while the link slept */
    return 1;
}

void tick(void) {
    k.passes++;
    comp_tick();             /* before input_tick: a grant takes the remote-auth path */
    input_tick();
    if (k.on && (MSTP & STOP)) {
        /* A restart can remove the clock while RAM still claims SCI4. */
        R(0x8c060) &= ~0x20u;
        k.n = k.on = input.active = peer.pending = 0;
        k.wire_lost++;
        dtc_stop();
    }
    if (k.on && (SCR & 0x10)) receive();
    if (!k.n) {
        unsigned n = next_frame();
        if (!n) {
            if (k.on && ++k.idle > IDLE_OFF)
                sci_off();
            return;
        }
        k.idle = 0;
        k.n = n;
        k.pos = k.wait = 0;
        if (!k.on) {
            if (!sci_on()) {
                k.n = 0;
                k.wire_lost++;
            }
            return; /* let the baud generator settle for one pass */
        }
    }
    if (!k.on) { /* SCI4 was taken from us mid-frame */
        k.n = 0;
        k.wire_lost++;
        return;
    }
    if (!(SCR & 0x20)) {
        R(0x8c060) |= 0x20;
        SCR = 0x30; /* TE + RE, no RX interrupts */
    }
    if (dtc.on && k.pos == k.n) {
        if (txrec.cra) { /* the DTC is still moving bytes */
            /* TEND with bytes left means no transfer is running: the DTC
             * answers a TXI in well under a microsecond, a pass is ~0.9 ms. */
            dtc.idle = (SSR & 4) ? (uint8_t)(dtc.idle + 1) : 0;
            if (dtc.idle >= STALL_IDLE || ++k.wait >= DTC_WAIT) dtc_stall();
            return;
        }
        if (SSR & 4) { /* last byte shifted out */
            txi_off();
            k.n = 0;
            return;
        }
    }
    if (k.pos == 0 && (SSR & 128)) {
        if (!dtc.on && (!dtc.fail_at || k.passes - dtc.fail_at >= DTC_RETRY)) dtc_start();
        if (dtc.on) {
            dtc_kick(k.n);
            k.pos = k.n;
            k.wait = 0;
            return;
        }
    }
    if (k.pos < k.n && (SSR & 128)) {
        TDR_WRITE(WIRE[k.pos++]);
        k.wait = 0;
        return;
    }
    if (k.pos == k.n && (SSR & 4)) {
        k.n = 0; /* frame fully shifted out; keep SCI4 on for the next one */
        return;
    }
    if (++k.wait < 64)
        return;
    k.wire_lost++;
    k.n = 0;
    sci_off();
}
