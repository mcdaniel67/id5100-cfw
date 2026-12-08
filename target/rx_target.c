#include "aprs_fixed.h"
#include "aprs_lifecycle.h"
#include "generated/fixed_beacon.h"
#ifdef BEACON_DYNAMIC
#include "beacon/packet_slot.h"
#endif

typedef void (*handler_fn)(void);

#ifdef BEACON_HOST_TEST
extern unsigned char beacon_test_ram[];
extern void beacon_test_stock_isr(void);
extern uint8_t beacon_test_band(void);
extern void beacon_test_tone_start(uint8_t);
extern void beacon_test_tone_stop(void);
#define MMIO32(address) (*(volatile uint32_t *)(beacon_test_ram + (address)))
#define MMIO16(address) (*(volatile uint16_t *)(beacon_test_ram + (address)))
#define MMIO8(address) (beacon_test_ram[(address)])
#define APRS_STATE ((volatile struct aprs_state *)(beacon_test_ram + APRS_STATE_ADDRESS))
#define STOCK_ISR beacon_test_stock_isr
#else
#define MMIO32(address) (*(volatile uint32_t *)(address))
#define MMIO16(address) (*(volatile uint16_t *)(address))
#define MMIO8(address) (*(volatile uint8_t *)(address))
#define APRS_STATE ((volatile struct aprs_state *)APRS_STATE_ADDRESS)
#define STOCK_ISR ((handler_fn)0xfff2451bu)
#endif
static uint8_t read_low_ram(uint32_t address) __attribute__((noipa));
static uint8_t read_low_ram(uint32_t address) { return MMIO8(address); }
#ifdef BEACON_BUILD
#define BEACON_COMMAND MMIO8(0x0001c440u)
#endif
#define TPU3_TGRA MMIO16(APRS_TPU3_TGRA_ADDRESS)
#define TPU8_TGRA MMIO16(APRS_TPU8_TGRA_ADDRESS)
#define HALF_FLAG MMIO8(0x0000d529u)
#define IRQ_FLAG MMIO8(0x00008707au)
#ifdef BEACON_DYNAMIC
#define PACKET_SLOT ((volatile struct aprs_packet_slot *)&MMIO8(APRS_SLOT_ADDR))
#endif
#define TX_REQUEST_FLAGS MMIO32(0x00011ff0u)
#define TX_PATH_STATE MMIO8(0x00012422u)
#define SCHEDULER_MODE MMIO8(0x0001400cu)
#define DIGITAL_AUDIO_FLAGS MMIO8(0x0000e686u)
#define DIGITAL_AUDIO_FLAGS_2 MMIO8(0x0000e687u)
#define DATA_AUDIO_MODE MMIO8(0x0000acfcu)
#define DATA_AUDIO_GATE MMIO8(0x00012429u)
#define TONE_ID MMIO8(0x00010319u)
#define TONE_DMA_MARKER MMIO8(0x0001034bu)
#define TONE_FLAGS MMIO8(0x0000ad09u)
#define DACR MMIO8(0x000880c4u)

typedef uint8_t (*stock_u8_fn)(void);
typedef void (*stock_u8_arg_fn)(uint8_t);
typedef void (*stock_void_fn)(void);

#ifdef BEACON_HOST_TEST
#define STOCK_BAND_SELECT beacon_test_band
#define STOCK_TONE_START beacon_test_tone_start
#define STOCK_TONE_STOP beacon_test_tone_stop
#else
#define STOCK_BAND_SELECT ((stock_u8_fn)0xfff45941u)
#define STOCK_TONE_START ((stock_u8_arg_fn)0xfff243bbu)
#define STOCK_TONE_STOP ((stock_void_fn)0xfff246b5u)
#endif

enum aprs_poc_phase {
    APRS_POC_WAIT_PTT = 0,
    APRS_POC_STREAM = 1,
    APRS_POC_DONE = 2,
    APRS_POC_FAULT = 0xff,
};

enum aprs_poc_fault {
    APRS_POC_OK = 0,
    APRS_POC_TX_LOST = 1,
    APRS_POC_STALL = 2,
    APRS_POC_TONE_START = 3,
    APRS_POC_TONE_STOP = 4,
    APRS_POC_ARM = 5,
};

/*
 * Static identity of the slot this module replaces (RX610 manual, interrupt
 * table; M_app vector/handler tables):
 *
 *   INTB+0x1e8 (0xfffffd68) -> 0xffffd334 -> flash slot 0xfff001e8
 *   slot 0xfff001e8         -> 0xfff2451b
 *   vector 122 / 0x1e8      = TPU3 TGI3A, flag IR122 at 0x8707a
 *
 * TPU8 TGI8A is vector 151 / 0x25c (IR151 at 0x87097), and its flash slot
 * 0xfff0025c is the default stub 0xfff64467.  The refill ISR is therefore TPU3,
 * not TPU8.  TPU8 is the DMA activation source (DMCRA.DCTG=21, TGI8A; DMMOD:
 * 16-bit, single operand, source +2, destination fixed), and TPU8.TCR is
 * programmed to 0x29 = PCLK/4 with clear-on-TGRA by FUN_fff240af.  Stock
 * rates are TPU8 49 152 000/4/380 = 32 336.8 Hz (one DAC sample per TGI8A) and
 * TPU3 49 152 000/64/190 = 4 042.1 Hz (8 samples per TGI3A), which match.
 * Scaling both periods by 4.75 keeps that ratio:
 *
 *     TPU8.TGRA 379 -> 79   (period 380 -> 80, 153 600 samples/s)
 *     TPU3.TGRA 189 -> 39   (period 190 -> 40, 19 200 refills/s)
 *     8 samples/refill * 19 200 = 153 600 samples/s
 *
 * TGI3A's dispatcher at 0xffffd334 saves R1-R5 and R14-R15 before this call.
 * The normal RX ABI makes this function preserve any R6-R13 it uses.  Thus a
 * normal function, not an `interrupt` function, matches the stock table slot.
 */
static inline __attribute__((always_inline)) uint32_t irq_save(void)
{
#ifdef BEACON_HOST_TEST
    return 0;
#else
    uint32_t psw;
    __asm__ volatile("mvfc psw, %0\n\tclrpsw i" : "=r"(psw) :: "memory");
    return psw;
#endif
}

static inline __attribute__((always_inline)) void irq_restore(uint32_t psw)
{
#ifdef BEACON_HOST_TEST
    (void)psw;
#else
    __asm__ volatile("mvtc %0, psw" :: "r"(psw) : "memory", "cc");
#endif
}

static volatile uint16_t *select_output(volatile struct aprs_state *state)
{
    if ((HALF_FLAG & 0x80u) == 0) {
        HALF_FLAG |= 0x80u;
        state->half = 0;
        return &MMIO16(APRS_BUFFER_A_ADDRESS);
    }
    HALF_FLAG &= 0x7fu;
    state->half = 1;
    return &MMIO16(APRS_BUFFER_B_ADDRESS);
}

static void disarm(volatile struct aprs_state *state)
{
    state->active = 0;
    state->draining = 0;
    TPU3_TGRA = state->saved_tpu3_tgra;
    TPU8_TGRA = state->saved_tgra;
}

#ifdef BEACON_BUILD
__attribute__((section(".text.isr"), used))
#else
__attribute__((section(".text.entry"), used))
#endif
void aprs_tgi3a_entry(void)
{
    volatile struct aprs_state *state = APRS_STATE;
    volatile uint16_t *output;
    unsigned i;
    const uint8_t *symbols = aprs_fixed_symbols;
    unsigned limit = APRS_FIXED_SYMBOL_COUNT;
#ifdef BEACON_DYNAMIC
    if (state->band & 0x80u) {
        symbols = (const uint8_t *)&MMIO8(APRS_SLOT_PACKED);
        limit = (PACKET_SLOT->magic == APRS_SLOT_MAGIC) ? PACKET_SLOT->symbols : 0;
        if (limit > APRS_SYMBOL_MAX) limit = 0;
    }
#endif
    if (
#ifdef BEACON_BUILD
        MMIO32(0x1c000u) != 0x4e49374fu ||
#endif
        state->magic != APRS_MAGIC || !state->active ||
        state->symbol_count == 0 || state->symbol_count > limit ||
        state->symbol_index > state->symbol_count) {
        STOCK_ISR();
        return;
    }

    /* TPU3 TGI3A's flag.  The stock handler clears this exact bit before any
     * work; the dispatcher does not, so leaving it set would keep the source
     * pending. */
    IRQ_FLAG &= 0xfeu;

    /* Self-disarm if stock TX has already gone away.  The lifecycle also
     * observes this flag and performs the unkey/fault latch outside the ISR. */
    if ((TX_PATH_STATE & 0x80u) == 0 ||
        (read_low_ram(0x0000065cu) & 0x80u) == 0) {
        state->tx_lost = 1;
        disarm(state);
        return;
    }

    /* Drain both halves after the last data refill before restoring timing. */
    if (state->draining) {
        output = select_output(state);
        for (i = 0; i < APRS_SAMPLES_PER_REFILL; ++i)
            output[i] = APRS_DAC_CENTER;
        if (--state->draining == 0)
            disarm(state);
        return;
    }

    output = select_output(state);
    if (aprs_refill((struct aprs_state *)state, (uint16_t *)output, symbols)) {
        /* Do not restore the stock TGRAs yet: the next refill writes the
         * remaining half with APRS_DAC_CENTER and then disarms. */
        state->draining = 2;
    }
}

static int stock_tx_keyed(uint8_t band)
{
    /* TX-REQUEST-ACCEPTANCE section 9: the old per-band flag does not
     * describe steady keying on this unit. Wait for entry to complete. */
    return band < APRS_MAX_BAND && (TX_PATH_STATE & 0x80u) != 0 &&
           (read_low_ram(0x0000065cu) & 0x80u) != 0 && MMIO8(0x11fddu) == 0;
}

#ifdef BEACON_BUILD
#define API_RECORD ((volatile struct beacon_api *)&MMIO8(BEACON_API_ADDR))
#define API_ADDR(fn) ((uint32_t)(uintptr_t)(fn))
/* Published before PLAT_MAGIC, so a module that can read the record can call
 * into this build; see APRS-TX.md section 2. */
static void publish_api(void)
{
    volatile struct beacon_api *api = API_RECORD;
    api->magic = 0;
    api->rev = BEACON_API_REV;
#ifdef BEACON_DYNAMIC
    api->flags = BEACON_API_DYNAMIC;
#else
    api->flags = 0;
#endif
    api->fixed_begin = API_ADDR(&aprs_fixed_begin);
    api->ready = API_ADDR(&aprs_dynamic_ready);
    api->begin = API_ADDR(&aprs_dynamic_begin);
    api->abort = API_ADDR(&aprs_fixed_abort);
    api->magic = BEACON_API_MAGIC;
}

/* Called by plat_arm after the QUICK check, before PLAT_MAGIC is published. */
void aprs_beacon_reset(void)
{
    volatile uint8_t *p = (volatile uint8_t *)APRS_STATE;
    unsigned i;
    for (i = 0; i < sizeof(struct aprs_state); ++i) p[i] = 0;
    BEACON_COMMAND = 0;
#ifdef BEACON_DYNAMIC
    PACKET_SLOT->magic = 0;
#endif
#ifdef BEACON_AUTO
    MMIO32(0x1c310u) = 0;   /* the autonomous runner is always disarmed at boot */
#endif
    publish_api();
}
#endif

#ifdef BEACON_DYNAMIC
/* Only the host can publish the slot. Recheck policy and snapshot at PTT;
 * an allowed packet may never turn into a stale/no-fix transmission. */
#ifdef INTEGRATED_BUILD
#include "aprs_gps.h"
static uint8_t live_gps_read8(uint32_t a) { return MMIO8(a); }
#endif
static int packet_ready(int check_live)
{
    volatile struct aprs_packet_slot *p = PACKET_SLOT;
    struct aprs_input staged, live;
    unsigned i, manual_staged, manual_live;
    const uint8_t *frame=(const uint8_t *)&MMIO8(APRS_SLOT_FRAME);
    const uint8_t *packed=(const uint8_t *)&MMIO8(APRS_SLOT_PACKED);

    if (p->magic != APRS_SLOT_MAGIC || p->symbols == 0 ||
        p->symbols > APRS_SYMBOL_MAX || p->frame_len < 18 || p->frame_len > APRS_FRAME_MAX ||
        p->manual > 1 || p->manual_policy > 1 ||
        (uint32_t)(MMIO32(0x1c300u)-p->staged_pass) > 33900u) return 0;
    for (i=0; i<sizeof staged; ++i) ((uint8_t *)&staged)[i]=((volatile uint8_t *)&p->input)[i];
    if (aprs_position_verdict(&staged,p->manual_policy,&manual_staged)!=APRS_ALLOWED ||
        manual_staged!=p->manual) return 0;
    if (check_live) {
        /* The GPS age pair advances every tick, so it is deliberately not part of
         * the fingerprint.  What must still hold is that this frame is still true:
         * both snapshots pass the shared predicate with the same provenance and the
         * live position container is unchanged. */
#ifdef INTEGRATED_BUILD
        if (!aprs_gps_snapshot(&live, live_gps_read8)) return 0;
#else
        live.state=MMIO8(0x13909u); live.mode=MMIO8(0x13b7eu);
        live.age_slot=MMIO8(0x13b7fu); live.age_hi=MMIO8(0x13b80u); live.age_lo=MMIO8(0x13b81u);
        for (i=0; i<12; ++i) { live.record[i]=MMIO8(0x13b8au+i); live.configured[i]=staged.configured[i]; }
#endif
        if (aprs_position_verdict(&live,p->manual_policy,&manual_live)!=APRS_ALLOWED ||
            manual_live!=manual_staged) return 0;
        for (i=0; i<12; ++i) if (live.record[i]!=staged.record[i]) return 0;
    }
    if (aprs_crc16(packed,(p->symbols+7u)/8u)!=
        (uint16_t)(((unsigned)p->checksum_hi<<8)|p->checksum_lo)) return 0;
    if (aprs_crc16(frame,p->frame_len-2u)!=
        (uint16_t)(frame[p->frame_len-2u]|((unsigned)frame[p->frame_len-1u]<<8))) return 0;
    return 1;
}
/* RAM-orchestrator API (pinned by beacon.ld at 0xFFFCDD0C/0x10/0x14).
 * A module keys through the stock arbiter and enters the stock audio route,
 * then calls these; it never writes the cave and never needs our addresses. */
__attribute__((used))
int aprs_dynamic_ready(void)
{
    return packet_ready(1);
}

static int dynamic_begin(uint8_t band, int check_live)
{
    uint32_t psw;
    int ok;

    if (!packet_ready(check_live))
        return 0;
    psw = irq_save();
    ok = aprs_fixed_begin(band);
    if (ok) {
        APRS_STATE->symbol_count = PACKET_SLOT->symbols;
        APRS_STATE->band = (uint8_t)(band | 0x80u);
    }
    irq_restore(psw);
    return ok;
}
__attribute__((used))
int aprs_dynamic_begin(uint8_t band)
{
    return dynamic_begin(band, 1);
}

#ifdef INTEGRATED_BUILD
/* Integrated runner only: it just published a coherent live fix this tick. */
int aprs_dynamic_begin_fresh(uint8_t band)
{
    return dynamic_begin(band, 0);
}
#endif
#else
/* A fixed-only build has no staged packet: both API entries refuse. */
__attribute__((used))
int aprs_dynamic_ready(void)
{
    return 0;
}

__attribute__((used))
int aprs_dynamic_begin(uint8_t band)
{
    (void)band;
    return 0;
}
#endif

static int analog_audio_gate(void)
{
    if ((DIGITAL_AUDIO_FLAGS & 0xf1u) != 0 ||
        (DIGITAL_AUDIO_FLAGS_2 & 0x40u) != 0)
        return 0;
    return DATA_AUDIO_MODE == 0 || (DATA_AUDIO_GATE & 0x40u) == 0;
}

static int tone_idle(void)
{
    return TONE_ID == 0x30u && (TONE_FLAGS & 0x13u) == 0;
}

static int stop_carrier(void)
{
    /* FFF243BB sets this marker.  Its nonzero branch makes FFF246B5 disable
     * the path without entering the otherwise-unbounded DMA-idle poll. */
    if (TONE_DMA_MARKER == 0)
        return 0;
    STOCK_TONE_STOP();
    return TONE_ID == 0x30u;
}

static void poc_fault(volatile struct aprs_state *state, uint8_t fault)
{
    int owned = state->lifecycle_phase == APRS_POC_STREAM ||
                state->active || state->draining;
    if (state->active || state->draining)
        aprs_fixed_abort();
    if (owned) (void)stop_carrier();
    state->lifecycle_fault = fault;
    state->lifecycle_phase = APRS_POC_FAULT;
}

/*
 * First hardware PoC: emit one frame per operator-held PTT interval.  This
 * function never asserts or releases PTT.  FFF44506 is deliberately absent:
 * this build uses operator-held PTT. Synthetic per-pass requests were proved
 * separately by txprobe, but are deliberately not part of this manual PoC.
 *
 * The normal scheduler mode is required because the stock DTMUTE task only
 * runs on that path.  Releasing PTT returns to WAIT_PTT; a fault remains
 * latched until reboot.
 */
__attribute__((used))
void aprs_ptt_poc_step(void)
{
    volatile struct aprs_state *state = APRS_STATE;
    uint8_t band;
    uint8_t count;
#ifdef BEACON_DYNAMIC
    uint8_t dynamic = 0;
#endif

    if (state->magic != APRS_MAGIC) {
        state->active = 0;
        state->done = 0;
        state->draining = 0;
        state->tx_lost = 0;
        state->lifecycle_phase = APRS_POC_WAIT_PTT;
        state->lifecycle_fault = APRS_POC_OK;
        state->last_isr_low = 0;
        state->stall_passes = 0;
        state->magic = APRS_MAGIC;
    }

#ifdef BEACON_BUILD
    /* A single command arms one operator-held interval; no boot-time or
     * periodic beacon. Abort never calls a PTT function. */
    if (BEACON_COMMAND == 0xffu) {
        BEACON_COMMAND = 0;
        poc_fault(state, APRS_POC_ARM);
        return;
    }
#endif
    if (state->lifecycle_phase == APRS_POC_FAULT)
        return;

    if ((TX_PATH_STATE & 0x80u) == 0) {
        if (state->lifecycle_phase == APRS_POC_STREAM && !state->done) {
            poc_fault(state, APRS_POC_TX_LOST);
            return;
        }
        /* This is also the warm-reset guard.  SRAM can retain APRS_MAGIC and
         * saved TGRAs across reset, so never restore timer values merely
         * because stale RAM says a burst was active.  The stock tone stop owns
         * peripheral teardown once TX is absent. */
        if (state->active || state->draining)
            aprs_fixed_abort();
        if (state->lifecycle_phase == APRS_POC_STREAM &&
            TONE_DMA_MARKER != 0)
            (void)stop_carrier();
        state->lifecycle_phase = APRS_POC_WAIT_PTT;
        return;
    }

    band = STOCK_BAND_SELECT();
    if (!stock_tx_keyed(band)) {
        if (state->lifecycle_phase == APRS_POC_STREAM)
            poc_fault(state, APRS_POC_TX_LOST);
        return;
    }

    if (state->lifecycle_phase == APRS_POC_WAIT_PTT) {
        if (SCHEDULER_MODE != 0 || !analog_audio_gate() || !tone_idle())
            return;

#ifdef BEACON_BUILD
#ifdef BEACON_DYNAMIC
        dynamic = BEACON_COMMAND == 0xa6u;
        if (dynamic && !packet_ready(1)) {
            BEACON_COMMAND = 0;
            poc_fault(state, APRS_POC_ARM);
            return;
        }
        if (!dynamic && BEACON_COMMAND != 0xa5u) return;
#else
        if (BEACON_COMMAND != 0xa5u) return;
#endif
        BEACON_COMMAND = 0;  /* consume exactly once before any hardware call */
#endif
        state->lifecycle_phase = APRS_POC_STREAM; /* own subsequent teardown */
        STOCK_TONE_START(1);
        if (TONE_ID != 1u || (DACR & 0x80u) == 0 ||
            TPU8_TGRA != APRS_TPU8_STOCK_TGRA ||
            TPU3_TGRA != APRS_TPU3_STOCK_TGRA) {
            poc_fault(state, APRS_POC_TONE_START);
            return;
        }
        if (!(
#ifdef BEACON_DYNAMIC
            dynamic ? aprs_dynamic_begin(band) :
#endif
            aprs_fixed_begin(band))) {
            poc_fault(state, APRS_POC_ARM);
            return;
        }
        state->lifecycle_phase = APRS_POC_STREAM;
        state->last_isr_low = (uint8_t)state->isr_count;
        state->stall_passes = 0;
        return;
    }

    if (state->lifecycle_phase != APRS_POC_STREAM)
        return;
    if (state->tx_lost) {
        poc_fault(state, APRS_POC_TX_LOST);
        return;
    }
    if (state->done && !state->active) {
        if (!stop_carrier()) {
            state->lifecycle_fault = APRS_POC_TONE_STOP;
            state->lifecycle_phase = APRS_POC_FAULT;
            return;
        }
        state->lifecycle_phase = APRS_POC_DONE;
        return;
    }

    count = (uint8_t)state->isr_count;
    if (count == state->last_isr_low) {
        if (++state->stall_passes >= APRS_STALL_PASSES)
            poc_fault(state, APRS_POC_STALL);
    } else {
        state->last_isr_low = count;
        state->stall_passes = 0;
    }
}

/*
 * The state publish and both TGRA writes are one critical section.  PSW.I is
 * cleared (maskable interrupts disabled) and the saved PSW restored afterwards,
 * so this nests correctly under a caller that already has interrupts masked.
 */
__attribute__((used))
int aprs_fixed_begin(uint8_t band)
{
    uint16_t stock_tpu3;
    uint16_t stock_tpu8;
    uint32_t psw;

    if (band >= APRS_MAX_BAND)
        return 0;

    stock_tpu3 = TPU3_TGRA;
    stock_tpu8 = TPU8_TGRA;
    psw = irq_save();
    TPU3_TGRA = APRS_TPU3_BURST_TGRA;
    TPU8_TGRA = APRS_TPU8_BURST_TGRA;
    aprs_state_begin((struct aprs_state *)APRS_STATE, APRS_FIXED_SYMBOL_COUNT,
                     stock_tpu8, stock_tpu3, band);
    irq_restore(psw);
    return 1;
}

__attribute__((used))
void aprs_fixed_abort(void)
{
    volatile struct aprs_state *state = APRS_STATE;
    uint32_t psw;

    /* Never restore uninitialised saved TGRAs after an ARM that never
     * published state (e.g. invalid band). */
    if (state->magic != APRS_MAGIC)
        return;

    psw = irq_save();
    state->active = 0;
    state->draining = 0;
    TPU3_TGRA = state->saved_tpu3_tgra;
    TPU8_TGRA = state->saved_tgra;
    irq_restore(psw);
}

/* ------------------------------------------------------------------------- */
/* Fail-closed radio glue.  The unresolved stock actions are callbacks, not
 * blind MMIO.  Integration replaces this table (or the individual callbacks)
 * only after the static/bench questions in notes/APRS-TX.md
 * are settled.  With the table as-is, GATE is false and the beacon never keys.
 */
static int glue_gate(void *ctx)
{
    (void)ctx;
    return 0;
}

static int glue_band(void *ctx)
{
    (void)ctx;
    return 0;
}

static int glue_request_tx(void *ctx)
{
    (void)ctx;
    return 0;
}

static int glue_tx_request_pending(void *ctx)
{
    (void)ctx;
    return (TX_REQUEST_FLAGS & 0x06u) != 0;
}

static int glue_tx_keyed(void *ctx)
{
    const struct aprs_lifecycle *lc = (const struct aprs_lifecycle *)ctx;
    return lc != 0 && stock_tx_keyed(lc->band);
}

static int glue_tx_lost(void *ctx)
{
    (void)ctx;
    return APRS_STATE->tx_lost != 0;
}

static int glue_start_tone(void *ctx, uint32_t duration_ms)
{
    (void)ctx;
    (void)duration_ms;
    /* Unresolved: the integration must call stock FUN_FFF03264(id,1,dur)
     * after the gate proves FFF1B11B()==0 and the ACFC/0x12429 condition.
     * There is no unmute API and no PG3 write here. */
    return 0;
}

static void glue_stop_tone(void *ctx)
{
    (void)ctx;
    /* Unresolved: guarded stock stop FUN_FFF03212 / FUN_FFF246B5. */
}

static int glue_arm(void *ctx, uint8_t band)
{
    (void)ctx;
    return aprs_fixed_begin(band);
}

static int glue_is_armed(void *ctx)
{
    (void)ctx;
    return APRS_STATE->magic == APRS_MAGIC && APRS_STATE->active != 0;
}

static int glue_is_done(void *ctx)
{
    (void)ctx;
    return APRS_STATE->done != 0;
}

static uint32_t glue_isr_count(void *ctx)
{
    (void)ctx;
    return APRS_STATE->isr_count;
}

static void glue_abort(void *ctx)
{
    (void)ctx;
    aprs_fixed_abort();
}

static void glue_unkey(void *ctx)
{
    (void)ctx;
    /* Unresolved on purpose: never write 0x11FF0 or call FFF44506(0) here. */
}

static uint32_t glue_now_ms(void *ctx)
{
    (void)ctx;
    return 0;
}

const struct aprs_lifecycle_ops aprs_radio_glue_ops = {
    .gate = glue_gate,
    .band = glue_band,
    .request_tx = glue_request_tx,
    .tx_request_pending = glue_tx_request_pending,
    .tx_keyed = glue_tx_keyed,
    .tx_lost = glue_tx_lost,
    .start_tone = glue_start_tone,
    .stop_tone = glue_stop_tone,
    .arm = glue_arm,
    .is_armed = glue_is_armed,
    .is_done = glue_is_done,
    .isr_count = glue_isr_count,
    .abort = glue_abort,
    .unkey = glue_unkey,
    .now_ms = glue_now_ms,
};
