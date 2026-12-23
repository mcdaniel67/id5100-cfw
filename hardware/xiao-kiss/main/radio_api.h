#pragma once
/* Radio control contract (notes/LINK.md "Radio API"). One text request, one
 * JSON reply, the same for the web page (/api/radio) and Bluetooth (KISS
 * command 06). Pure C, shared by web.c and the host test (test_radio_api.c).
 *
 *   status            both sides, main side, TX and APRS state, last result
 *   dial <a|b> <n>    turn that side's knob n clicks (-20..20; memories: +-1)
 *   main <a|b>        make that side MAIN (Home screen only)
 *   tune <a|b> <hz>   VFO to that frequency
 *   memory <a|b> <m>  memory 0-999, or a bank channel like A73
 *   mode <a|b> <vfo|memory>
 *   memories <n>      programmed memories from number n on, a page at a time;
 *   memories reload   read them from the radio again
 *
 * An action answers {"id":N}: it is on its way, not done. `status` reports the
 * outcome as last.id == N. MAIN enforces MENU > Modchip > Remote control. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "frames.h"
#include "remote_in.h"
#include "../../../target/radio_set.h"

#define RADIO_API_V 1
#define RADIO_REQ_MAX 24u
#define RADIO_REPLY_MAX 800u
#define RADIO_FRESH_MS 3000u /* STATE comes ~5 times a second while remote control is on */
#define RADIO_LIST_STALL_MS 1500u /* a list that stopped arriving is asked for again */
#define RADIO_SWAP_MAIN 0x20 /* Home touch code: make the other side MAIN */

/* The radio's programmed memories, in number order, as LINK_T_MEMORIES brings
 * them. Blocks are allocated as they fill and kept: all 1000 would take 24 KB,
 * half of the XIAO's free heap, so the host decides how far it may grow. */
#ifndef RADIO_BOOK_ROOM
#define RADIO_BOOK_ROOM() 1
#endif
enum { RADIO_BLOCK = 64 };
struct radio_book {
    uint8_t (*block[1000 / RADIO_BLOCK + 1])[RADIO_LIST_ENTRY];
    uint16_t count, next;      /* next: the first memory not covered yet; RADIO_LIST_END = all here */
    uint8_t asked, truncated;  /* truncated: no room for the rest */
    uint32_t at_ms;            /* last request or arrival */
};
struct radio_view {
    uint8_t s[LINK_STATE_LEN]; /* last STATE body */
    uint32_t at_ms, seen;
    uint8_t live;              /* cleared when MAIN reports the grant ended */
    struct radio_book *book;
};

static inline void radio_state(struct radio_view *v, const uint8_t *body, uint32_t now) {
    memcpy(v->s, body, LINK_STATE_LEN);
    v->at_ms = now;
    v->seen++;
    v->live = 1;
}
static inline int radio_live(const struct radio_view *v, uint32_t now) {
    return v->live && now - v->at_ms < RADIO_FRESH_MS;
}
static inline const uint8_t *radio_entry(const struct radio_book *k, unsigned i) {
    return k->block[i / RADIO_BLOCK][i % RADIO_BLOCK];
}
static inline void radio_memories(struct radio_book *k, const uint8_t *b, unsigned len, uint32_t now) {
    if (len < RADIO_LIST_HEAD || (len - RADIO_LIST_HEAD) % RADIO_LIST_ENTRY || !k->asked) return;
    unsigned from = b[0] << 8 | b[1], next = b[2] << 8 | b[3], n = (len - RADIO_LIST_HEAD) / RADIO_LIST_ENTRY;
    if (from != k->next || next <= from || k->count + n > 1000) return; /* a lost frame: asked again from the gap */
    for (unsigned i = 0; i < n; i++) {
        uint8_t (**block)[RADIO_LIST_ENTRY] = &k->block[k->count / RADIO_BLOCK];
        if (!*block && RADIO_BOOK_ROOM()) *block = malloc(RADIO_BLOCK * RADIO_LIST_ENTRY);
        if (!*block) { k->truncated = 1; k->next = RADIO_LIST_END; return; }
        memcpy((*block)[k->count++ % RADIO_BLOCK], b + RADIO_LIST_HEAD + i * RADIO_LIST_ENTRY, RADIO_LIST_ENTRY);
    }
    k->next = next;
    k->at_ms = now;
}
static inline const uint8_t *radio_side(const struct radio_view *v, unsigned side) {
    return v->s + LINK_STATE_SIDES + side * LINK_STATE_SIDE_LEN;
}
static inline int radio_vfo(const uint8_t *side) { return (side[4] & 0xd8u) == 0x08u; }
static inline int radio_memory(const uint8_t *side) { return !(side[4] & 0xd8u); }

/* Fixed-width radio text as a JSON string body: trimmed, printable ASCII only. */
static inline void radio_text(char *out, const uint8_t *in, unsigned len) {
    while (len && (in[len - 1] == ' ' || !in[len - 1])) len--;
    for (unsigned i = 0; i < len; i++) {
        uint8_t c = in[i];
        if (c == '"' || c == '\\') *out++ = '\\';
        *out++ = c >= 0x20 && c < 0x7f ? (char)c : '?';
    }
    *out = 0;
}
static inline unsigned radio_status(const struct radio_view *v, const struct rin *r, char *out,
                                    unsigned size, uint32_t now) {
    static const char *const results[] = {"applied", "remote_off", "busy", "refused"};
    int live = radio_live(v, now);
    unsigned n = (unsigned)snprintf(out, size, "{\"v\":%d,\"ok\":1,\"remote\":%d,\"last\":{\"id\":%u,\"result\":\"%s\"}",
        RADIO_API_V, live, r->last_id, r->last_id ? results[r->last_result & 3] : "none");
    if (live) {
        unsigned f = v->s[LINK_STATE_FLAGS];
        n += (unsigned)snprintf(out + n, size - n, ",\"age_ms\":%lu,\"main\":\"%c\",\"tx\":%d,"
            "\"aprs\":{\"on\":%d,\"side\":\"%c\",\"beacon\":%d}",
            (unsigned long)(now - v->at_ms), f & LINK_STATE_MAIN_B ? 'b' : 'a', !!(f & LINK_STATE_TX),
            !!(f & LINK_STATE_APRS), f & LINK_STATE_APRS_B ? 'b' : 'a', !!(f & LINK_STATE_ARMED));
        for (unsigned i = 0; i < 2; i++) {
            const uint8_t *s = radio_side(v, i);
            int memory = radio_memory(s);
            char name[33] = "", label[13] = "", channel[8] = "null";
            if (memory) snprintf(channel, sizeof channel, "%u", s[30] << 8 | s[31]);
            if (memory) { radio_text(name, s + 8, 16); radio_text(label, s + 24, 6); } /* stale in VFO */
            n += (unsigned)snprintf(out + n, size - n, ",\"%c\":{\"hz\":%lu,\"mode\":\"%s\",\"name\":\"%s\","
                "\"memory\":\"%s\",\"channel\":%s,\"busy\":%d,\"signal_raw\":%u}", 'a' + (int)i,
                (unsigned long)((uint32_t)s[0] << 24 | (uint32_t)s[1] << 16 | (uint32_t)s[2] << 8 | s[3]),
                radio_vfo(s) ? "vfo" : memory ? "memory" : "other", name, label, channel, s[5] & 1, s[6] << 8 | s[7]);
        }
    }
    return n + (unsigned)snprintf(out + n, size - n, "}");
}
static inline unsigned radio_error(char *out, unsigned size, const char *why) {
    return (unsigned)snprintf(out, size, "{\"v\":%d,\"ok\":0,\"error\":\"%s\"}", RADIO_API_V, why);
}
/* Is this one of ours? Another KISS program's command 06 gets no answer. */
static inline int radio_is_request(const uint8_t *b, unsigned len) {
    static const char *const words[] = {"status", "dial ", "main ", "tune ", "memory ", "mode ", "memories "};
    for (unsigned i = 0; i < sizeof words / sizeof *words; i++)
        if (len >= strlen(words[i]) && !memcmp(b, words[i], strlen(words[i]))) return 1;
    return 0;
}
static inline unsigned radio_list(struct radio_view *v, struct rin *r, const char *arg, char *out,
                                  unsigned size, uint32_t now) {
    struct radio_book *k = v->book;
    char *end;
    unsigned long from = 0;
    int reload = !strcmp(arg, "reload");
    if (!reload) {
        if (*arg < '0' || *arg > '9') return radio_error(out, size, "bad_request");
        from = strtoul(arg, &end, 10);
        if (*end || from > 999) return radio_error(out, size, "bad_request");
    }
    if (!radio_live(v, now)) return radio_error(out, size, "remote_off");
    if (reload) k->count = k->next = k->asked = k->truncated = 0;
    if (k->next != RADIO_LIST_END && (!k->asked || now - k->at_ms > RADIO_LIST_STALL_MS)) {
        rin_expire(r, now);
        if (r->state == RIN_EMPTY) {     /* else the next request for this page asks */
            rin_set(r, RADIO_SET_LIST, 0, k->next, now);
            k->asked = 1;
            k->at_ms = now;
        }
    }
    unsigned n = (unsigned)snprintf(out, size, "{\"v\":%u,\"ok\":1,\"memories\":[", RADIO_API_V), i, any = 0;
    for (i = 0; i < k->count; i++) {
        const uint8_t *e = radio_entry(k, i);
        unsigned number = e[0] << 8 | e[1];
        char name[33], label[8] = "";
        if (number < from) continue;
        if (size - n < 140) break;       /* the longest entry and the end */
        radio_text(name, e + 8, 16);
        if (e[2] < 26) snprintf(label, sizeof label, "%c%02u", 'A' + e[2], e[3]);
        n += (unsigned)snprintf(out + n, size - n, "%s{\"channel\":%u,\"memory\":\"%s\",\"hz\":%lu,\"name\":\"%s\"}",
            any++ ? "," : "", number, label, (unsigned long)((uint32_t)e[4] << 24 | (uint32_t)e[5] << 16 | (uint32_t)e[6] << 8 | e[7]), name);
    }
    /* Where to go on: the entry that did not fit, or what the radio has yet to send. */
    unsigned next = i < k->count ? (unsigned)(radio_entry(k, i)[0] << 8 | radio_entry(k, i)[1]) : k->next == RADIO_LIST_END ? 1000u :
                    k->next > from ? k->next : (unsigned)from;
    if (next == 1000u) return n + (unsigned)snprintf(out + n, size - n, "],\"next\":null%s}", k->truncated ? ",\"truncated\":1" : "");
    return n + (unsigned)snprintf(out + n, size - n, "],\"next\":%u}", next);
}
/* Handles one request (not NUL-terminated); returns the reply length. */
static inline unsigned radio_api(struct radio_view *v, struct rin *r, const uint8_t *b, unsigned len,
                                 char *out, unsigned size, uint32_t now) {
    char q[RADIO_REQ_MAX + 1];
    while (len && (b[len - 1] == '\n' || b[len - 1] == '\r')) len--;
    if (!len || len > RADIO_REQ_MAX || memchr(b, 0, len)) return radio_error(out, size, "bad_request");
    memcpy(q, b, len);
    q[len] = 0;
    if (!strcmp(q, "status")) return radio_status(v, r, out, size, now);
    if (!strncmp(q, "memories ", 9)) return radio_list(v, r, q + 9, out, size, now);
    /* "<verb> <a|b>" and, except for main, " <argument>" */
    char *arg = strchr(q, ' '), *end;
    if (!arg) return radio_error(out, size, "bad_request");
    *arg++ = 0;
    unsigned side = (unsigned)(*arg - 'a');
    int main_side = !strcmp(q, "main"), dial = !strcmp(q, "dial");
    if (side > 1 || arg[1] != (main_side ? 0 : ' ')) return radio_error(out, size, "bad_request");
    arg += main_side ? 1 : 2;
    long steps = 0;
    unsigned what = 0;
    uint32_t value = 0;
    if (dial) {
        steps = strtol(arg, &end, 10);
        if (end == arg || *end || !steps || steps < -LINK_DIAL_MAX || steps > LINK_DIAL_MAX)
            return radio_error(out, size, "bad_request");
    } else if (!strcmp(q, "mode")) {
        what = RADIO_SET_MODE;
        value = !strcmp(arg, "vfo") ? RADIO_MODE_VFO : RADIO_MODE_MEMORY;
        if (value && strcmp(arg, "memory")) return radio_error(out, size, "bad_request");
    } else if (!main_side) {
        int tune = !strcmp(q, "tune");
        if (!tune && strcmp(q, "memory")) return radio_error(out, size, "bad_request");
        what = tune ? RADIO_SET_HZ : RADIO_SET_MEMORY;
        if (!tune && ((*arg >= 'A' && *arg <= 'Z') || (*arg >= 'a' && *arg <= 'z'))) {
            what = RADIO_SET_BANK;
            value = (uint32_t)((*arg++ & 0x1f) - 1) << 8;
        }
        if (*arg < '0' || *arg > '9' || strlen(arg) > (tune ? 9u : what == RADIO_SET_BANK ? 2u : 3u))
            return radio_error(out, size, "bad_request");
        value += (uint32_t)strtoul(arg, &end, 10);
        if (*end) return radio_error(out, size, "bad_request");
    }
    if (!radio_live(v, now)) return radio_error(out, size, "remote_off");
    rin_expire(r, now);
    if (r->state != RIN_EMPTY) return radio_error(out, size, "busy"); /* one action at a time */
    uint16_t id;
    if (what) {
        unsigned f = v->s[LINK_STATE_FLAGS];
        if ((f & LINK_STATE_APRS) && side == ((f & LINK_STATE_APRS_B) ? 1u : 0u)) return radio_error(out, size, "aprs_side");
        id = rin_set(r, (uint8_t)what, (uint8_t)side, value, now);
    } else if (dial) {
        if (!radio_vfo(radio_side(v, side)) && steps != 1 && steps != -1)
            return radio_error(out, size, "one_step_only");
        id = rin_key_on(r, (uint8_t)(LINK_IN_DIAL | side), (uint8_t)(int8_t)steps, now);
    } else {
        uint8_t screen = v->s[LINK_STATE_SCREEN];
        if (screen != 3 && screen != 4) return radio_error(out, size, "not_home");
        if (side == (screen == 4)) return (unsigned)snprintf(out, size, "{\"v\":%d,\"ok\":1,\"id\":0}", RADIO_API_V);
        id = rin_key_on(r, screen, RADIO_SWAP_MAIN, now);
    }
    return (unsigned)snprintf(out, size, "{\"v\":%d,\"ok\":1,\"id\":%u}", RADIO_API_V, id);
}
