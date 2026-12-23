/* Phone APRS messaging through the integrated runner (COMPANION), with the
 * existing mocked RF: stock key/route predicates are host memory and the real
 * TGI3A packet ISR modulates the staged frame. No hardware is touched. */
#define INTEGRATED_BUILD
#define COMPANION
void aprs_run_step(void);
#define main legacy_fixture_tests
#include "test_beacon.c"
#undef main
uint8_t aprs_channel;
uint8_t aprs_owner;
void aprs_run_step(void) { aprs_run_step_at(0, 1, SERVICE_TX_ALLOWED); }
#include "service.c"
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
/* What the link2 module does: fields, CRC, then magic + OFFERED last. */
static void offer(struct link_msg_req q)
{
    unsigned i;
    BOX->magic = 0;
    for (i = 0; i < sizeof q; ++i) ((volatile uint8_t *)&BOX->req)[i] = ((uint8_t *)&q)[i];
    BOX->crc = aprs_message_crc(&q);
    BOX->req_id = next_id++;
    BOX->result = 0;
    BOX->state = LINK_BOX_OFFERED;
    BOX->magic = LINK_MSG_BOX_MAGIC;
}
static void step(uint32_t t) { aprs_run_step_at(t, 1, SERVICE_TX_ALLOWED); }
static void fresh(void)
{
    reset(); counters_clear(); measured_fix();
    beacon_run_host_hz = RUN_APRS_HZ; beacon_run_host_busy = 0;
    aprs_owner = 0; MMIO8(0x11d3b) = 0;
    memset((void *)&MMIO8(LINK_MSG_BOX_ADDR), 0, sizeof(struct link_msg_box));
    module_loaded(1);
    step(1);                                   /* runner reset: gate reset, unauthorized */
}
static void authorize(uint32_t t) { MMIO8(0x1c3f8) = 'M'; step(t); assert(MST->authorized); }
/* Run one accepted message from offer to RF and release; return the info field. */
static void transmit(uint32_t *t)
{
    unsigned i;
    for (i = 0; i < 2000 && r->phase == BEACON_PHASE_IDLE; ++i) step((*t)++);
    assert(r->phase == BEACON_PHASE_REQUEST && beacon_run_requests);
    assert(PACKET_SLOT->manual_policy == APRS_SLOT_MESSAGE);
    assert(!aprs_dynamic_ready());             /* the RAM-module API refuses message slots */
    become_keyed(); step((*t)++);
    become_routed(); step((*t)++);
    assert(r->phase == BEACON_PHASE_STREAM && !r->fault);
    for (i = 0; i < PACKET_SLOT->symbols * 16u + 2u; ++i) aprs_tgi3a_entry();
    step((*t)++);
    TX_PATH_STATE = 0; step((*t)++);
    assert(r->phase == BEACON_PHASE_IDLE);
    /* Stock closes the audio route after release; the mock must too, or the
     * next slot correctly sees a busy route (idle_ok) and waits. */
    MMIO8(0xe686) = 0; MMIO8(0xad09) = 0; MMIO8(0x8c030) = 0; MMIO8(0x1034b) = 0;
    MMIO8(0x880c4) = 0; MMIO8(0x10319) = 0x30; MMIO8(0x65c) = 0;
}
static int info_is(const char *src, const char *info)
{
    const uint8_t *f = (const uint8_t *)&MMIO8(APRS_SLOT_FRAME);
    unsigned n = PACKET_SLOT->frame_len - 2u, il = (unsigned)strlen(info), i;
    char s[8] = {0};
    const char *dash = strchr(src, '-');
    unsigned ssid = dash ? (unsigned)(dash[1] - '0') : 0;
    for (i = 0; i < 6 && (f[7 + i] >> 1) != ' '; ++i) s[i] = (char)(f[7 + i] >> 1);
    if (strcmp(s, "N7TST") || ((f[13] >> 1) & 15) != ssid) return 0;
    return n == 23u + il && !memcmp(f + 23, info, il);
}

int main(void)
{
    struct link_msg_req hello = make(LINK_MSG_TEXT, "N7TST", 7, "W7XYZ", "12", "hello from the truck");
    uint32_t t = 10, i;
    r = RUN_STATE_HOST;

    /* A changed SSID alone must not enable any transmit path. */
    fresh();
    aprs_config_default(&aprs_settings_state()->active.packet);
    aprs_settings_state()->active.packet.source.ssid = 7;
    MMIO8(0x1c3f8) = 'A'; step(t++);
    MMIO8(0x1c3f8) = 'N'; step(t++);
    MMIO8(0x1c3f8) = 'M'; step(t++);
    assert(!r->armed && !(r->flags & BEACON_MANUAL) && !MST->authorized);
    offer(hello); step(t++);
    assert(BOX->state == LINK_BOX_REJECTED && !beacon_run_requests);

    /* Off by default: an offer without local 'M' authorization never keys. */
    fresh();
    offer(hello); step(t++);
    assert(BOX->state == LINK_BOX_REJECTED && BOX->result == LINK_MSG_UNAUTHORIZED);
    for (i = 0; i < 3000; ++i) step(t++);
    assert(!beacon_run_requests && !r->armed);

    /* Authorized: accepted, waits on carrier like any slot, needs no GPS fix. */
    fresh(); t = 10; authorize(t++);
    MMIO8(0x13909) = 0; MMIO8(0x14d00) = 0;    /* no fix at all */
    beacon_run_host_busy = 1;
    offer(hello); step(t++);
    assert(BOX->state == LINK_BOX_ACCEPTED && (r->flags & BEACON_MESSAGE) && !r->armed);
    for (i = 0; i < 3000; ++i) step(t++);
    assert(!beacon_run_requests && r->reserved == WAIT_CHANNEL);
    beacon_run_host_busy = 0;
    transmit(&t);
    assert(info_is("N7TST-7", ":W7XYZ    :hello from the truck{12"));
    assert(BOX->state == LINK_BOX_SENT && BOX->result == LINK_MSG_OK && MST->sent == 1);
    assert(!(r->flags & BEACON_MESSAGE) && r->frames == 1);
    /* No auto-beacons: nothing else keys afterwards. */
    {
        unsigned before = beacon_run_requests;
        for (i = 0; i < 20000; ++i) step(t++);
        assert(beacon_run_requests == before && !r->armed);
    }

    /* Duplicate within 25 s refused; the APRS retry after 30 s goes out. */
    {
        uint32_t first = ((volatile struct beacon_status_timed *)r)->last_tx_ms;
        offer(hello); step(first + 10000);
        assert(BOX->state == LINK_BOX_REJECTED && BOX->result == LINK_MSG_DUPLICATE);
        t = first + 30000;
        offer(hello); step(t++);
        assert(BOX->state == LINK_BOX_ACCEPTED);
        transmit(&t);
        assert(BOX->state == LINK_BOX_SENT && MST->sent == 2);
    }

    /* ACK frames, and the minimum gap after our own transmission. */
    {
        struct link_msg_req ack = make(LINK_MSG_ACK, "N7TST", 7, "W7XYZ", "A7", "");
        uint32_t last = ((volatile struct beacon_status_timed *)r)->last_tx_ms;
        offer(ack); step(last + 1000);
        assert(BOX->state == LINK_BOX_REJECTED && BOX->result == LINK_MSG_RATE);
        t = last + MSG_MIN_GAP_MS;
        offer(ack); step(t++);
        assert(BOX->state == LINK_BOX_ACCEPTED);
        transmit(&t);
        assert(info_is("N7TST-7", ":W7XYZ    :ackA7") && BOX->state == LINK_BOX_SENT);
    }

    /* Rejection paths: identity, CRC, fields, busy. */
    fresh(); t = 10; authorize(t++);
    offer(make(LINK_MSG_TEXT, "K7ABC", 7, "W7XYZ", "1", "spoof")); step(t++);
    assert(BOX->state == LINK_BOX_REJECTED && BOX->result == LINK_MSG_IDENTITY);
    offer(make(LINK_MSG_TEXT, "N7TST", 7, "BLN1", "", "bulletin")); step(t++);
    assert(BOX->result == LINK_MSG_INVALID);
    offer(hello); BOX->req.text[0] = 'J'; step(t++);           /* CRC no longer matches */
    assert(BOX->state == LINK_BOX_REJECTED && BOX->result == LINK_MSG_INVALID);
    beacon_run_host_busy = 1;
    offer(hello); step(t++);
    assert(BOX->state == LINK_BOX_ACCEPTED);
    offer(make(LINK_MSG_TEXT, "N7TST", 7, "K7ABC", "3", "second")); step(t++);
    assert(BOX->state == LINK_BOX_REJECTED && BOX->result == LINK_MSG_BUSY);
    /* ...and the second offer replaced the mailbox: the queued one is cancelled. */
    step(t++);
    assert(MST->active == 0 && !(r->flags & BEACON_MESSAGE) && !beacon_run_requests);
    assert(!r->armed && r->phase == BEACON_PHASE_IDLE);

    /* Manual beacon pending: a message is busy, and 'N' is refused while a message is. */
    fresh(); t = 10; authorize(t++); beacon_run_host_busy = 1;
    MMIO8(0x1c3f8) = 'N'; step(t++);
    offer(hello); step(t++);
    assert(BOX->result == LINK_MSG_BUSY);
    MMIO8(0x1c3f8) = 'D'; step(t++);
    assert(!MST->authorized);                                     /* DISARM revokes */
    authorize(t++);
    offer(hello); step(t++);
    assert(BOX->state == LINK_BOX_ACCEPTED);
    MMIO8(0x1c3f8) = 'N'; step(t++);
    assert(!(r->flags & BEACON_MANUAL) && (r->flags & BEACON_MESSAGE));

    /* DISARM cancels a queued message; nothing keys. */
    MMIO8(0x1c3f8) = 'D'; step(t++);
    assert(BOX->state == LINK_BOX_FAILED && BOX->result == LINK_MSG_CANCELLED);
    assert(!(r->flags & (BEACON_MESSAGE | BEACON_PENDING)) && !beacon_run_requests);

    /* Module unloaded while queued: cancelled, and the box is not touched again. */
    fresh(); t = 10; authorize(t++); beacon_run_host_busy = 1;
    offer(hello); step(t++);
    assert(BOX->state == LINK_BOX_ACCEPTED);
    module_loaded(0); step(t++);
    assert(!MST->active && !(r->flags & BEACON_MESSAGE));
    assert(BOX->state == LINK_BOX_ACCEPTED);                      /* not written without a module */
    beacon_run_host_busy = 0;
    for (i = 0; i < 3000; ++i) step(t++);
    assert(!beacon_run_requests);

    /* A utility owns the window (no module loaded): an "offer" there is ignored. */
    fresh(); t = 10; authorize(t++); module_loaded(0);
    offer(hello); step(t++);
    assert(BOX->state == LINK_BOX_OFFERED && !MST->active);
    module_loaded(1);
    *(uint32_t *)&MMIO8(0x1c00c) = 0x1d000u; memcpy((void *)&MMIO8(0x1d000), "UTIL", 4);
    step(t++);
    assert(BOX->state == LINK_BOX_OFFERED);                       /* not a module header */

    /* Voice PTT during the frame: released, reported, never retried by us. */
    fresh(); t = 10; authorize(t++);
    offer(hello); step(t++);
    for (i = 0; i < 2000 && r->phase == BEACON_PHASE_IDLE; ++i) step(t++);
    become_keyed(); step(t++); become_routed(); step(t++);
    assert(r->phase == BEACON_PHASE_STREAM);
    MMIO8(0x11d3b) = 1; step(t++);
    assert(BOX->state == LINK_BOX_FAILED && BOX->result == LINK_MSG_INTERRUPTED);
    MMIO8(0x11d3b) = 0; TX_PATH_STATE = 0;
    {
        unsigned before = beacon_run_requests;
        for (i = 0; i < 20000; ++i) step(t++);
        assert(beacon_run_requests == before && r->phase == BEACON_PHASE_IDLE);
    }
    /* ...and the phone's retry of it is not treated as a duplicate. */
    offer(hello); step(t++);
    assert(BOX->state == LINK_BOX_ACCEPTED);

    /* A key timeout faults: message failed, authorization revoked. */
    fresh(); t = 10; authorize(t++);
    offer(hello); step(t++);
    for (i = 0; i < 2000 && r->phase == BEACON_PHASE_IDLE; ++i) step(t++);
    assert(r->phase == BEACON_PHASE_REQUEST);
    for (i = 0; i < RUN_KEY_TIMEOUT + 5u; ++i) step(t++);
    assert(r->phase == BEACON_PHASE_FAULT && r->fault == BEACON_FAULT_KEY);
    assert(BOX->state == LINK_BOX_FAILED && !MST->authorized);
    offer(hello); step(t++);
    assert(BOX->state == LINK_BOX_REJECTED && BOX->result == LINK_MSG_UNAUTHORIZED);

    /* Authorization expires after 30 minutes. */
    fresh(); t = 10; authorize(t);
    offer(hello); step(t + LINK_MSG_AUTH_MS);
    assert(BOX->state == LINK_BOX_REJECTED && BOX->result == LINK_MSG_UNAUTHORIZED && !MST->authorized);

    /* No APRS TX owner (APRS side not selected): 'M' is refused and offers are busy. */
    fresh(); t = 10; aprs_owner = APRS_NONE;
    MMIO8(0x1c3f8) = 'M'; step(t++);
    assert(!MST->authorized);

    puts("phone messages: off by default, local authorization, identity, CRC, busy, duplicate vs retry, "
         "min gap, no-GPS gating, carrier wait, module-API refusal, cancel/unload/utility, PTT, fault, "
         "expiry, no auto-beacons passed");
    return 0;
}
