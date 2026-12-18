#include "aprs_message.h"

static int alnum(unsigned c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }

/* 1..max significant characters from `ok`, then only spaces. */
static unsigned padded(const char *f, unsigned n, unsigned max, int dash)
{
    unsigned i, len = 0;
    for (i = 0; i < n && f[i] != ' '; ++i) {
        unsigned c = (uint8_t)f[i];
        if (!(alnum(c) || (dash && c == '-'))) return 0;
        ++len;
    }
    for (; i < n; ++i) if (f[i] != ' ') return 0;
    return len <= max ? len : 0;
}

static int same(const char *a, const char *b, unsigned n)
{
    unsigned i;
    for (i = 0; i < n; ++i) if (a[i] != b[i]) return 0;
    return 1;
}

unsigned aprs_message_validate(const struct link_msg_req *r, const struct aprs_call *station,
                               struct aprs_call *source)
{
    unsigned i, call_len, addr_len, station_len = 0;
    char self[9];
    if (r->kind != LINK_MSG_TEXT && r->kind != LINK_MSG_ACK) return LINK_MSG_INVALID;
    call_len = padded(r->src_call, 6, 6, 0);
    if (!call_len || r->src_ssid > 15) return LINK_MSG_INVALID;
    /* Identity: only this station's licensee call may transmit; the phone may
     * use its own SSID so ACKs come back to the call it displays. */
    if (!aprs_call_configured(station)) return LINK_MSG_IDENTITY;
    while (station_len < 6 && station->call[station_len]) ++station_len;
    if (station_len != call_len || !same(r->src_call, station->call, call_len))
        return LINK_MSG_IDENTITY;
    addr_len = padded(r->addressee, 9, 9, 1);
    if (!addr_len || r->addressee[0] == '-' || r->addressee[addr_len - 1] == '-')
        return LINK_MSG_INVALID;
    /* Bulletins and announcements are broadcast, not addressed: refuse. */
    if (same(r->addressee, "BLN", 3) || same(r->addressee, "NWS", 3)) return LINK_MSG_INVALID;
    /* Never message ourselves (an RF echo of our own call would loop). */
    for (i = 0; i < call_len; ++i) self[i] = r->src_call[i];
    if (r->src_ssid) {
        self[i++] = '-';
        if (r->src_ssid >= 10) self[i++] = '1';
        self[i++] = (char)('0' + r->src_ssid % 10);
    }
    if (i == addr_len && same(self, r->addressee, i)) return LINK_MSG_INVALID;
    if (r->msgid_len > LINK_MSG_ID_MAX) return LINK_MSG_INVALID;
    for (i = 0; i < r->msgid_len; ++i)
        if (!alnum((uint8_t)r->msgid[i]) && !((uint8_t)r->msgid[i] >= 'a' && (uint8_t)r->msgid[i] <= 'z'))
            return LINK_MSG_INVALID;
    if (r->kind == LINK_MSG_ACK) {
        if (!r->msgid_len || r->text_len) return LINK_MSG_INVALID;
    } else {
        if (!r->text_len || r->text_len > LINK_MSG_TEXT_MAX) return LINK_MSG_INVALID;
        for (i = 0; i < r->text_len; ++i) {
            unsigned c = (uint8_t)r->text[i];
            /* APRS101: printable ASCII, never | ~ or { inside the text. */
            if (c < 0x20 || c > 0x7e || c == '|' || c == '~' || c == '{') return LINK_MSG_INVALID;
        }
    }
    for (i = 0; i < 6; ++i) source->call[i] = i < call_len ? r->src_call[i] : 0;
    source->call[6] = 0;
    source->ssid = r->src_ssid;
    return LINK_MSG_OK;
}

unsigned aprs_message_info(const struct link_msg_req *r, uint8_t *info)
{
    unsigned i, n = 0;
    info[n++] = ':';
    for (i = 0; i < 9; ++i) info[n++] = (uint8_t)r->addressee[i];
    info[n++] = ':';
    if (r->kind == LINK_MSG_ACK) {
        info[n++] = 'a'; info[n++] = 'c'; info[n++] = 'k';
        for (i = 0; i < r->msgid_len; ++i) info[n++] = (uint8_t)r->msgid[i];
    } else {
        for (i = 0; i < r->text_len; ++i) info[n++] = (uint8_t)r->text[i];
        if (r->msgid_len) {
            info[n++] = '{';
            for (i = 0; i < r->msgid_len; ++i) info[n++] = (uint8_t)r->msgid[i];
        }
    }
    return n;
}

int aprs_message_build(const struct link_msg_req *r, const struct aprs_config *station,
                       struct aprs_packet *out)
{
    struct aprs_call source;
    uint8_t info[APRS_MESSAGE_INFO_MAX];
    if (aprs_message_validate(r, &station->source, &source) != LINK_MSG_OK) {
        out->frame_len = 0; out->symbol_count = 0; out->verdict = APRS_BAD_CONFIG;
        return 0;
    }
    return aprs_info_frame_build(station, &source, info, aprs_message_info(r, info), out);
}

/* Only the significant bytes: padding beyond a length never changes identity. */
static void bytes(uint32_t *h, const void *p, unsigned n)
{
    const uint8_t *b = (const uint8_t *)p;
    unsigned i;
    for (i = 0; i < n; ++i) { *h ^= b[i]; *h *= 16777619u; }
}
uint32_t aprs_message_hash(const struct link_msg_req *r)
{
    uint32_t h = 2166136261u;
    unsigned ml = r->msgid_len <= LINK_MSG_ID_MAX ? r->msgid_len : LINK_MSG_ID_MAX;
    unsigned tl = r->text_len <= LINK_MSG_TEXT_MAX ? r->text_len : LINK_MSG_TEXT_MAX;
    bytes(&h, &r->kind, 1); bytes(&h, &r->src_ssid, 1);
    bytes(&h, r->src_call, 6); bytes(&h, r->addressee, 9);
    bytes(&h, &r->msgid_len, 1); bytes(&h, r->msgid, ml);
    bytes(&h, &r->text_len, 1); bytes(&h, r->text, tl);
    return h ? h : 1u;
}
uint16_t aprs_message_crc(const struct link_msg_req *r)
{
    return aprs_crc16((const uint8_t *)r, sizeof *r);
}

void aprs_message_gate_reset(struct link_msg_state *s, uint32_t now)
{
    uint8_t *p = (uint8_t *)s;
    unsigned i;
    for (i = 0; i < sizeof *s; ++i) p[i] = 0;
    s->tokens = LINK_MSG_TOKENS;
    s->refill_ms = now;
    s->magic = LINK_MSG_STATE_MAGIC;
}
int aprs_message_authorized(const struct link_msg_state *s, uint32_t now)
{
    return s->magic == LINK_MSG_STATE_MAGIC && s->authorized &&
        (int32_t)(s->auth_until_ms - now) > 0;
}
static void refill(struct link_msg_state *s, uint32_t now)
{
    while (s->tokens < LINK_MSG_TOKENS && (uint32_t)(now - s->refill_ms) >= LINK_MSG_REFILL_MS) {
        ++s->tokens;
        s->refill_ms += LINK_MSG_REFILL_MS;
    }
    if (s->tokens >= LINK_MSG_TOKENS) s->refill_ms = now;
}
unsigned aprs_message_admit(struct link_msg_state *s, uint32_t hash, uint32_t now)
{
    unsigned i;
    refill(s, now);
    /* Same request inside the window is a transport duplicate; APRS retries of the
     * same message come back after >= 30 s and are admitted as new transmissions. */
    for (i = 0; i < LINK_MSG_DUPS; ++i)
        if (s->dup_hash[i] == hash && (uint32_t)(now - s->dup_ms[i]) < LINK_MSG_DUP_MS)
            return LINK_MSG_DUPLICATE;
    if (!s->tokens) return LINK_MSG_RATE;
    --s->tokens;
    return LINK_MSG_OK;
}
void aprs_message_remember(struct link_msg_state *s, uint32_t hash, uint32_t now)
{
    unsigned i = s->dup_next % LINK_MSG_DUPS;
    s->dup_hash[i] = hash;
    s->dup_ms[i] = now;
    s->dup_next = (uint8_t)((i + 1u) % LINK_MSG_DUPS);
}
/* A request that was accepted but never transmitted must not block its retry. */
void aprs_message_forget(struct link_msg_state *s, uint32_t hash)
{
    unsigned i;
    for (i = 0; i < LINK_MSG_DUPS; ++i) if (s->dup_hash[i] == hash) s->dup_hash[i] = 0;
}
