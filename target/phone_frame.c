#include "phone_frame.h"

/* One shifted AX.25 callsign: 1-6 of A-Z 0-9, then only spaces. */
static int call_ok(const uint8_t *a)
{
    unsigned i, len = 0, ended = 0;
    for (i = 0; i < 6; ++i) {
        unsigned c = a[i] >> 1;
        if (a[i] & 1u) return 0;
        if (c == ' ') { ended = 1; continue; }
        if (ended || !((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return 0;
        ++len;
    }
    return len != 0;
}

unsigned phone_frame_validate(const struct link_msg_req *r, const struct aprs_call *station)
{
    const uint8_t *f = r->frame;
    unsigned i, n = 0, addresses = 0;
    if (r->len > LINK_FRAME_MAX) return LINK_MSG_INVALID;
    do {
        if (n + 7u > r->len || addresses == 10u || !call_ok(f + n)) return LINK_MSG_INVALID;
        /* A repeated-by bit means somebody else's traffic, not a new frame. */
        if (addresses >= 2u && (f[n + 6u] & 0x80u)) return LINK_MSG_INVALID;
        n += 7u;
        ++addresses;
    } while (!(f[n - 1u] & 1u));
    if (addresses < 2u || n + 2u >= r->len || f[n] != 0x03u || f[n + 1u] != 0xf0u) return LINK_MSG_INVALID;
    if (f[n + 2u] == '}') return LINK_MSG_INVALID;   /* third-party traffic is not ours to relay */
    if (!aprs_call_configured(station)) return LINK_MSG_IDENTITY;
    for (i = 0; i < 6; ++i) {
        unsigned c = (uint8_t)station->call[i];
        if ((unsigned)(f[7u + i] >> 1) != (c ? c : ' ')) return LINK_MSG_IDENTITY;
    }
    return LINK_MSG_OK;
}

int phone_frame_build(const struct link_msg_req *r, const struct aprs_call *station,
                      struct aprs_packet *out)
{
    if (phone_frame_validate(r, station) != LINK_MSG_OK) {
        out->frame_len = 0; out->symbol_count = 0; out->verdict = APRS_BAD_CONFIG;
        return 0;
    }
    return aprs_raw_frame_build(r->frame, r->len, out);
}

uint32_t phone_frame_hash(const struct link_msg_req *r)
{
    uint32_t h = 2166136261u;
    unsigned i, n = r->len <= LINK_FRAME_MAX ? r->len : LINK_FRAME_MAX;
    for (i = 0; i < n; ++i) { h ^= r->frame[i]; h *= 16777619u; }
    return h ? h : 1u;
}
uint16_t phone_frame_crc(const struct link_msg_req *r)
{
    return aprs_crc16((const uint8_t *)r, sizeof *r);
}

void phone_frame_gate_reset(struct link_msg_state *s, uint32_t now)
{
    uint8_t *p = (uint8_t *)s;
    unsigned i;
    for (i = 0; i < sizeof *s; ++i) p[i] = 0;
    s->tokens = LINK_MSG_TOKENS;
    s->refill_ms = now;
    s->magic = LINK_MSG_STATE_MAGIC;
}
int phone_frame_authorized(const struct link_msg_state *s)
{
    return s->magic == LINK_MSG_STATE_MAGIC && s->authorized;
}
static void refill(struct link_msg_state *s, uint32_t now)
{
    while (s->tokens < LINK_MSG_TOKENS && (uint32_t)(now - s->refill_ms) >= LINK_MSG_REFILL_MS) {
        ++s->tokens;
        s->refill_ms += LINK_MSG_REFILL_MS;
    }
    if (s->tokens >= LINK_MSG_TOKENS) s->refill_ms = now;
}
unsigned phone_frame_admit(struct link_msg_state *s, uint32_t hash, uint32_t now)
{
    unsigned i;
    refill(s, now);
    for (i = 0; i < LINK_MSG_DUPS; ++i)
        if (s->dup_hash[i] == hash && (uint32_t)(now - s->dup_ms[i]) < LINK_MSG_DUP_MS)
            return LINK_MSG_DUPLICATE;
    if (!s->tokens) return LINK_MSG_RATE;
    --s->tokens;
    return LINK_MSG_OK;
}
void phone_frame_remember(struct link_msg_state *s, uint32_t hash, uint32_t now)
{
    unsigned i = s->dup_next % LINK_MSG_DUPS;
    s->dup_hash[i] = hash;
    s->dup_ms[i] = now;
    s->dup_next = (uint8_t)((i + 1u) % LINK_MSG_DUPS);
}
/* A frame that was accepted but never transmitted must not block its retry. */
void phone_frame_forget(struct link_msg_state *s, uint32_t hash)
{
    unsigned i;
    for (i = 0; i < LINK_MSG_DUPS; ++i) if (s->dup_hash[i] == hash) s->dup_hash[i] = 0;
}
