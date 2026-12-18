/* 1.85 messaging regression review: cancellation, stale requests and replay
 * on MAIN, host-only, through the existing mailbox/runner interfaces.
 * Complements target/service/test_msgtx.c (which stays untouched); the RF
 * mock and fixtures are the same ones that suite uses. Offline; no hardware.
 *
 * Build from the repo root (same flags as the service Makefile's test_msgtx):
 *   cc -std=c99 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined \
 *     -DBEACON_BUILD -DBEACON_HOST_TEST -DBEACON_DYNAMIC -DBEACON_AUTO \
 *     -DBEACON_TIMED -DAPRS_STATE_ADDRESS=0x1c400u -Wno-int-to-pointer-cast \
 *     tests/test_message_lifecycle.c target/aprs_packet.c target/aprs_fixed.c \
 *     target/aprs_gps.c target/settings/runtime.c target/settings/preferences.c \
 *     target/aprs_message.c -o work/plan185/test_message_lifecycle
 *   ASAN_OPTIONS=detect_leaks=0 work/plan185/test_message_lifecycle
 */
#define INTEGRATED_BUILD
#define LINK_MSG
void aprs_run_step(void);
#define main msg_lifecycle_fixture
#include "../target/service/test_beacon.c"
#undef main
uint8_t aprs_channel;
uint8_t aprs_owner;
void aprs_run_step(void) { aprs_run_step_at(0, 1, SERVICE_TX_ALLOWED); }
#include "../target/service/service.c"
#include <string.h>

#define BOX ((volatile struct link_msg_box *)&MMIO8(LINK_MSG_BOX_ADDR))
#define MST ((struct link_msg_state *)&MMIO8(LINK_MSG_STATE_ADDR))
static volatile struct beacon_status *r;
static uint16_t next_id = 1;

static struct link_msg_req make(unsigned kind, const char *call, unsigned ssid, const char *to,
                                const char *id, const char *text)
{
    struct link_msg_req q;
    memset(&q, ' ', sizeof q);
    q.kind = (uint8_t)kind; q.src_ssid = (uint8_t)ssid;
    memcpy(q.src_call, call, strlen(call));
    memcpy(q.addressee, to, strlen(to));
    q.msgid_len = (uint8_t)strlen(id);
    memset(q.msgid, 0, sizeof q.msgid); memcpy(q.msgid, id, q.msgid_len);
    q.text_len = (uint8_t)strlen(text);
    memset(q.text, 0, sizeof q.text); memcpy(q.text, text, q.text_len);
    return q;
}
static void module_loaded(int yes)
{
    *(uint32_t *)&MMIO8(0x1c00c) = yes ? 0x1d000u : 0u;
    memcpy((void *)&MMIO8(0x1d000), "RMOD", 4);
}
/* Field-wise write with a chosen req_id, as the link module offers it. */
static void offer_id(struct link_msg_req q, uint16_t id)
{
    unsigned i;
    BOX->magic = 0;
    for (i = 0; i < sizeof q; ++i) ((volatile uint8_t *)&BOX->req)[i] = ((uint8_t *)&q)[i];
    BOX->crc = aprs_message_crc(&q);
    BOX->req_id = id;
    BOX->result = 0;
    BOX->state = LINK_BOX_OFFERED;
    BOX->magic = LINK_MSG_BOX_MAGIC;
}
static void offer(struct link_msg_req q) { offer_id(q, next_id++); }
static void step(uint32_t t) { aprs_run_step_at(t, 1, SERVICE_TX_ALLOWED); }
/* Explicit synthetic station: NOCALL > AP5100 via WIDE1-1, empty comment. */
static void synthetic_station(void)
{
    struct aprs_settings *s = aprs_settings_state();
    struct aprs_config c;
    memset(&c, 0, sizeof c);
    memcpy(c.source.call, "NOCALL", 6);
    memcpy(c.destination.call, "AP5100", 6);
    memcpy(c.path[0].call, "WIDE1", 5);
    c.path[0].ssid = 1;
    c.path_count = 1;
    c.table = '/';
    c.symbol = '>';
    c.no_fix_manual = 0;
    s->active.packet = c;
    s->draft.packet = c;
}
static void fresh(void)
{
    reset(); counters_clear(); measured_fix();
    aprs_settings_init();
    synthetic_station();
    beacon_run_host_hz = RUN_APRS_HZ; beacon_run_host_busy = 0;
    aprs_owner = 0; MMIO8(0x11d3b) = 0;
    memset((void *)&MMIO8(LINK_MSG_BOX_ADDR), 0, sizeof(struct link_msg_box));
    module_loaded(1);
    step(1);
}
static void authorize(uint32_t t) { MMIO8(0x1c3f8) = 'M'; step(t); assert(MST->authorized); }
static void transmit(uint32_t *t)   /* one accepted message to RF and release */
{
    unsigned i;
    for (i = 0; i < 2000 && r->phase == BEACON_PHASE_IDLE; ++i) step((*t)++);
    assert(r->phase == BEACON_PHASE_REQUEST && beacon_run_requests);
    become_keyed(); step((*t)++);
    become_routed(); step((*t)++);
    assert(r->phase == BEACON_PHASE_STREAM && !r->fault);
    for (i = 0; i < PACKET_SLOT->symbols * 16u + 2u; ++i) aprs_tgi3a_entry();
    step((*t)++);
    TX_PATH_STATE = 0; step((*t)++);
    assert(r->phase == BEACON_PHASE_IDLE);
    MMIO8(0xe686) = 0; MMIO8(0xad09) = 0; MMIO8(0x8c030) = 0; MMIO8(0x1034b) = 0;
    MMIO8(0x880c4) = 0; MMIO8(0x10319) = 0x30; MMIO8(0x65c) = 0;
}

int main(void)
{
    struct link_msg_req hello = make(LINK_MSG_TEXT, "NOCALL", 7, "W7XYZ", "12", "hello from the truck");
    uint32_t t = 10, i, first;
    r = RUN_STATE_HOST;

    /* T1: replay of the unchanged SENT mailbox (state forced back to OFFERED,
     * same req_id and CRC) inside the duplicate window never keys again. */
    fresh(); t = 10; authorize(t++);
    offer(hello); step(t++);
    assert(BOX->state == LINK_BOX_ACCEPTED);
    transmit(&t);
    assert(BOX->state == LINK_BOX_SENT && MST->sent == 1);
    first = ((volatile struct beacon_status_timed *)r)->last_tx_ms;
    BOX->state = LINK_BOX_OFFERED;                    /* the replay */
    step(first + 10000);
    assert(BOX->state == LINK_BOX_REJECTED && BOX->result == LINK_MSG_DUPLICATE);
    {
        unsigned before = beacon_run_requests;
        for (i = 0; i < 5000; ++i) step(first + 10000 + i);
        assert(beacon_run_requests == before && MST->sent == 1 && !r->armed);
    }

    /* T2: replay protection is content-hash based, not req_id based. The same
     * request re-offered under the OLD id is still a duplicate; a new id with
     * changed text is a new message, not a replay. */
    fresh(); t = 10; authorize(t++);
    {
        uint16_t id = next_id;
        offer(hello); step(t++);
        transmit(&t);
        first = ((volatile struct beacon_status_timed *)r)->last_tx_ms;
        offer_id(hello, id); step(first + 10000);     /* stale id, same content */
        assert(BOX->state == LINK_BOX_REJECTED && BOX->result == LINK_MSG_DUPLICATE);
    }

    /* T3: owner change while queued cancels (never keys); offers without an
     * APRS TX owner are busy; the owner's return does not auto-send anything,
     * and the phone's re-offer is admitted (never sent, so not a duplicate). */
    fresh(); t = 10; authorize(t++); beacon_run_host_busy = 1;
    offer(hello); step(t++);
    assert(BOX->state == LINK_BOX_ACCEPTED && (r->flags & BEACON_MESSAGE));
    aprs_owner = APRS_NONE; step(t++);                /* focus left the APRS side */
    assert(BOX->state == LINK_BOX_FAILED && BOX->result == LINK_MSG_CANCELLED);
    assert(!MST->active && !(r->flags & BEACON_MESSAGE) && !beacon_run_requests);
    offer(hello); step(t++);
    assert(BOX->state == LINK_BOX_REJECTED && BOX->result == LINK_MSG_BUSY);
    aprs_owner = 0; beacon_run_host_busy = 0;
    for (i = 0; i < 3000; ++i) step(t++);             /* nothing latches back on */
    assert(!beacon_run_requests && !r->armed);
    offer(hello); step(t++);
    assert(BOX->state == LINK_BOX_ACCEPTED);
    transmit(&t);
    assert(BOX->state == LINK_BOX_SENT && MST->sent == 1);

    /* T4: a changed accepted payload fails revalidation and frees the slot. */
    fresh(); t = 10; authorize(t++); beacon_run_host_busy = 1;
    offer(hello); step(t++);
    assert(BOX->state == LINK_BOX_ACCEPTED);
    {
        struct link_msg_req evil = make(LINK_MSG_TEXT, "NOCALL", 7, "K7ABC", "12", "swapped text");
        for (i = 0; i < sizeof evil; ++i) ((volatile uint8_t *)&BOX->req)[i] = ((uint8_t *)&evil)[i];
        BOX->crc = aprs_message_crc(&evil);           /* consistent CRC, same id/state */
    }
    beacon_run_host_busy = 0;
    for (i = 0; i < 5000; ++i) step(t++);
    assert(!beacon_run_requests && MST->sent == 0);   /* nothing transmits: good */
    assert(!MST->active && !(r->flags & (BEACON_MESSAGE | BEACON_PENDING)));
    assert(BOX->state == LINK_BOX_FAILED && BOX->result == LINK_MSG_INVALID);
    offer(make(LINK_MSG_TEXT, "NOCALL", 7, "W7XYZ", "13", "legit")); step(t++);
    assert(BOX->state == LINK_BOX_ACCEPTED);
    beacon_run_host_busy = 1;
    step(t + LINK_MSG_AUTH_MS);
    assert(!MST->active && !MST->authorized && !(r->flags & BEACON_MESSAGE));
    assert(BOX->state == LINK_BOX_FAILED && BOX->result == LINK_MSG_CANCELLED);

    /* A new OFFERED transition cannot replace the queue by reusing its ID. */
    fresh(); t = 10; authorize(t++); beacon_run_host_busy = 1;
    offer(hello); step(t++);
    assert(BOX->state == LINK_BOX_ACCEPTED);
    offer_id(hello, BOX->req_id); step(t++);
    assert(BOX->state == LINK_BOX_REJECTED && BOX->result == LINK_MSG_BUSY);
    assert(!MST->active && !(r->flags & BEACON_MESSAGE) && !beacon_run_requests);

    /* T5: stale mailbox across a restart. A runner reset (as integrated_reset
     * produces) drops authorization and in-flight state; the leftover ACCEPTED
     * box is never transmitted, never rewritten, and a replayed offer of it is
     * refused until the owner authorizes again. */
    fresh(); t = 10; authorize(t++); beacon_run_host_busy = 1;
    offer(hello); step(t++);
    assert(BOX->state == LINK_BOX_ACCEPTED);
    r->magic = 0;                                     /* warm restart: state cleared */
    step(t++);
    assert(!MST->authorized && !MST->active);
    beacon_run_host_busy = 0;
    for (i = 0; i < 5000; ++i) step(t++);
    assert(!beacon_run_requests && BOX->state == LINK_BOX_ACCEPTED); /* untouched */
    BOX->state = LINK_BOX_OFFERED; step(t++);         /* replay after restart */
    assert(BOX->state == LINK_BOX_REJECTED && BOX->result == LINK_MSG_UNAUTHORIZED);

    /* T6: the duplicate ring holds LINK_MSG_DUPS entries. Within the window
     * the remembered hashes are refused; the oldest is evicted by newer
     * traffic (bounded memory wins over unlimited replay history). */
    {
        struct link_msg_state s;
        aprs_message_gate_reset(&s, 100);
        for (i = 0; i < LINK_MSG_DUPS + 1u; ++i)
            aprs_message_remember(&s, 0x1000u + i, 100 + i);
        for (i = 1; i < LINK_MSG_DUPS + 1u; ++i)
            assert(aprs_message_admit(&s, 0x1000u + i, 200) == LINK_MSG_DUPLICATE);
        assert(aprs_message_admit(&s, 0x1000u, 200) == LINK_MSG_OK);   /* evicted */
        assert(aprs_message_admit(&s, 0x1001u, 101 + LINK_MSG_DUP_MS) == LINK_MSG_OK); /* aged out */
        aprs_message_gate_reset(&s, 300);
        assert(aprs_message_admit(&s, 0x1001u, 300) == LINK_MSG_OK);   /* restart clears */
    }

    puts("message lifecycle: sent-box replay, stale-id replay, owner-change cancel, "
         "mutation rejection, expiry, same-ID replacement, restart staleness, "
         "dup-ring eviction passed");
    return 0;
}
