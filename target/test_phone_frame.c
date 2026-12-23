/* Host tests: phone frame validation, identity, frame build (decoded back
 * from the NRZI symbols), and the duplicate / retry / rate gate. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "phone_frame.h"
#include "test_ui_frame.h"

/* Explicit synthetic station: TEST01 > AP5100 via WIDE1-1, empty comment. */
static struct aprs_config station(void)
{
    struct aprs_config c;
    aprs_config_default(&c);
    memcpy(c.source.call, "TEST01", 7);
    return c;
}

/* Independent receiver: NRZI decode, find flags, de-stuff, check FCS. */
static unsigned decode(const struct aprs_packet *p, uint8_t *out)
{
    unsigned i, level = 1, ones = 0, bits = 0, n = 0, in_frame = 0;
    uint8_t shift = 0, cur = 0;
    for (i = 0; i < p->symbol_count; ++i) {
        unsigned now = (p->packed[i >> 3] >> (i & 7)) & 1u;
        unsigned bit = now == level;
        level = now;
        shift = (uint8_t)((shift >> 1) | (bit << 7));
        if (shift == 0x7e) { /* flag */
            if (in_frame && n >= 18) break;
            in_frame = 1; n = 0; bits = 0; ones = 0; cur = 0;
            continue;
        }
        if (!in_frame) continue;
        if (bit) ++ones;
        else { if (ones == 5) { ones = 0; continue; } ones = 0; } /* stuffed zero */
        cur = (uint8_t)((cur >> 1) | (bit << 7));
        if (++bits == 8) { out[n++] = cur; bits = 0; }
    }
    /* The closing flag's first 7 bits never complete a byte, so n is exact. */
    assert(n >= 3);
    assert(aprs_crc16(out, n - 2) == (uint16_t)(out[n - 2] | (out[n - 1] << 8)));
    return n - 2;
}

static unsigned v(struct link_msg_req r)
{
    struct aprs_config c = station();
    return phone_frame_validate(&r, &c.source);
}
/* On the air exactly as the phone wrote it. */
static void sent_unchanged(struct link_msg_req r)
{
    struct aprs_config c = station();
    struct aprs_packet p;
    uint8_t f[APRS_FRAME_MAX];
    assert(phone_frame_build(&r, &c.source, &p) && p.verdict == APRS_ALLOWED);
    assert(p.symbol_count <= APRS_SYMBOL_MAX);
    assert(decode(&p, f) == r.len && !memcmp(f, r.frame, r.len));
}

int main(void)
{
    struct link_msg_req ok = ui_frame("TEST01", 7, ":W7XYZ    :hello from the truck{12"), r;
    struct link_msg_state g;
    uint32_t h, t;
    unsigned i;
    char full[LINK_FRAME_MAX + 1];

    /* --- anything an APRS app sends ----------------------------------------------- */
    sent_unchanged(ok);
    sent_unchanged(ui_frame("TEST01", 7, ":W7XYZ    :ackA7"));
    sent_unchanged(ui_frame("TEST01", 7, ":W7XYZ    :rej12"));
    sent_unchanged(ui_frame("TEST01", 7, ":BLN1     :bulletin"));
    sent_unchanged(ui_frame("TEST01", 0, "!4700.00N/12200.00W>088/036/A=000123 phone"));
    sent_unchanged(ui_frame("TEST01", 15, "=/5L!!<*e7>7P["));
    sent_unchanged(ui_frame("TEST01", 7, ">status caf\xc3\xa9"));
    sent_unchanged(ui_frame("TEST01", 7, "`(_fn\"Oj/\x1c\x7f"));          /* Mic-E bytes */
    memset(full, 'x', LINK_FRAME_MAX); full[LINK_FRAME_MAX] = 0;
    r = ui_frame("TEST01", 7, full);
    assert(r.len == LINK_FRAME_MAX);
    sent_unchanged(r);
    /* No path, and the longest one AX.25 has. */
    r = ok; r.frame[13] |= 1; memmove(r.frame + 14, r.frame + 21, 20); r.len = 34;
    sent_unchanged(r);
    memset(&r, 0, sizeof r);
    for (i = 0; i < 10; ++i) ui_addr(r.frame + 7 * i, i == 1 ? "TEST01" : "WIDE2", 1, i == 9);
    memcpy(r.frame + 70, "\x03\xf0>x", 4); r.len = 74;
    sent_unchanged(r);
    /* Too many stuffed bits for the symbol buffer: refused, never truncated. */
    memset(full, 0xff, LINK_FRAME_MAX);
    {
        struct aprs_config c = station();
        struct aprs_packet p;
        r = ui_frame("TEST01", 7, full);
        i = (unsigned)phone_frame_build(&r, &c.source, &p);
        assert(i ? p.symbol_count <= APRS_SYMBOL_MAX : p.verdict == APRS_PACKET_FULL && !p.frame_len);
    }

    /* --- refused ---------------------------------------------------------------- */
    assert(v(ok) == LINK_MSG_OK);
    assert(v(ui_frame("K7ABC", 7, ">spoof")) == LINK_MSG_IDENTITY);
    assert(v(ui_frame("TEST0", 7, ">prefix")) == LINK_MSG_IDENTITY);
    assert(v(ui_frame("NOCALL", 7, ">placeholder")) == LINK_MSG_IDENTITY);
    assert(v(ui_frame("test01", 7, ">lower")) == LINK_MSG_INVALID);
    assert(v(ui_frame("", 7, ">empty")) == LINK_MSG_INVALID);
    assert(v(ui_frame("TE T01", 7, ">gap")) == LINK_MSG_INVALID);
    assert(v(ui_frame("TEST01", 7, "")) == LINK_MSG_INVALID);
    assert(v(ui_frame("TEST01", 7, "}K7ABC>APRS,TCPIP*:!x")) == LINK_MSG_INVALID);
    r = ok; r.frame[20] |= 0x80; assert(v(r) == LINK_MSG_INVALID);  /* already digipeated */
    r = ok; r.frame[21] = 0x3f; assert(v(r) == LINK_MSG_INVALID);   /* SABM, not UI */
    r = ok; r.frame[22] = 0xcf; assert(v(r) == LINK_MSG_INVALID);   /* not PID F0 */
    r = ok; r.frame[20] &= 0xfe; assert(v(r) == LINK_MSG_INVALID);  /* address field never ends */
    r = ok; r.frame[6] |= 1; assert(v(r) == LINK_MSG_INVALID);      /* no source */
    r = ok; r.frame[8] |= 1; assert(v(r) == LINK_MSG_INVALID);      /* ends inside a call */
    r = ok; r.len = LINK_FRAME_MAX + 1; assert(v(r) == LINK_MSG_INVALID);
    for (i = 0; i < 24; ++i) { r = ok; r.len = (uint8_t)i; assert(v(r) == LINK_MSG_INVALID); }
    {
        struct aprs_config c;
        aprs_config_default(&c);
        r = ui_frame("NOCALL", 0, ">unset station");
        assert(phone_frame_validate(&r, &c.source) == LINK_MSG_IDENTITY);
    }
    r = ok; r.frame[13] ^= 2; assert(phone_frame_hash(&r) != phone_frame_hash(&ok));

    /* --- the switch ------------------------------------------------------------- */
    phone_frame_gate_reset(&g, 1000);
    assert(!phone_frame_authorized(&g));
    g.authorized = 1;
    assert(phone_frame_authorized(&g));
    g.magic = 0;
    assert(!phone_frame_authorized(&g));

    /* --- duplicates vs legitimate retries, and rate -------------------------- */
    phone_frame_gate_reset(&g, 0);
    h = phone_frame_hash(&ok);
    t = 100000;
    assert(phone_frame_admit(&g, h, t) == LINK_MSG_OK);
    phone_frame_remember(&g, h, t);
    assert(phone_frame_admit(&g, h, t + 1000) == LINK_MSG_DUPLICATE);           /* replayed */
    assert(phone_frame_admit(&g, h, t + LINK_MSG_DUP_MS - 1) == LINK_MSG_DUPLICATE);
    assert(phone_frame_admit(&g, h, t + 30000) == LINK_MSG_OK);                  /* APRS retry */
    phone_frame_remember(&g, h, t + 30000);
    /* accepted but never transmitted: its retry must not be held as a duplicate */
    phone_frame_forget(&g, h);
    assert(g.tokens == LINK_MSG_TOKENS - 1u || g.tokens == LINK_MSG_TOKENS - 2u);
    phone_frame_gate_reset(&g, 0);
    for (i = 0; i < LINK_MSG_TOKENS; ++i) assert(phone_frame_admit(&g, 100u + i, 10) == LINK_MSG_OK);
    assert(phone_frame_admit(&g, 200, 11) == LINK_MSG_RATE);
    assert(phone_frame_admit(&g, 200, 10 + LINK_MSG_REFILL_MS - 1) == LINK_MSG_RATE);
    assert(phone_frame_admit(&g, 200, 10 + LINK_MSG_REFILL_MS) == LINK_MSG_OK);
    assert(phone_frame_admit(&g, 201, 10 + LINK_MSG_REFILL_MS) == LINK_MSG_RATE);
    /* the bucket never exceeds its burst, however long it idles */
    for (i = 0; i < LINK_MSG_TOKENS; ++i) assert(phone_frame_admit(&g, 300u + i, 10000000u) == LINK_MSG_OK);
    assert(phone_frame_admit(&g, 400, 10000000u) == LINK_MSG_RATE);

    /* --- the position frame is unchanged by the shared tail ----------------------- */
    {
        struct aprs_input in;
        struct aprs_config c = station();
        struct aprs_packet p;
        memset(&in, 0, sizeof in);
        in.state = 3; in.mode = 3; in.age_slot = 0; in.age_hi = 0; in.age_lo = 1;
        in.record[0] = 12; in.record[1] = 0x87; in.record[2] = 0x00; in.record[3] = 'N';
        in.record[4] = 1; in.record[5] = 0x5b; in.record[6] = 0x9a; in.record[7] = 'E';
        assert(aprs_packet_build(&in, &c, &p));
        {
            uint8_t f[APRS_FRAME_MAX];
            unsigned n = decode(&p, f);
            assert(n == (unsigned)p.frame_len - 2u && !memcmp(f, p.frame, n) && f[23] == '!');
        }
    }
    puts("PASS: phone frames unchanged, validation, identity, duplicates, retries, rate");
    return 0;
}
