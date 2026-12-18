/* Host tests: phone APRS message validation, identity, frame build (decoded back
 * from the NRZI symbols), and the duplicate / retry / rate gate. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "aprs_message.h"

/* Explicit synthetic station: NOCALL > AP5100 via WIDE1-1, empty comment. */
static struct aprs_config station(void)
{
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
    return c;
}

static struct link_msg_req req(unsigned kind, const char *call, unsigned ssid, const char *to,
                               const char *id, const char *text)
{
    struct link_msg_req r;
    memset(&r, ' ', sizeof r);
    r.kind = (uint8_t)kind;
    r.src_ssid = (uint8_t)ssid;
    memcpy(r.src_call, call, strlen(call));
    memcpy(r.addressee, to, strlen(to));
    r.msgid_len = (uint8_t)strlen(id);
    memset(r.msgid, 0, sizeof r.msgid);
    memcpy(r.msgid, id, r.msgid_len);
    r.text_len = (uint8_t)strlen(text);
    memset(r.text, 0, sizeof r.text);
    memcpy(r.text, text, r.text_len);
    return r;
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

static void addr(const uint8_t *f, char *s)
{
    unsigned i, n = 0, ssid = (f[6] >> 1) & 15;
    for (i = 0; i < 6; ++i) if ((f[i] >> 1) != ' ') s[n++] = (char)(f[i] >> 1);
    if (ssid) n += (unsigned)sprintf(s + n, "-%u", ssid);
    s[n] = 0;
}

static void frame_is(const struct link_msg_req *r, const char *src, const char *info)
{
    struct aprs_config c = station();
    struct aprs_packet p;
    uint8_t f[APRS_FRAME_MAX];
    char s[16];
    unsigned n, il = (unsigned)strlen(info);
    assert(aprs_message_build(r, &c, &p) && p.verdict == APRS_ALLOWED);
    n = decode(&p, f);
    assert(n == (unsigned)p.frame_len - 2u && !memcmp(f, p.frame, n));
    addr(f, s); assert(!strcmp(s, "AP5100"));
    addr(f + 7, s); assert(!strcmp(s, src));
    addr(f + 14, s); assert(!strcmp(s, "WIDE1-1")); /* the station's path (one hop) */
    assert(!(f[13] & 1) && (f[20] & 1));             /* end of address field */
    assert(f[21] == 0x03 && f[22] == 0xf0);
    assert(n == 23u + il && !memcmp(f + 23, info, il));
}

static unsigned v(struct link_msg_req r)
{
    struct aprs_config c = station();
    struct aprs_call src;
    return aprs_message_validate(&r, &c.source, &src);
}

int main(void)
{
    struct link_msg_req ok = req(LINK_MSG_TEXT, "NOCALL", 7, "W7XYZ", "12", "hello from the truck");
    struct link_msg_state g;
    uint32_t h, t;
    unsigned i;
    char longtext[LINK_MSG_TEXT_MAX + 2];

    /* --- frames ---------------------------------------------------------------- */
    frame_is(&ok, "NOCALL-7", ":W7XYZ    :hello from the truck{12");
    {
        struct link_msg_req a = req(LINK_MSG_ACK, "NOCALL", 7, "W7XYZ", "A7", "");
        frame_is(&a, "NOCALL-7", ":W7XYZ    :ackA7");
        struct link_msg_req u = req(LINK_MSG_TEXT, "NOCALL", 0, "KB7UVC-10", "", "unnumbered");
        frame_is(&u, "NOCALL", ":KB7UVC-10:unnumbered");
    }
    memset(longtext, 'x', LINK_MSG_TEXT_MAX); longtext[LINK_MSG_TEXT_MAX] = 0;
    {
        struct link_msg_req big = req(LINK_MSG_TEXT, "NOCALL", 15, "ANSRVR", "ABCDE", longtext);
        struct aprs_config c = station();
        struct aprs_packet p;
        assert(aprs_message_build(&big, &c, &p));
        assert(p.frame_len <= APRS_FRAME_MAX && p.symbol_count <= APRS_SYMBOL_MAX);
    }

    /* --- rejection paths ------------------------------------------------------- */
    assert(v(ok) == LINK_MSG_OK);
    assert(v(req(LINK_MSG_TEXT, "K7ABC", 7, "W7XYZ", "1", "spoof")) == LINK_MSG_IDENTITY);
    assert(v(req(LINK_MSG_TEXT, "NOCAL", 7, "W7XYZ", "1", "prefix")) == LINK_MSG_IDENTITY);
    assert(v(req(LINK_MSG_TEXT, "NOCALX", 7, "W7XYZ", "1", "wrong call")) == LINK_MSG_IDENTITY);
    assert(v(req(3, "NOCALL", 7, "W7XYZ", "1", "kind")) == LINK_MSG_INVALID);
    assert(v(req(LINK_MSG_TEXT, "NOCALL", 16, "W7XYZ", "1", "ssid")) == LINK_MSG_INVALID);
    assert(v(req(LINK_MSG_TEXT, "nocall", 7, "W7XYZ", "1", "lower")) == LINK_MSG_INVALID);
    assert(v(req(LINK_MSG_TEXT, "NOCALL", 7, "", "1", "no addressee")) == LINK_MSG_INVALID);
    assert(v(req(LINK_MSG_TEXT, "NOCALL", 7, "W7 XYZ", "1", "gap")) == LINK_MSG_INVALID);
    assert(v(req(LINK_MSG_TEXT, "NOCALL", 7, "w7xyz", "1", "lower addressee")) == LINK_MSG_INVALID);
    assert(v(req(LINK_MSG_TEXT, "NOCALL", 7, "BLN1", "", "bulletin")) == LINK_MSG_INVALID);
    assert(v(req(LINK_MSG_TEXT, "NOCALL", 7, "NWS-WARN", "", "nws")) == LINK_MSG_INVALID);
    assert(v(req(LINK_MSG_TEXT, "NOCALL", 7, "NOCALL-7", "1", "to myself")) == LINK_MSG_INVALID);
    assert(v(req(LINK_MSG_TEXT, "NOCALL", 7, "NOCALL-9", "1", "other ssid ok")) == LINK_MSG_OK);
    assert(v(req(LINK_MSG_TEXT, "NOCALL", 7, "W7XYZ", "1", "")) == LINK_MSG_INVALID);
    assert(v(req(LINK_MSG_TEXT, "NOCALL", 7, "W7XYZ", "1", "pipe|")) == LINK_MSG_INVALID);
    assert(v(req(LINK_MSG_TEXT, "NOCALL", 7, "W7XYZ", "1", "tilde~")) == LINK_MSG_INVALID);
    assert(v(req(LINK_MSG_TEXT, "NOCALL", 7, "W7XYZ", "1", "brace{x")) == LINK_MSG_INVALID);
    assert(v(req(LINK_MSG_TEXT, "NOCALL", 7, "W7XYZ", "1", "tab\there")) == LINK_MSG_INVALID);
    assert(v(req(LINK_MSG_TEXT, "NOCALL", 7, "W7XYZ", "1", "caf\xc3\xa9")) == LINK_MSG_INVALID);
    assert(v(req(LINK_MSG_TEXT, "NOCALL", 7, "W7XYZ", "1#", "id")) == LINK_MSG_INVALID);
    assert(v(req(LINK_MSG_TEXT, "NOCALL", 7, "W7XYZ", "123456", "id")) == LINK_MSG_INVALID);
    assert(v(req(LINK_MSG_ACK, "NOCALL", 7, "W7XYZ", "", "")) == LINK_MSG_INVALID);
    assert(v(req(LINK_MSG_ACK, "NOCALL", 7, "W7XYZ", "12", "x")) == LINK_MSG_INVALID);
    {
        struct link_msg_req r = ok;
        r.text_len = LINK_MSG_TEXT_MAX + 1;
        assert(v(r) == LINK_MSG_INVALID);
        r = ok; r.msgid_len = 9;
        assert(v(r) == LINK_MSG_INVALID);
    }

    /* --- hash: identity of the request, not of padding -------------------------- */
    {
        struct link_msg_req a = ok, b = ok;
        a.text[30] = 'Q'; /* beyond text_len */
        assert(aprs_message_hash(&a) == aprs_message_hash(&b));
        b.text[0] = 'H';
        assert(aprs_message_hash(&a) != aprs_message_hash(&b));
        b = ok; b.src_ssid = 8;
        assert(aprs_message_hash(&a) != aprs_message_hash(&b));
    }

    /* --- authorization ---------------------------------------------------------- */
    aprs_message_gate_reset(&g, 1000);
    assert(!aprs_message_authorized(&g, 1000));
    g.authorized = 1; g.auth_until_ms = 1000 + LINK_MSG_AUTH_MS;
    assert(aprs_message_authorized(&g, 1000 + LINK_MSG_AUTH_MS - 1));
    assert(!aprs_message_authorized(&g, 1000 + LINK_MSG_AUTH_MS));
    g.magic = 0;
    assert(!aprs_message_authorized(&g, 2000));

    /* --- duplicates vs legitimate retries, and rate -------------------------- */
    aprs_message_gate_reset(&g, 0);
    h = aprs_message_hash(&ok);
    t = 100000;
    assert(aprs_message_admit(&g, h, t) == LINK_MSG_OK);
    aprs_message_remember(&g, h, t);
    assert(aprs_message_admit(&g, h, t + 1000) == LINK_MSG_DUPLICATE);           /* replayed */
    assert(aprs_message_admit(&g, h, t + LINK_MSG_DUP_MS - 1) == LINK_MSG_DUPLICATE);
    assert(aprs_message_admit(&g, h, t + 30000) == LINK_MSG_OK);                  /* APRS retry */
    aprs_message_remember(&g, h, t + 30000);
    /* accepted but never transmitted: its retry must not be held as a duplicate */
    aprs_message_forget(&g, h);
    assert(g.tokens == LINK_MSG_TOKENS - 1u || g.tokens == LINK_MSG_TOKENS - 2u);
    aprs_message_gate_reset(&g, 0);
    for (i = 0; i < LINK_MSG_TOKENS; ++i) assert(aprs_message_admit(&g, 100u + i, 10) == LINK_MSG_OK);
    assert(aprs_message_admit(&g, 200, 11) == LINK_MSG_RATE);
    assert(aprs_message_admit(&g, 200, 10 + LINK_MSG_REFILL_MS - 1) == LINK_MSG_RATE);
    assert(aprs_message_admit(&g, 200, 10 + LINK_MSG_REFILL_MS) == LINK_MSG_OK);
    assert(aprs_message_admit(&g, 201, 10 + LINK_MSG_REFILL_MS) == LINK_MSG_RATE);
    /* the bucket never exceeds its burst, however long it idles */
    for (i = 0; i < LINK_MSG_TOKENS; ++i) assert(aprs_message_admit(&g, 300u + i, 10000000u) == LINK_MSG_OK);
    assert(aprs_message_admit(&g, 400, 10000000u) == LINK_MSG_RATE);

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
    puts("PASS: message validation, identity, frames, duplicates, retries, rate");
    return 0;
}
