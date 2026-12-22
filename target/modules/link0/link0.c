/* NI7O4 tick module: SCI4 link v0 (notes/LINK.md), the RAM prototype of the
 * resident MAIN<->XIAO link. LINK_DUPLEX adds polled BLE status on P05.
 * Default build: Outbound only (CP322 TxD4 -> XIAO D7, 9600 8N1).
 *
 * Streams, in priority order:
 *   LINK_T_AX25    committed ARX1 receiver slots (as kissrx did)
 *   LINK_T_RUN     changed runs of the 0x444-byte display block MAIN sends the head
 *                (RAM 0xC94), diffed against a shadow of what we already sent
 *   LINK_T_COMMIT  after a sweep that sent runs: the receiver publishes a snapshot
 *   LINK_T_RUN     background refresh, one chunk per ~100 ms, so a XIAO that
 *                rebooted or lost bytes converges without being asked
 *   LINK_T_STATS   counters every ~2 s
 *
 * Reads MAIN RAM and owns SCI4 only. No interrupt vectors, DMA or DTC. The
 * refresh keeps SCI4 enabled while the module runs. Unload through
 * tools/link0.py, which stops SCI4 after clearing the module pointer.
 * The display block is built by foreground code (stock sender FFF8F81C and
 * our home builder), and this tick runs in the foreground too, so a run never
 * sees a half-written record. The shadow lives at SHADOW, outside the image,
 * so it is not uploaded; garbage there just means the first sweep sends more. */
#include "../../platform/plat.h"
#include "../aprsrx/afsk.h"
#include "../../../hardware/xiao-kiss/main/frames.h"

#define BLOCK_ADDR 0xc94u
#define BLK(i) R(BLOCK_ADDR + (i))
#define SCAN_PER_TICK 128u
#define REFRESH_TICKS 113u /* ~100 ms at ~1130 passes/s */
#define STATS_TICKS 2260u  /* ~2 s */
#define IDLE_OFF 1130u     /* return SCI4 to module stop after ~1 s idle */

#ifdef MODULE_HOST_TEST
#define R(a) registers[a]
#define L(a) words[(a) / 4]
#define SLOTS(base) fake_slots
#ifndef LINK_FAST
#define SHADOW shadow_host
static uint8_t shadow_host[LINK_BLOCK];
#endif
void host_tx(uint8_t b);
#ifdef LINK_FAST
void host_tdr(uint8_t b); /* the test checks the CPU never writes TDR under the DTC */
#define TDR_WRITE(b) host_tdr(b)
#else
#define TDR_WRITE(b) host_tx(b)
#endif
#else
#define R(a) (*(volatile uint8_t *)(a))
#define L(a) (*(volatile uint32_t *)(a))
#define SLOTS(base) ((const volatile struct afsk_frame *)(base))
#define SHADOW ((uint8_t *)0x1e000u) /* 0x1E000..0x1E443, inside the module window */
#define TDR_WRITE(b) (R(0x88263) = (b))
#endif
#ifdef LINK_MSG
#ifndef LINK_DUPLEX
#error "LINK_MSG needs LINK_DUPLEX: offers arrive as replies to its polls"
#endif
#include "../../link_msg.h"
#define BOX ((volatile struct link_msg_box *)&R(LINK_MSG_BOX_ADDR))
#define MSGST ((volatile struct link_msg_state *)&R(LINK_MSG_STATE_ADDR))
#define OFFER_WINDOW 3000u /* passes: a paced ~100-byte offer takes ~0.3 s */
#endif
#define STOP (1u << 27)
#define MSTP L(0x80014)
#define SCR R(0x88262)
#define SSR R(0x88264)
#define BRR R(0x88261)

struct link {
    /* ARX1 follower (same rules as kissrx) */
    uint32_t base, next;
    /* output */
    unsigned n, pos, wait, idle;
    uint8_t saved, on, dirty, commit_due, gen, owned; /* link0.py reads gen's offset */
    /* display */
    unsigned cursor, refresh_at;
    uint32_t passes, last_refresh, last_stats;
    uint32_t ax_lost, ax_sent, runs, commits, refreshes, wire_lost;
    uint8_t run[3 + LINK_RUN_MAX];
#ifndef LINK_INPUT
    uint8_t wire[MAX_WIRE];
#endif
};
static struct link k;
/* link3 (LINK_INPUT) would overflow into the display shadow at 0x1E000, so its
 * transmit buffer lives outside the image in free module-window RAM, like the
 * shadow: 0x1E448..0x1E6DF, below the message box at 0x1E700. Every frame is
 * fully encoded before it is sent, so it needs no initialization. */
#ifdef LINK_INPUT
#define WIRE_ADDR 0x1e448u
typedef char wire_below_box[WIRE_ADDR + MAX_WIRE <= 0x1e700u ? 1 : -1];
#define WIRE ((uint8_t *)&R(WIRE_ADDR)) /* foreground-only buffer */
#else
#define WIRE (k.wire)
#endif
#ifdef LINK_FAST
#ifndef LINK_INPUT
#error "link4 (LINK_FAST) extends link3"
#endif
/* link4: MAIN -> XIAO through the DTC at 153,600 baud (notes/LINK.md "link4").
 * No CPU interrupt: TXI4 (vector 232) activates the DTC, whose vector table
 * base is this image (DTCVBR must be 4 KB aligned; link4.ld puts the TXI4 word
 * at +3A0h). IPR stays 0, so the completion request never reaches the CPU.
 * SCI4 has one BRR for both directions, so XIAO -> MAIN also runs at 153,600;
 * the XIAO still paces its bytes for this foreground reader. Stop the DTC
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
#define FAST_TIMEOUT 6780u /* ~6 s without an accepted reply: back to 9600 */
#define FAST_RETRY 67800u  /* ~60 s before offering again after a failure */
#define FAST_WAIT 256u     /* passes one DTC frame may take (664 B is ~49) */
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
static struct { /* tools/link0.py decodes this by its size (40 bytes) */
    uint32_t last_ok, fail_at, switches, fallbacks, kicks, refused, unanswered, stalls;
    uint8_t on, due, offered, dtc_was_stopped, idle;
} fast;
/* What the hardware looked like when the last DTC frame stalled (24 bytes).
 * Only the debug cable reads it: volatile + used, or -Os drops the stores. */
static volatile struct {
    uint32_t passes, sar, kicks;
    uint16_t cra, n;
    uint8_t ssr, scr, ier1d, iselr, ir, dtcst;
} stall __attribute__((used));
static int dtc_free(void) { return !(R(DTC_ST) & 1); }
#ifdef LINK_APPS
/* Launcher profile: while fast, RXI4 (vector 231) moves RDR4 into a ring, so
 * the XIAO need not pace app replies for this foreground reader. DTC repeat
 * mode reloads DAR by itself and never requests a CPU interrupt (IPR 0,
 * DISEL 0). It allows at most 256 bytes; 240 is 15.6 ms at 153,600. A lapped
 * ring loses bytes, and the frame CRC then rejects the reply. The launcher
 * image is small, so the ring lives above it and below update-entry. */
#define RING_ADDR 0x1e300u /* launcher.ld ends the image below this */
#define RING_SIZE 240u
#define ISELR231 0x871e7u
#define IR231 0x870e7u
#define IER1C 0x8721cu
#define SCR_FAST 0x70u     /* RIE + TE + RE: RXI4 goes to the DTC */
#define BURST_SETTLE 12u   /* ~10 ms: the XIAO changes its rate after its last byte */
static volatile struct dtc_rec rxrec __attribute__((aligned(4)));
static struct {
    uint32_t began;
    uint16_t rd;
    uint8_t burst;         /* this speed was offered, or runs, with unpaced replies */
    uint8_t plain;         /* the XIAO ignored that offer: try the paced one next */
} ring;
#ifndef MODULE_HOST_TEST
__attribute__((section(".dtcv231"), used)) const uint32_t dtc_vector_rxi4 = (uint32_t)(uintptr_t)&rxrec;
#endif
static void ring_stop(void) { /* RIE off, then the ICU: IER, routing, request */
    SCR &= (uint8_t)~0x40u;
    R(IER1C) &= (uint8_t)~0x80u;
    R(ISELR231) = 0;
    R(IR231) = 0;
}
static void ring_start(void) { /* SCR is 0; the tick sets SCR_FAST next */
    ring_stop();
    rxrec.mra = 0x40u;     /* repeat mode, byte, source fixed */
    rxrec.mrb = 0x08u;     /* no chain, DISEL 0, destination is the repeat area, incremented */
    rxrec.reserved = 0;
    rxrec.sar = 0x88265u;
    rxrec.dar = RING_ADDR;
    rxrec.crb = 0;
    rxrec.cra = (uint16_t)(RING_SIZE << 8 | RING_SIZE);
    (void)rxrec.cra;
    ring.rd = 0;
    ring.began = k.passes;
    (void)R(0x88265);      /* a byte left in RDR would block the first RXI edge */
    R(ISELR231) = 1;
    R(IER1C) |= 0x80u;
}
#endif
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
static void set_brr(uint8_t v) { /* TE/RE must be off; the tick turns them back on */
    SCR = 0;
    BRR = v;
}
static void txi_off(void) { /* end of a frame: TIE, then TXI4's IER bit, then routing */
    SCR &= (uint8_t)~0x80u;
    R(IER1D) &= (uint8_t)~1u;
    R(ISELR232) = 0;
    R(IR232) = 0;
}
static void fast_stop(void) { /* TXI4 and the DTC back to the stock state */
#ifdef LINK_APPS
    ring_stop();
    ring.burst = 0;
#endif
    SCR &= (uint8_t)~0x80u;
    R(IER1D) &= (uint8_t)~1u;
    R(ISELR232) = 0;
    R(IR232) = 0;
    if ((R(DTC_ST) & 1) && L(DTC_VBR) == VEC_BASE) {
        R(DTC_ST) = 0;
        if (fast.dtc_was_stopped) MSTPA |= MSTPA27;
    }
    txrec.cra = 0;
    fast.on = 0;
}
static int fast_begin(void) {
    if (!dtc_free()) { /* someone else owns the DTC */
        fast.refused++;
        return 0;
    }
    fast.dtc_was_stopped = (MSTPA & MSTPA27) != 0;
    MSTPA &= ~MSTPA27;
    R(DTC_ADMOD) = 0; /* full-address records */
    L(DTC_VBR) = VEC_BASE;
    R(ISELR232) = 0;
    R(IR232) = 0;
    txrec.cra = 0;
    R(DTC_ST) = 1;
    set_brr(LINK_BRR_FAST);
#ifdef LINK_APPS
    ring_start();
#endif
    fast.on = 1;
    fast.last_ok = k.passes;
    fast.switches++;
    force_resend();
    return 1;
}
static void fast_end(void) { /* back to 9600; offer again after FAST_RETRY */
    fast_stop();
    set_brr(LINK_BRR_SLOW);
    fast.fail_at = k.passes;
    fast.fallbacks++;
    k.n = 0;
    force_resend();
}
/* A frame that does not finish is abandoned, never repaired: record what the
 * hardware looked like, quiesce TXI4 and the DTC, and fall back to 9600. */
static void dtc_stall(void) {
    stall.passes = k.passes;
    stall.sar = txrec.sar;
    stall.cra = txrec.cra;
    stall.kicks = fast.kicks;
    stall.n = (uint16_t)k.n;
    stall.ssr = SSR;
    stall.scr = SCR;
    stall.ier1d = R(IER1D);
    stall.iselr = R(ISELR232);
    stall.ir = R(IR232);
    stall.dtcst = R(DTC_ST);
    fast.stalls++;
    k.wire_lost++;
    fast_end();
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
    fast.idle = 0;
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
    fast.kicks++;
#ifdef MODULE_HOST_TEST
    host_dtc_kick();
#endif
}
#endif
#ifdef LINK_DUPLEX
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
} peer;
/* A reply to our outstanding poll: same sequence, within `window` passes. */
__attribute__((noinline)) static int reply_ok(const uint8_t *b, uint32_t window) {
    return peer.pending && k.passes - peer.last <= window &&
        b[2] == peer.seq[0] && b[3] == peer.seq[1] && b[4] == peer.seq[2] && b[5] == peer.seq[3];
}

#ifdef LINK_MSG
/* Phone messaging transport. The module never decides anything about a message:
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
/* b: whole body (type .. text). Returns 1 if it was a valid, current offer. */
static int take_offer(const uint8_t *b, unsigned len) {
    unsigned tl;
    if (len < LINK_MSG_OFFER_FIXED || b[1] != LINK_MSG_OFFER || !reply_ok(b, OFFER_WINDOW))
        return 0;
    tl = b[31];
    if (tl > LINK_MSG_TEXT_MAX || len != LINK_MSG_OFFER_FIXED + tl || b[25] > LINK_MSG_ID_MAX)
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
    q->kind = b[8];
    q->src_ssid = b[9];
    for (unsigned i = 0; i < 6; i++) q->src_call[i] = (char)b[10 + i];
    for (unsigned i = 0; i < 9; i++) q->addressee[i] = (char)b[16 + i];
    q->msgid_len = b[25];
    for (unsigned i = 0; i < LINK_MSG_ID_MAX; i++) q->msgid[i] = i < b[25] ? (char)b[26 + i] : 0;
    q->text_len = (uint8_t)tl;
    for (unsigned i = 0; i < LINK_MSG_TEXT_MAX; i++) q->text[i] = i < tl ? (char)b[32 + i] : 0;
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
#endif
#ifdef LINK_INPUT
#ifndef LINK_DUPLEX
#error "LINK_INPUT needs LINK_DUPLEX: inputs arrive as replies to its polls"
#endif
/* Remote head input: a tap decoded by the head firmware (live.py) or a
 * whitelisted hard key, written where the real head writes its event pair and
 * released on a timer. Off until the debug cable writes remote_grant
 * (tools/link0.py remote-auth); expires after the granted passes. */
#define HEAD_EVT 0x12046u
#define REMOTE_POLL 113u                 /* ~0.1 s polls while remote control is on */
#define REMOTE_POLL_FAST 57u             /* ~50 ms at 153,600: above the XIAO turnaround (~31 ms
                                          * in test_fast.c); never over a reply in flight */
#define HOLD_MIN_MS 80u
#define HOLD_MAX_MS 300u
volatile uint32_t remote_grant;          /* written by the host; consumed here */
static struct {
    uint32_t until, release_at, applied, refused, busy, unauthorized;
    uint16_t id, result_id;
    uint8_t on, active, cls, code, result_due, result;
    uint8_t was_on, stats_due;           /* appended: link0.py reads on/active/cls by offset */
} rin;
static int remote_active(void) {
    return rin.on && (int32_t)(rin.until - k.passes) > 0;
}
static unsigned remote_poll(void) {
#ifdef LINK_FAST
    if (fast.on) return REMOTE_POLL_FAST;
#endif
    return REMOTE_POLL;
}
/* Screen touches (any class but the hard-key class 1D) and two hard keys. */
static int input_allowed(uint8_t cls, uint8_t code) {
    if (!cls || !code) return 0;
    if (cls != 0x1d) return cls < 0x20;
    return code == 0x04 /* QUICK */ || code == 0x01 /* MENU */;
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
static int take_input(const uint8_t *b, unsigned len) {
    if (len != LINK_INPUT_OFFER_LEN || b[1] != LINK_INPUT_OFFER || !reply_ok(b, 1000))
        return 0;
    peer.pending = 0;
    peer.receipt = 1;
    peer.accepted++;
    uint16_t id = (uint16_t)(b[6] << 8 | b[7]);
    unsigned hold = (unsigned)b[10] << 8 | b[11];
    rin.result_id = id;
    rin.result_due = 1;
    if (!remote_active()) { rin.result = LINK_IN_UNAUTHORIZED; rin.unauthorized++; return 1; }
    if (!input_allowed(b[8], b[9]) || hold < HOLD_MIN_MS || hold > HOLD_MAX_MS) {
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
#endif
#ifdef LINK_COMPANION
#if !defined(LINK_FAST) || !defined(LINK_INPUT)
#error "LINK_COMPANION (rx7) extends link4"
#endif
/* MENU > Modchip (notes/LINK.md "Modchip menu"): status out, grant and
 * revoke in, through the block in ../../link_companion.h. Only the radio's
 * own front panel writes a request; the XIAO cannot reach this block. The
 * image is nearly full, so this code lives below the DTC vector (LOWTEXT). */
#include "../../link_companion.h"
#include "../../link_msg.h"
typedef char comp_after_box[LINK_COMP_ADDR >= LINK_MSG_BOX_ADDR + sizeof(struct link_msg_box) &&
                            LINK_COMP_ADDR + sizeof(struct link_companion) <= LINK_MSG_WINDOW_END ? 1 : -1];
#define COMP ((struct link_companion *)&R(LINK_COMP_ADDR))
#define COMP_CODE __attribute__((section("LOWTEXT"), noinline))
#define COMP_GRANT_MAX (240u * 60u * LINK_COMP_PASSES_PER_S) /* link0.py's limit */
#define WATCH_HOLD 3390u    /* ~3 s after the page last asked */
#define WATCH_POLL 565u     /* ~0.5 s: under IDLE_OFF, so SCI4 (and 153,600) stays up */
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
        req = c->info = c->watch = 0;
    }
    c->request = 0;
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
    c->peer_age = peer.accepted ? k.passes - fast.last_ok : LINK_COMP_NEVER;
    c->link = !k.on ? LINK_COMP_IDLE : fast.on ? LINK_COMP_FAST : LINK_COMP_SLOW;
    c->phone = peer.phone;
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
#endif
#ifdef LINK_APPS
static void put32(uint8_t *, uint32_t);
#include "../applink/display.h"
#endif
static void receive_byte(uint8_t);
static void receive(void) {
    uint8_t status = SSR;
    if (status & 0x38) {
        if (status & 64) (void)R(0x88265);
        SSR = (uint8_t)(status & ~0x38u);
        (void)SSR;
        input.active = 0;
        peer.errors++;
        return;
    }
#if defined(LINK_APPS) && defined(LINK_FAST)
    if (fast.on) { /* RDR belongs to the DTC */
        unsigned wr = (unsigned)(rxrec.dar - RING_ADDR);
        while (ring.rd != wr) {
            uint8_t b = R(RING_ADDR + ring.rd);
            ring.rd = ring.rd + 1u == RING_SIZE ? 0 : (uint16_t)(ring.rd + 1u);
            receive_byte(b);
        }
        return;
    }
#endif
    if (status & 64) receive_byte(R(0x88265));
}
static void receive_byte(uint8_t byte) {
    unsigned len = feed(&input, byte);
    if (!len) return;
    uint8_t *b = input.data;
#ifdef LINK_APPS
    if (b[0] == APP_LINK) {
        panel_receive(b, len);
        return;
    }
#ifdef LINK_FAST
    if (app_panel.state == APP_RUNNING && b[0] != LINK_T_CAPS) return;
#else
    if (app_panel.state == APP_RUNNING) return;
#endif
#endif
#ifdef LINK_INPUT
    if (b[0] == LINK_T_INPUT) {
        if (!take_input(b, len)) peer.invalid++;
        return;
    }
#endif
#ifdef LINK_MSG
    if (b[0] == LINK_T_MSG) {
        if (!take_offer(b, len)) { peer.invalid++; mb.offer_invalid++; }
        return;
    }
#endif
#ifdef LINK_COMPANION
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
#endif
#ifdef LINK_FAST
    if (b[0] == LINK_T_CAPS) {
#ifdef LINK_APPS
        uint8_t want = ring.burst ? LINK_CAPS_BURST : LINK_BRR_FAST;
#else
        uint8_t want = LINK_BRR_FAST;
#endif
        if (len == LINK_CAPS_LEN && b[1] == LINK_CAPS_ACCEPT && fast.offered && b[6] == want &&
            reply_ok(b, 1000)) {
            peer.pending = 0;
            peer.accepted++;
            fast.offered = 0;
            fast.due = 1; /* switch once the current frame has left */
        } else {
            peer.invalid++;
        }
        return;
    }
#endif
    if (len != 7 || b[0] != LINK_T_HELLO || b[1] != LINK_REPLY || b[6] > 1 || !reply_ok(b, 1000)) {
        peer.invalid++;
        return;
    }
    peer.phone = b[6];
    peer.pending = 0;
    peer.receipt = 1;
    peer.accepted++;
#ifdef LINK_FAST
    fast.last_ok = k.passes;
#endif
}
#endif
#if defined(LINK_APPS) && defined(LINK_FAST) && !defined(MODULE_HOST_TEST)
/* RMOD requires RAM entry points. Use absolute calls across the RX address wrap. */
static void link_tick(void);
__attribute__((section("STUB"))) void tick(void) {
    void (*volatile fn)(void) = link_tick;
    fn();
}
__attribute__((section("STUB"))) static void app_page(uint8_t *buf, struct overlay *o) {
    void (*volatile fn)(uint8_t *, struct overlay *) = panel_page;
    fn(buf, o);
}
#define TICK_BODY link_tick
#else
#define app_page panel_page
#define TICK_BODY tick
void tick(void);
#endif
#ifdef LINK_APPS
MODULE_HEADER_HOOKS(1, app_page, tick);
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
#ifdef LINK_FAST
static unsigned chunk_frame(unsigned c) {
    unsigned at = c * LINK_RUN_MAX, n = chunk_len(c);
    k.run[0] = k.gen;
    k.run[1] = at >> 8;
    k.run[2] = at;
    for (unsigned i = 0; i < n; i++)
        k.run[3 + i] = BLK(at + i);
    return encode_typed(WIRE, LINK_T_RUN, k.run, 3 + n, 0, 0);
}
#else
static unsigned run_frame(unsigned at, unsigned len) {
    k.run[0] = k.gen;
    k.run[1] = at >> 8;
    k.run[2] = at;
    for (unsigned i = 0; i < len; i++)
        SHADOW[at + i] = k.run[3 + i] = BLK(at + i);
    return encode_typed(WIRE, LINK_T_RUN, k.run, 3 + len, 0, 0);
}
#endif

static unsigned commit_frame(void) {
    uint8_t g = k.gen++;
    k.commits++;
    k.commit_due = k.dirty = 0;
    return encode_typed(WIRE, LINK_T_COMMIT, &g, 1, 0, 0);
}

#ifdef LINK_FAST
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
#else
static unsigned display(void) {
    unsigned end = k.cursor + SCAN_PER_TICK;
    if (end > LINK_BLOCK)
        end = LINK_BLOCK;
    for (unsigned i = k.cursor; i < end; i++) {
        if (BLK(i) == SHADOW[i])
            continue;
        /* Run from i: extend over gaps of < 4 equal bytes, up to LINK_RUN_MAX. */
        unsigned last = i, j = i + 1;
        for (; j < LINK_BLOCK && j - i < LINK_RUN_MAX && j - last <= 4; j++)
            if (BLK(j) != SHADOW[j])
                last = j;
        k.cursor = last + 1;
        k.dirty = 1;
        k.runs++;
        return run_frame(i, last + 1 - i);
    }
    k.cursor = end;
    if (k.cursor < LINK_BLOCK)
        return 0;
    k.cursor = 0; /* sweep complete */
    if (k.dirty || k.commit_due)
        return commit_frame();
    if (k.passes - k.last_refresh >= REFRESH_TICKS) {
        unsigned at = k.refresh_at, len = LINK_BLOCK - at < LINK_RUN_MAX ? LINK_BLOCK - at : LINK_RUN_MAX;
        k.refresh_at = at + len >= LINK_BLOCK ? 0 : at + len;
        k.last_refresh = k.passes;
        k.refreshes++;
        k.commit_due = 1;
        return run_frame(at, len);
    }
    return 0;
}
#endif

static unsigned stats_frame(void) {
    uint8_t s[sizeof(struct link_stats)];
    s[0] = 0;
    s[1] = k.on;
#ifdef LINK_INPUT
    if (remote_active()) s[1] |= 2;      /* bit1: remote control granted */
    rin.stats_due = 0;
#endif
    put32(s + 2, k.ax_lost);
    put32(s + 6, k.ax_sent);
    put32(s + 10, k.runs);
    put32(s + 14, k.commits);
    put32(s + 18, k.refreshes);
    put32(s + 22, k.wire_lost);
    k.last_stats = k.passes;
    return encode_typed(WIRE, LINK_T_STATS, s, sizeof s, 0, 0);
}

static unsigned next_frame(void) {
    unsigned n = take_ax();
    if (n)
        return n;
#ifdef LINK_DUPLEX
#ifdef LINK_APPS
    if (app_panel.state == APP_RUNNING) return panel_poll();
#ifndef LINK_FAST
    return 0;
#endif
#endif
    if (peer.receipt) {
        uint8_t kind = LINK_RECEIPT;
        peer.receipt = 0;
        return encode_typed(WIRE, LINK_T_HELLO, &kind, 1, peer.seq, 4);
    }
#ifdef LINK_INPUT
    {
        unsigned n = input_result_frame();
        if (n) return n;
    }
#endif
#ifdef LINK_MSG
    {
        unsigned n = result_frame();
        if (n) return n;
    }
    /* Quiet stays quiet unless the radio itself authorized phone messaging. */
    int msg_poll = msg_authorized() && k.passes - peer.last >= STATS_TICKS;
#else
    int msg_poll = 0;
#endif
#ifdef LINK_INPUT
    if (remote_active() && !input.n && k.passes - peer.last >= remote_poll()) msg_poll = 1;
#endif
#ifdef LINK_COMPANION
    if (comp.watched && k.passes - peer.last >= WATCH_POLL) msg_poll = 1; /* page open */
#endif
    unsigned mode = link_mode;
    if (mode == PROBE || msg_poll || (mode == MIRROR && k.passes - peer.last >= STATS_TICKS)) {
        if (mode == PROBE) link_mode = QUIET;
#ifdef LINK_FAST
        if (fast.offered) { /* unanswered: an older XIAO, or a lost frame */
            fast.offered = 0;
            fast.unanswered++;
#ifdef LINK_APPS
            ring.plain = ring.burst; /* paced offer next, then wait FAST_RETRY */
            ring.burst = 0;
            if (!ring.plain)
#endif
            fast.fail_at = k.passes;
        } else if (!fast.on && !fast.due && peer.accepted && k.passes - fast.last_ok < 2 * STATS_TICKS &&
                   (!fast.fail_at || k.passes - fast.fail_at >= FAST_RETRY) && dtc_free()) {
            uint8_t o[6] = {LINK_CAPS_OFFER, 0, 0, 0, 0, LINK_BRR_FAST};
            peer.last = k.passes;
            put32(peer.seq, k.passes);
            peer.pending = 1;
            fast.offered = 1;
#ifdef LINK_APPS
            ring.burst = !ring.plain;
            if (ring.burst) o[5] = LINK_CAPS_BURST;
#endif
            for (unsigned i = 0; i < 4; i++) o[1 + i] = peer.seq[i];
            return encode_typed(WIRE, LINK_T_CAPS, o, sizeof o, 0, 0);
        }
#endif
        uint8_t kind = LINK_POLL, type = LINK_T_HELLO;
#ifdef LINK_COMPANION
        type = (uint8_t)comp_poll_type();
        if (type == LINK_T_INFO) kind = LINK_INFO_REQUEST;
#endif
        peer.last = k.passes;
        put32(peer.seq, k.passes);
        peer.pending = 1;
        return encode_typed(WIRE, type, &kind, 1, peer.seq, 4);
    }
#ifdef LINK_INPUT
    if (rin.stats_due) return stats_frame();
    if (mode != MIRROR && !remote_active()) return 0; /* remote control needs the live screen */
#else
    if (mode != MIRROR) return 0;
#endif
#endif
    if (k.passes - k.last_stats >= STATS_TICKS)
        return stats_frame();
    return display();
}

static void sci_off(void) {
    SCR = 0;
#ifdef LINK_FAST
    fast_stop();
    fast.due = fast.offered = 0;
#endif
#ifdef LINK_DUPLEX
    R(0x8c060) &= ~0x20u;
    input.active = peer.pending = 0;
#endif
    BRR = k.saved;
    MSTP |= STOP;
    k.on = 0;
}

#ifdef LINK_DUPLEX
/* Turning the radio off at the panel can leave the CPU's peripherals as they
 * were (live: P05 input enable still set, SCR 30h, SCI4 clock stopped). Taken
 * for another owner, that locked the link out until DC was removed. With the
 * clock stopped and neither pin driven nobody is using SCI4, so before this
 * module's first use, and after a restart under it, clear what is left. */
static void sci_reclaim(void) {
    if (k.owned || !(MSTP & STOP) || (R(0x8c000) & 0x30)) return;
#ifdef LINK_FAST /* registers only: fast_stop() would drop an offer in flight */
#ifdef LINK_APPS
    ring_stop();
#endif
    R(IER1D) &= (uint8_t)~1u;
    R(ISELR232) = 0;
    R(IR232) = 0;
    if ((R(DTC_ST) & 1) && L(DTC_VBR) == VEC_BASE) R(DTC_ST) = 0;
#endif
    R(0x8c060) &= ~0x20u;
}
#endif
static int sci_on(void) {
#ifdef LINK_DUPLEX
    sci_reclaim();
    if ((R(0x8c000) & 0x20) || (R(0x8c060) & 0x20) || (R(0x8721c) & 0x80))
        return 0;
#endif
    if (!(MSTP & STOP) || (R(0x8c000) & 0x10) || R(0x871e8) || (R(0x8721d) & 1))
        return 0; /* someone else owns SCI4, or the port mux is not ours */
    MSTP &= ~STOP;
    if (MSTP & STOP)
        return 0;
#ifdef LINK_DUPLEX
    if (!k.owned) SCR = 0;   /* writable only with the clock running */
    k.owned = 1;
#endif
    if (SCR || R(0x88260) || (R(0x88266) & 1)) {
        MSTP |= STOP;
        return 0;
    }
    k.saved = BRR;
    BRR = 159; /* 9600 at PCLK 49.152 MHz */
    k.on = 1;
    return 1;
}

void TICK_BODY(void) {
    k.passes++;
#ifdef LINK_APPS
    panel_tick();
#endif
#ifdef LINK_COMPANION
    comp_tick();             /* before input_tick: a grant takes the remote-auth path */
#endif
#ifdef LINK_INPUT
    input_tick();
#endif
#ifdef LINK_DUPLEX
    if (k.on && (MSTP & STOP)) {
        /* A restart can remove the clock while RAM still claims SCI4. */
        R(0x8c060) &= ~0x20u;
        k.n = k.on = k.owned = input.active = peer.pending = 0;
        k.wire_lost++;
#ifdef LINK_FAST
        fast_stop();
        fast.due = fast.offered = 0;
#endif
    }
    if (k.on && (SCR & 0x10)) receive();
#endif
#ifdef LINK_FAST
    if (k.on) {
        if (fast.due && !k.n && (SSR & 4)) {
            fast.due = 0;
            if (!fast_begin()) fast.fail_at = k.passes;
        }
        if (fast.on && k.passes - fast.last_ok > FAST_TIMEOUT && !(k.n && txrec.cra))
            fast_end();
    }
#endif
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
#ifdef LINK_DUPLEX
    if (!(SCR & 0x20)) {
        R(0x8c060) |= 0x20;
#if defined(LINK_APPS) && defined(LINK_FAST)
        SCR = fast.on ? SCR_FAST : 0x30;
#else
        SCR = 0x30; /* TE + RE, no RX interrupts */
#endif
    }
#else
    if (!(SCR & 0x20))
        SCR = 0x20; /* TE */
#endif
#ifdef LINK_FAST
    if (fast.on && k.pos == k.n) {
        if (txrec.cra) { /* the DTC is still moving bytes */
            /* TEND with bytes left means no transfer is running: the DTC
             * answers a TXI in well under a microsecond, a pass is ~0.9 ms. */
            fast.idle = (SSR & 4) ? (uint8_t)(fast.idle + 1) : 0;
            if (fast.idle >= STALL_IDLE || ++k.wait >= FAST_WAIT) dtc_stall();
            return;
        }
        if (SSR & 4) { /* last byte shifted out */
            txi_off();
            k.n = 0;
            return;
        }
    }
    if (fast.on && k.pos == 0 && (SSR & 128)) {
        dtc_kick(k.n);
        k.pos = k.n;
        k.wait = 0;
        return;
    }
#endif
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
