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
 *   keys              the Home screen's soft-key bar as shown
 *   press <label>     press that key if it is on the bar; `press F` turns the page
 *   back              leave a pop-up or another screen without choosing
 *   power <a|b> <low|mid|high>
 *   duplex <a|b> <off|minus|plus>
 *   tone <a|b> <off|tone|tsql|dtcs>
 *   skip <a|b> <off|skip|pskip>     memory mode; the radio stores it
 *   scan <a|b> <on|off>
 *   monitor <a|b> <on|off>
 *   volume <a|b> <0-32>, squelch <a|b> <0-32>
 *   oper <a|b> <fm|fm-n|am|am-n>    AM on the air band only; DV is not offered
 *   tonevalue <a|b> <tone|tsql> <Hz>, tonevalue <a|b> dtcs <code>
 *   step <a|b> <kHz|auto>           VFO mode: 5 6.25 8.33 10 12.5 15 20 25 30 50, what the band allows
 *   settings <n>      stored menu settings from id n on, a page at a time
 *   settings reload   read them from the radio again
 *   set <id> <value>  change one; MAIN takes only those marked in settings.json, and the radio stores it
 *
 * An action answers {"id":N}: it is on its way, not done. `status` reports the
 * outcome as last.id == N. MAIN enforces MENU > Modchip > Remote control. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "frames.h"
#include "remote_in.h"
#include "../../../target/aprs_channel.h"
#include "../../../target/radio_set.h"

#define RADIO_API_V 1
#define RADIO_REQ_MAX 88u     /* "write" with a full name */
#define RADIO_REPLY_MAX 1200u
#define RADIO_FRESH_MS 3000u /* STATE comes ~5 times a second while remote control is on */
#define RADIO_LIST_STALL_MS 1500u /* a list that stopped arriving is asked for again */
/* The radio's own table orders (MAIN FFFB02E2, FFFAE1BA): 0.1 Hz, and octal codes as printed. */
static const uint16_t radio_ctcss[] = {
    670, 693, 719, 744, 770, 797, 825, 854, 885, 915, 948, 974, 1000, 1035, 1072, 1109, 1148,
    1188, 1230, 1273, 1318, 1365, 1413, 1462, 1514, 1567, 1598, 1622, 1655, 1679, 1713, 1738,
    1773, 1799, 1835, 1862, 1899, 1928, 1966, 1995, 2035, 2065, 2107, 2181, 2257, 2291, 2336,
    2418, 2503, 2541};
static const uint16_t radio_dtcs[] = {
    23, 25, 26, 31, 32, 36, 43, 47, 51, 53, 54, 65, 71, 72, 73, 74, 114, 115, 116, 122, 125, 131, 132, 134, 143,
    145, 152, 155, 156, 162, 165, 172, 174, 205, 212, 223, 225, 226, 243, 244, 245, 246, 251, 252, 255, 261, 263,
    265, 266, 271, 274, 306, 311, 315, 325, 331, 332, 343, 346, 351, 356, 364, 365, 371, 411, 412, 413, 423, 431,
    432, 445, 446, 452, 454, 455, 462, 464, 465, 466, 503, 506, 516, 523, 526, 532, 546, 565, 606, 612, 624, 627,
    631, 632, 654, 662, 664, 703, 712, 723, 731, 732, 734, 743, 754};
_Static_assert(sizeof radio_ctcss / 2 == 50 && sizeof radio_dtcs / 2 == 104, "stock table sizes");
/* Stock's step list (FFFACB54) without those it never offers. */
static const char *const radio_steps[15] = {"5", "6.25", "8.33", 0, "10", "12.5", "15", "20", "25", "30", "50", 0, 0, 0, "auto"};
#define RADIO_SWAP_MAIN 0x20 /* Home touch code: make the other side MAIN */
/* The soft-key bar in the mirrored display block (MAIN 0xE28): "F-n  " and five
 * 5-byte labels, slots 2-6. Home touch codes 0x12 (F) to 0x17, left to right. */
#define RADIO_FBAR 0x194u
#define RADIO_KEY_F 0x12u
#define RADIO_POPUP_BACK 0x77u /* touch class 1: the return arrow of a stock pop-up */
#define RADIO_KEY_MENU 0x01u   /* leaves entry screens, menus and our pages */
#define RADIO_KEY_SETTLE_MS 500u /* the bar in the mirror is not trusted sooner after a key */

/* The radio's programmed memories, in number order, as LINK_T_MEMORIES brings
 * them. Blocks are allocated as they fill and kept: all 1000 take 24 KB. The
 * host says where from; NULL ends the list there. */
#ifndef RADIO_BOOK_ALLOC
#define RADIO_BOOK_ALLOC(n) malloc(n)
#endif
enum { RADIO_BLOCK = 64 };
struct radio_book {
    uint8_t (*block[1000 / RADIO_BLOCK + 1])[RADIO_LIST_ENTRY];
    uint16_t count, next;      /* next: the first memory not covered yet; RADIO_LIST_END = all here */
    uint8_t asked, truncated;  /* truncated: no room for the rest */
    uint32_t at_ms;            /* last request or arrival */
};
struct radio_view {
    uint8_t s[LINK_STATE4_LEN]; /* last STATE body; older versions leave the rest zero */
    const uint8_t *block;       /* the mirrored display block once complete, else NULL */
    uint32_t key_ms;
    uint8_t keyed;
    uint32_t at_ms, seen;
    uint8_t live;              /* cleared when MAIN reports the grant ended */
    struct radio_book *book;
    uint16_t setting[RADIO_SETTINGS], setting_next; /* next: the first id not here yet */
    uint8_t setting_asked;
    uint32_t setting_ms;       /* last request or arrival */
    uint8_t rec[RADIO_RECORD_LEN], rec_state;   /* one memory whole: 0 none, 1 asked for, 2 here */
    uint16_t rec_n, rec_id;
    uint32_t rec_ms;
    struct {                   /* storing or clearing a memory: a run of SET requests, the last one does it */
        uint32_t value[RADIO_EDIT_CLEAR + 1], at_ms;
        uint8_t on, step, last, tries, state;   /* state: RADIO_JOB_* once one has run */
        uint16_t n, id;
    } job;
};
enum { RADIO_JOB_NONE, RADIO_JOB_WORKING, RADIO_JOB_APPLIED, RADIO_JOB_REFUSED, RADIO_JOB_BUSY, RADIO_JOB_NO_ANSWER, RADIO_JOB_REMOTE_OFF,
       RADIO_JOB_UNVERIFIED /* the memory may have been written, and is not known to be what was asked */ };
#define RADIO_RECORD_FRESH_MS 600000u /* how long a read memory may be edited; the radio checks it again */

static inline void radio_state(struct radio_view *v, const uint8_t *body, uint32_t now) {
    unsigned n = body[1] == LINK_STATE_V4 ? LINK_STATE4_LEN : body[1] == LINK_STATE_V3 ? LINK_STATE3_LEN : LINK_STATE_LEN;
    memset(v->s, 0, sizeof v->s);
    memcpy(v->s, body, n);
    v->at_ms = now;
    v->seen++;
    v->live = 1;
}
static inline int radio_aprs(const struct radio_view *v, unsigned side) { /* APRS runs on that side */
    unsigned f = v->s[LINK_STATE_FLAGS];
    return (f & LINK_STATE_APRS) && side == ((f & LINK_STATE_APRS_B) ? 1u : 0u);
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
        if (!*block) *block = RADIO_BOOK_ALLOC(RADIO_BLOCK * RADIO_LIST_ENTRY);
        if (!*block) { k->truncated = 1; k->next = RADIO_LIST_END; return; }
        memcpy((*block)[k->count++ % RADIO_BLOCK], b + RADIO_LIST_HEAD + i * RADIO_LIST_ENTRY, RADIO_LIST_ENTRY);
    }
    k->next = next;
    k->at_ms = now;
}
static inline void radio_settings(struct radio_view *v, const uint8_t *b, unsigned len, uint32_t now) {
    if (len < RADIO_LIST_HEAD || len % 2 || !v->setting_asked) return;
    unsigned from = b[0] << 8 | b[1], next = b[2] << 8 | b[3], n = (len - RADIO_LIST_HEAD) / 2;
    if (from != v->setting_next || !n || from + n > RADIO_SETTINGS) return; /* a lost frame: asked again from the gap */
    if (next != (from + n == RADIO_SETTINGS ? (unsigned)RADIO_LIST_END : from + n)) return;
    for (unsigned i = 0; i < n; i++) v->setting[from + i] = (uint16_t)(b[4 + 2 * i] << 8 | b[5 + 2 * i]);
    v->setting_next = (uint16_t)(from + n);
    v->setting_ms = now;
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
static inline int radio_v3(const struct radio_view *v) { return v->s[1] >= LINK_STATE_V3; }
static inline int radio_home(const struct radio_view *v) {
    uint8_t screen = v->s[LINK_STATE_SCREEN];
    return (screen == 3 || screen == 4) && !(radio_v3(v) && v->s[LINK_STATE_OVERLAY]);
}
/* Slot 1 is the page name "F-n", slots 2-6 the keys; out holds 11 bytes. */
static inline void radio_label(const struct radio_view *v, unsigned slot, char out[11]) {
    radio_text(out, v->block + RADIO_FBAR + 5 * (slot - 1), 5);
}
/* NULL for a key that may be pressed from outside, else why not. Only what is
 * listed here can be: nothing that transmits or writes a memory. */
static inline const char *radio_key_blocked(const char *label) {
    static const char *const allowed[] = {"V/M", "CALL", "SCAN", "MONI", "SKIP", "LOW",
                                          "GPS", "DUP", "TONE", "REC", "SCOPE", "APRS"};
    for (unsigned i = 0; i < sizeof allowed / sizeof *allowed; i++)
        if (!strcmp(label, allowed[i])) return 0;
    if (!strcmp(label, "MW")) return "writes_memory";
    return !strcmp(label, "DTMF") || !strcmp(label, "VOICE") || !strcmp(label, "T-CALL") ? "tx" : "blocked";
}
/* May a tap the head renderer decoded go to the radio? MAIN checks again. */
static inline int radio_touch_allowed(const struct radio_view *v, uint8_t cls, uint8_t code) {
    char label[11];
    if (cls < 1 || cls > 4 || code <= RADIO_KEY_F || code > RADIO_KEY_F + 5) return 1;
    if (!v->block) return 0;
    radio_label(v, code - RADIO_KEY_F + 1u, label);
    return !*label || !radio_key_blocked(label);
}
/* What STATE version 3 knows about a side (frames.h). */
static inline unsigned radio_side_extra(const struct radio_view *v, unsigned side, char *out, unsigned size) {
    static const char *const powers[] = {"low", "mid", "high"}, *const duplexes[] = {"off", "minus", "plus"};
    static const char *const skips[] = {"off", "skip", "pskip"};
    const uint8_t *s = radio_side(v, side);
    const uint8_t *x = v->s + LINK_STATE_LEN + side * LINK_STATE_EXT_SIDE_LEN; /* record bytes 4-14 */
    const uint8_t *l = v->s + LINK_STATE_LEVELS + side * LINK_STATE_LEVELS_SIDE_LEN;
    uint32_t hz = (uint32_t)s[0] << 24 | (uint32_t)s[1] << 16 | (uint32_t)s[2] << 8 | s[3];
    unsigned power = v->s[LINK_STATE_POWER + (hz >= 300000000u)], duplex = x[8] >> 2 & 3;
    unsigned n = 0;
#define ADD(...) n += (unsigned)snprintf(out + n, n < size ? size - n : 0, __VA_ARGS__)
    if (power < 3) ADD(",\"power\":\"%s\"", powers[power]);
    if (duplex < 3) ADD(",\"duplex\":\"%s\"", duplexes[duplex]);
    ADD(",\"offset_hz\":%lu", (unsigned long)((uint32_t)x[0] << 24 | (uint32_t)x[1] << 16 | (uint32_t)x[2] << 8 | x[3]));
    unsigned type = x[10] & 15, tone = type == 0 ? 0 : type == 1 ? 1 : type <= 3 ? 2 : type <= 5 ? 3 : 4;
    if (x[5] <= 1 && tone < 4) { /* FM and FM-N; the combined modes are not named */
        static const char *const tones[] = {"off", "tone", "tsql", "dtcs"};
        unsigned index = tone == 1 ? x[9] >> 2 : (unsigned)(x[9] & 3) << 4 | x[10] >> 4;
        ADD(",\"tone\":\"%s\"", tones[tone]);
        if ((tone == 1 || tone == 2) && index < 50)
            ADD(",\"tone_hz\":%u.%u", radio_ctcss[index] / 10, radio_ctcss[index] % 10);
        if (tone == 3 && v->s[1] >= LINK_STATE_V4 && l[0] < 104) ADD(",\"dtcs\":\"%03u\"", radio_dtcs[l[0]]);
    }
    if (radio_memory(s) && x[12] < 3) ADD(",\"skip\":\"%s\"", skips[x[12]]);
    if (radio_vfo(s) && x[6] < 15 && radio_steps[x[6]]) ADD(",\"step\":\"%s\"", radio_steps[x[6]]);
    ADD(",\"monitor\":%d", !!x[11]);
    static const char *const opers[] = {"fm", "fm-n", "other", "am", "am-n", "dv"};
    if (v->s[1] >= LINK_STATE_V4) ADD(",\"oper\":\"%s\",\"volume\":%u,\"squelch\":%u", opers[x[5] < 6 ? x[5] : 2], l[1], l[2]);
#undef ADD
    return n;
}
static inline unsigned radio_status(const struct radio_view *v, const struct rin *r, char *out,
                                    unsigned size, uint32_t now) {
    const char *result;
    switch (r->last_result) {
    case LINK_IN_APPLIED: result = "applied"; break;
    case LINK_IN_UNAUTHORIZED: result = "remote_off"; break;
    case LINK_IN_BUSY: result = "busy"; break;
    case LINK_IN_REFUSED: result = "refused"; break;
    default: result = "unverified"; break;
    }
    int live = radio_live(v, now);
    unsigned n = (unsigned)snprintf(out, size, "{\"v\":%d,\"ok\":1,\"remote\":%d,\"last\":{\"id\":%u,\"result\":\"%s\"}",
        RADIO_API_V, live, r->last_id, r->last_id ? result : "none");
    if (live) {
        unsigned f = v->s[LINK_STATE_FLAGS];
        n += (unsigned)snprintf(out + n, size - n, ",\"age_ms\":%lu,\"main\":\"%c\",\"tx\":%d,"
            "\"aprs\":{\"on\":%d,\"side\":\"%c\",\"beacon\":%d}",
            (unsigned long)(now - v->at_ms), f & LINK_STATE_MAIN_B ? 'b' : 'a', !!(f & LINK_STATE_TX),
            !!(f & LINK_STATE_APRS), f & LINK_STATE_APRS_B ? 'b' : 'a', !!(f & LINK_STATE_ARMED));
        static const char *const scans[] = {"0", "\"a\"", "\"b\"", "1"}; /* 1: both sides */
        if (radio_v3(v)) n += (unsigned)snprintf(out + n, size - n, ",\"scan\":%s", scans[v->s[LINK_STATE_SCAN] & 3]);
        for (unsigned i = 0; i < 2; i++) {
            const uint8_t *s = radio_side(v, i);
            uint32_t hz = (uint32_t)s[0] << 24 | (uint32_t)s[1] << 16 | (uint32_t)s[2] << 8 | s[3];
            int aprs = radio_aprs(v, i), memory = !aprs && radio_memory(s); /* under APRS the memory is only where it started */
            char name[33] = "", label[13] = "", channel[8] = "null";
            if (memory) snprintf(channel, sizeof channel, "%u", s[30] << 8 | s[31]);
            if (memory) { radio_text(name, s + 8, 16); radio_text(label, s + 24, 6); } /* stale in VFO */
            for (unsigned c = 0; aprs && c < APRS_CHANNELS; c++)
                if (aprs_tuned(c, hz)) snprintf(name, sizeof name, "%s", aprs_profiles[c].name);
            n += (unsigned)snprintf(out + n, size - n, ",\"%c\":{\"hz\":%lu,\"mode\":\"%s\",\"name\":\"%s\","
                "\"memory\":\"%s\",\"channel\":%s,\"busy\":%d,\"signal_raw\":%u", 'a' + (int)i,
                (unsigned long)hz, aprs ? "aprs" : radio_vfo(s) ? "vfo" : memory ? "memory" : "other", name, label, channel, s[5] & 1, s[6] << 8 | s[7]);
            if (radio_v3(v)) n += radio_side_extra(v, i, out + n, size - n);
            n += (unsigned)snprintf(out + n, size - n, "}");
        }
    }
    if (v->job.state) {
        static const char *const states[] = {"", "working", "applied", "refused", "busy", "no_answer", "remote_off", "unverified"};
        n += (unsigned)snprintf(out + n, size - n, ",\"edit\":{\"channel\":%u,\"state\":\"%s\"}", v->job.n, states[v->job.state]);
    }
    return n + (unsigned)snprintf(out + n, size - n, "}");
}
static inline void radio_record(struct radio_view *v, const uint8_t *b, unsigned len, uint32_t now) {
    if (len != RADIO_RECORD_LEN || v->rec_state != 1 || (b[0] << 8 | b[1]) != v->rec_n) return;
    memcpy(v->rec, b, len);
    v->rec_state = 2;
    v->rec_ms = now;
}
/* What was read before a store or clear says nothing about the radio after it. */
static inline void radio_job_forget(struct radio_view *v) {
    v->rec_state = 0;
    if (v->book) v->book->count = v->book->next = v->book->asked = v->book->truncated = 0;
}
/* Runs whenever MAIN polls. One request at a time; busy is tried again, anything else ends it.
 * Busy at the last step means nothing was written yet. */
static inline void radio_job_step(struct radio_view *v, struct rin *r, uint32_t now) {
    if (!v->job.on) return;
    rin_expire(r, now);
    if (r->state != RIN_EMPTY) return;
    if (v->job.id) {
        const int last = v->job.step == v->job.last;
        if (r->last_id != v->job.id) {
            v->job.on = 0;
            v->job.state = RADIO_JOB_NO_ANSWER;
            if (last) radio_job_forget(v);
            return;
        }
        if (r->last_result == LINK_IN_BUSY) {
            if (now - v->job.at_ms < 150u) return;
            if (++v->job.tries > 20) { v->job.on = 0; v->job.state = RADIO_JOB_BUSY; return; }
        } else if (r->last_result != LINK_IN_APPLIED) {
            v->job.on = 0;
            /* An older MAIN also says refused when it wrote and then read back something else. */
            v->job.state = r->last_result == LINK_IN_UNAUTHORIZED ? RADIO_JOB_REMOTE_OFF :
                           r->last_result == LINK_IN_REFUSED && (!last || (v->s[LINK_STATE_FLAGS] & LINK_STATE_EDIT_SURE)) ?
                           RADIO_JOB_REFUSED : RADIO_JOB_UNVERIFIED;
            if (v->job.state == RADIO_JOB_UNVERIFIED) radio_job_forget(v);
            return;
        } else if (last) {
            v->job.on = 0;
            v->job.state = RADIO_JOB_APPLIED;
            radio_job_forget(v);
            return;
        } else {
            v->job.step = v->job.last == RADIO_EDIT_CLEAR ? RADIO_EDIT_CLEAR : (uint8_t)(v->job.step + 1);
            v->job.tries = 0;
        }
    }
    v->job.at_ms = now;
    v->job.id = rin_set(r, RADIO_SET_EDIT, v->job.step, v->job.value[v->job.step], now);
}
static inline void radio_put32(uint8_t *p, uint32_t x) { p[0] = (uint8_t)(x >> 24); p[1] = (uint8_t)(x >> 16); p[2] = (uint8_t)(x >> 8); p[3] = (uint8_t)x; }
static inline void radio_job_start(struct radio_view *v, unsigned last) {
    uint8_t all[4 + 4 * RADIO_EDIT_STEPS];
    radio_put32(all, v->rec_n);
    for (unsigned i = 1; i <= RADIO_EDIT_STEPS; i++) radio_put32(all + 4 * i, v->job.value[i]);
    v->job.value[RADIO_EDIT_BEGIN] = (uint32_t)v->rec_n << 16 | radio_crc(v->rec, RADIO_RECORD_LEN);
    v->job.value[last] = radio_crc(all, last == RADIO_EDIT_CLEAR ? 4 : sizeof all);
    v->job.n = v->rec_n;
    v->job.id = 0;
    v->job.step = v->job.tries = 0;
    v->job.last = (uint8_t)last;
    v->job.on = 1;
    v->job.state = RADIO_JOB_WORKING;
}
static inline unsigned radio_error(char *out, unsigned size, const char *why) {
    return (unsigned)snprintf(out, size, "{\"v\":%d,\"ok\":0,\"error\":\"%s\"}", RADIO_API_V, why);
}
/* Is this one of ours? Another KISS program's command 06 gets no answer. */
static inline int radio_is_request(const uint8_t *b, unsigned len) {
    static const char *const words[] = {"status", "dial ", "main ", "tune ", "memory ", "mode ", "memories ",
        "keys", "press ", "back", "power ", "duplex ", "tone ", "skip ", "scan ", "monitor ",
        "volume ", "squelch ", "oper ", "tonevalue ", "settings ", "step ", "set ", "channel ", "write ", "clear "};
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
/* Values by id; names and options are the client's business (settings.json). */
static inline unsigned radio_settings_page(struct radio_view *v, struct rin *r, const char *arg, char *out,
                                           unsigned size, uint32_t now) {
    char *end;
    unsigned long from = 0;
    int reload = !strcmp(arg, "reload");
    if (!reload) {
        if (*arg < '0' || *arg > '9') return radio_error(out, size, "bad_request");
        from = strtoul(arg, &end, 10);
        if (*end || from >= RADIO_SETTINGS) return radio_error(out, size, "bad_request");
    }
    if (!radio_live(v, now)) return radio_error(out, size, "remote_off");
    if (v->s[1] < LINK_STATE_V4) return radio_error(out, size, "old_firmware");
    if (reload) v->setting_next = v->setting_asked = 0;
    if (v->setting_next < RADIO_SETTINGS && (!v->setting_asked || now - v->setting_ms > RADIO_LIST_STALL_MS)) {
        rin_expire(r, now);
        if (r->state == RIN_EMPTY) {
            rin_set(r, RADIO_SET_SETTINGS, 0, v->setting_next, now);
            v->setting_asked = 1;
            v->setting_ms = now;
        }
    }
    unsigned n = (unsigned)snprintf(out, size, "{\"v\":%d,\"ok\":1,\"from\":%lu,\"settings\":[", RADIO_API_V, from), i = (unsigned)from;
    for (; i < v->setting_next && size - n > 24; i++)
        n += (unsigned)snprintf(out + n, size - n, "%s%u", i > from ? "," : "", v->setting[i]);
    if (i == RADIO_SETTINGS) return n + (unsigned)snprintf(out + n, size - n, "],\"next\":null}");
    return n + (unsigned)snprintf(out + n, size - n, "],\"next\":%u}", i);
}
static inline unsigned radio_set_setting(struct radio_view *v, struct rin *r, const char *arg, char *out,
                                         unsigned size, uint32_t now) {
    char *end = 0;
    unsigned long id = *arg >= '0' && *arg <= '9' ? strtoul(arg, &end, 10) : RADIO_SETTINGS, value;
    if (id >= RADIO_SETTINGS || *end++ != ' ' || *end < '0' || *end > '9') return radio_error(out, size, "bad_request");
    value = strtoul(end, &end, 10);
    if (*end || value > 255) return radio_error(out, size, "bad_request");
    if (!radio_live(v, now)) return radio_error(out, size, "remote_off");
    if (v->s[1] < LINK_STATE_V4) return radio_error(out, size, "old_firmware");
    rin_expire(r, now);
    if (r->state != RIN_EMPTY) return radio_error(out, size, "busy");
    return (unsigned)snprintf(out, size, "{\"v\":%d,\"ok\":1,\"id\":%u}", RADIO_API_V,
                              rin_set(r, RADIO_SET_SETTING, 0, (uint32_t)(id << 8 | value), now));
}
static inline unsigned radio_keys(const struct radio_view *v, char *out, unsigned size, uint32_t now) {
    if (!radio_live(v, now)) return radio_error(out, size, "remote_off");
    if (!radio_home(v)) return radio_error(out, size, "not_home");
    if (!v->block) return radio_error(out, size, "busy"); /* the screen is still arriving */
    char label[11];
    radio_label(v, 1, label);
    unsigned n = (unsigned)snprintf(out, size, "{\"v\":%d,\"ok\":1,\"page\":\"%s\",\"keys\":[", RADIO_API_V, label), any = 0;
    for (unsigned slot = 2; slot <= 6; slot++) {
        radio_label(v, slot, label);
        if (!*label) continue;
        const char *why = radio_key_blocked(label);
        n += (unsigned)snprintf(out + n, size - n, "%s{\"label\":\"%s\",\"slot\":%u,\"press\":%d%s%s%s}",
            any++ ? "," : "", label, slot, !why, why ? ",\"why\":\"" : "", why ? why : "", why ? "\"" : "");
    }
    return n + (unsigned)snprintf(out + n, size - n, "]}");
}
static inline unsigned radio_press(struct radio_view *v, struct rin *r, const char *want, char *out,
                                   unsigned size, uint32_t now) {
    int page_key = !strcmp(want, "F");
    if (!*want || strchr(want, ' ')) return radio_error(out, size, "bad_request");
    if (!page_key) {
        const char *why = radio_key_blocked(want);
        if (why) return radio_error(out, size, !strcmp(why, "tx") ? "tx_key" : why);
    }
    if (!radio_live(v, now)) return radio_error(out, size, "remote_off");
    if (!radio_home(v)) return radio_error(out, size, "not_home");
    if (!v->block || (v->s[LINK_STATE_FLAGS] & LINK_STATE_TX)) return radio_error(out, size, "busy");
    rin_expire(r, now);
    if (r->state != RIN_EMPTY || (v->keyed && now - v->key_ms < RADIO_KEY_SETTLE_MS))
        return radio_error(out, size, "busy");
    char label[11];
    unsigned slot = 2;
    if (page_key) {
        radio_label(v, 1, label);
        if (strncmp(label, "F-", 2)) return radio_error(out, size, "not_shown");
        slot = 1;
    } else {
        for (; slot <= 6; slot++) {
            radio_label(v, slot, label);
            if (!strcmp(label, want)) break;
        }
        if (slot > 6) return radio_error(out, size, "not_shown");
    }
    v->keyed = 1;
    v->key_ms = now;
    uint16_t id = rin_key_on(r, v->s[LINK_STATE_SCREEN], (uint8_t)(RADIO_KEY_F + slot - 1u), now);
    return (unsigned)snprintf(out, size, "{\"v\":%d,\"ok\":1,\"id\":%u}", RADIO_API_V, id);
}
static inline unsigned radio_back(struct radio_view *v, struct rin *r, char *out, unsigned size, uint32_t now) {
    if (!radio_live(v, now)) return radio_error(out, size, "remote_off");
    if (radio_home(v)) return (unsigned)snprintf(out, size, "{\"v\":%d,\"ok\":1,\"id\":0}", RADIO_API_V);
    rin_expire(r, now);
    if (r->state != RIN_EMPTY || (v->keyed && now - v->key_ms < RADIO_KEY_SETTLE_MS))
        return radio_error(out, size, "busy");
    v->keyed = 1;
    v->key_ms = now;
    int popup = radio_v3(v) && v->s[LINK_STATE_OVERLAY] == 1;
    uint16_t id = popup ? rin_key_on(r, 1, RADIO_POPUP_BACK, now) : rin_key_on(r, v->s[LINK_STATE_SCREEN], RADIO_KEY_MENU, now);
    return (unsigned)snprintf(out, size, "{\"v\":%d,\"ok\":1,\"id\":%u}", RADIO_API_V, id);
}
static const char *const radio_modes[] = {"fm", "fm-n", 0, "am", "am-n", "dv"};
/* "channel <n>": one memory whole. The first answer says pending; ask again for the rest. */
static inline unsigned radio_channel(struct radio_view *v, struct rin *r, const char *arg, char *out, unsigned size, uint32_t now) {
    char *end, name[33], place[8] = "";
    if (*arg < '0' || *arg > '9') return radio_error(out, size, "bad_request");
    unsigned long want = strtoul(arg, &end, 10);
    if (*end || want > 999) return radio_error(out, size, "bad_request");
    if (!radio_live(v, now)) return radio_error(out, size, "remote_off");
    if (v->rec_n != want || !v->rec_state || now - v->rec_ms > (v->rec_state == 1 ? 1500u : 2000u)) {
        rin_expire(r, now);
        if (r->state != RIN_EMPTY) return radio_error(out, size, "busy");
        v->rec_id = rin_set(r, RADIO_SET_RECORD, 0, want, now);
        v->rec_n = (uint16_t)want;
        v->rec_state = 1;
        v->rec_ms = now;
    }
    if (v->rec_state == 1) {
        if (r->last_id == v->rec_id && r->last_result == LINK_IN_REFUSED) { v->rec_state = 0; return radio_error(out, size, "old_firmware"); }
        if (r->last_id == v->rec_id && r->last_result == LINK_IN_BUSY) { v->rec_state = 0; return radio_error(out, size, "busy"); }
        return (unsigned)snprintf(out, size, "{\"v\":%d,\"ok\":1,\"channel\":%lu,\"pending\":1}", RADIO_API_V, want);
    }
    const uint8_t *b = v->rec, *p = b + RADIO_RECORD_RAW;
    if (b[2] < 26 && b[3] < 100) snprintf(place, sizeof place, "%c%02u", 'A' + b[2], b[3]);
    unsigned n = (unsigned)snprintf(out, size, "{\"v\":%d,\"ok\":1,\"channel\":%lu,\"etag\":\"%04x\",\"empty\":%d,\"memory\":\"%s\"",
        RADIO_API_V, want, radio_crc(b, RADIO_RECORD_LEN), b[4] & RADIO_RECORD_EMPTY, place);
    if (!(b[4] & RADIO_RECORD_EMPTY)) {
        static const char *const duplexes[] = {"off", "minus", "plus", "other"};
        static const uint16_t unit[] = {5000, 6250};
        unsigned kind = p[0] >> 5, okind = p[0] >> 2 & 7, tone = p[10] >> 4, t1 = p[5] >> 2, t2 = (p[5] & 3u) << 4 | p[6] >> 4, mode = p[6] & 15, c = tone == RADIO_REC_TSQL ? t2 : t1;
        uint32_t hz = (uint32_t)(p[0] & 3) << 16 | (uint32_t)p[1] << 8 | p[2], offset = (uint32_t)p[3] << 8 | p[4];
        hz = kind < 2 ? hz * unit[kind] : hz * 25000u / 3u;
        offset = okind < 2 ? offset * unit[okind] : offset * 25000u / 3u;
        radio_text(name, p + 11, 16);
        n += (unsigned)snprintf(out + n, size - n, ",\"hz\":%lu,\"name\":\"%s\",\"mode\":\"%s\",\"duplex\":\"%s\",\"offset_hz\":%lu,\"skip\":\"%s\",\"tone\":\"%s\"",
            (unsigned long)hz, name, mode < 6 && radio_modes[mode] ? radio_modes[mode] : "other", duplexes[p[10] >> 2 & 3], (unsigned long)offset,
            b[4] & RADIO_RECORD_PSKIP ? "pskip" : b[4] & RADIO_RECORD_SKIP ? "skip" : "off",
            !tone ? "off" : tone == RADIO_REC_TONE ? "tone" : tone == RADIO_REC_TSQL ? "tsql" : tone == RADIO_REC_DTCS ? "dtcs" : "other");
        if ((tone == RADIO_REC_TONE || tone == RADIO_REC_TSQL) && c < 50) n += (unsigned)snprintf(out + n, size - n, ",\"tone_hz\":%u.%u", radio_ctcss[c] / 10, radio_ctcss[c] % 10);
        if (tone == RADIO_REC_DTCS && p[7] < 104) n += (unsigned)snprintf(out + n, size - n, ",\"dtcs\":\"%03u\"", radio_dtcs[p[7]]);
    }
    return n + (unsigned)snprintf(out + n, size - n, "}");
}
static inline char *radio_word(char **at) { /* the next word, cut off in place */
    char *w = *at, *e = strchr(w, ' ');
    if (e) { *e = 0; *at = e + 1; } else *at = w + strlen(w);
    return w;
}
/* "clear <n> <etag>" and "write <n> <etag> <hz> <mode> <duplex> <offset hz> <tone> <tone value or -> <A00 or -> <skip> <name>".
 * The etag is the one "channel" gave: the radio stores nothing if the memory has changed since. */
static inline unsigned radio_write(struct radio_view *v, struct rin *r, char *q, int clear, char *out, unsigned size, uint32_t now) {
    char *end, *w = radio_word(&q);
    unsigned long n = strtoul(w, &end, 10);
    if (*w < '0' || *w > '9' || *end || n > 999) return radio_error(out, size, "bad_request");
    w = radio_word(&q);
    unsigned long etag = strtoul(w, &end, 16);
    if (strlen(w) != 4 || *end) return radio_error(out, size, "bad_request");
    if (!radio_live(v, now)) return radio_error(out, size, "remote_off");
    if (v->rec_state != 2 || v->rec_n != n || now - v->rec_ms > RADIO_RECORD_FRESH_MS || etag != radio_crc(v->rec, RADIO_RECORD_LEN))
        return radio_error(out, size, "changed");
    const uint8_t *p = v->rec + RADIO_RECORD_RAW;
    int blank = v->rec[4] & RADIO_RECORD_EMPTY;
    uint32_t *x = v->job.value;
    if (clear) {
        if (*q) return radio_error(out, size, "bad_request");
        if (blank) return radio_error(out, size, "refused");
    } else {
        static const char *const duplexes[] = {"off", "minus", "plus"}, *const skips_[] = {"off", "skip", "pskip"};
        char *hz = radio_word(&q), *mode = radio_word(&q), *duplex = radio_word(&q), *offset = radio_word(&q), *tone = radio_word(&q),
             *value = radio_word(&q), *place = radio_word(&q), *skip = radio_word(&q);
        unsigned m, d, s, t, i, c = blank ? 8 : p[5] >> 2, ts = blank ? 8 : (p[5] & 3u) << 4 | p[6] >> 4, dt = blank ? 0 : p[7], len = (unsigned)strlen(q);
        char text[8];
        x[RADIO_EDIT_HZ] = (uint32_t)strtoul(hz, &end, 10);
        if (*hz < '1' || *hz > '9' || *end || strlen(hz) != 9) return radio_error(out, size, "bad_request");
        x[RADIO_EDIT_OFFSET] = (uint32_t)strtoul(offset, &end, 10);
        if (*offset < '0' || *offset > '9' || *end || strlen(offset) > 8) return radio_error(out, size, "bad_request");
        for (m = 0; m < 6; m++) if (radio_modes[m] && !strcmp(mode, radio_modes[m])) break;
        for (d = 0; d < 3; d++) if (!strcmp(duplex, duplexes[d])) break;
        for (s = 0; s < 3; s++) if (!strcmp(skip, skips_[s])) break;
        if (m == 6 || d == 3 || s == 3 || (m == 5 && (blank || (p[6] & 15) != 5))) return radio_error(out, size, "bad_request");
        if (!strcmp(tone, "off")) t = 0;
        else if (!strcmp(tone, "other") && !blank) t = p[10] >> 4;     /* a cross tone this page cannot make: keep it */
        else if (!strcmp(tone, "dtcs")) {
            for (i = 0; i < 104; i++) { snprintf(text, sizeof text, "%03u", radio_dtcs[i]); if (!strcmp(text, value)) break; }
            if (i == 104) return radio_error(out, size, "bad_request");
            t = RADIO_REC_DTCS; dt = i;
        } else {
            for (i = 0; i < 50; i++) { snprintf(text, sizeof text, "%u.%u", radio_ctcss[i] / 10, radio_ctcss[i] % 10); if (!strcmp(text, value)) break; }
            if (i == 50 || (strcmp(tone, "tone") && strcmp(tone, "tsql"))) return radio_error(out, size, "bad_request");
            if (tone[1] == 'o') { t = RADIO_REC_TONE; c = i; } else { t = RADIO_REC_TSQL; ts = i; }
        }
        x[RADIO_EDIT_FIELDS] = (uint32_t)m << 28 | d << 26 | t << 22 | (c & 63u) << 16 | (ts & 63u) << 8 | (dt & 127u);
        if (!strcmp(place, "-")) x[RADIO_EDIT_PLACE] = s << 16 | 0xffffu;
        else if (strlen(place) == 3 && *place >= 'A' && *place <= 'Z' && place[1] >= '0' && place[1] <= '9' && place[2] >= '0' && place[2] <= '9')
            x[RADIO_EDIT_PLACE] = s << 16 | (unsigned)(*place - 'A') << 8 | (unsigned)((place[1] - '0') * 10 + place[2] - '0');
        else return radio_error(out, size, "bad_request");
        if (len > 16) return radio_error(out, size, "bad_request");
        for (i = 0; i < 16; i++) {
            uint8_t ch = i < len ? (uint8_t)q[i] : ' ';
            if (ch < 0x20 || ch > 0x7e) return radio_error(out, size, "bad_request");
            x[RADIO_EDIT_NAME + i / 4] = x[RADIO_EDIT_NAME + i / 4] << 8 | ch;
        }
    }
    rin_expire(r, now);
    if (r->state != RIN_EMPTY) return radio_error(out, size, "busy");
    radio_job_start(v, clear ? RADIO_EDIT_CLEAR : RADIO_EDIT_STORE);
    return (unsigned)snprintf(out, size, "{\"v\":%d,\"ok\":1,\"id\":0,\"edit\":%lu}", RADIO_API_V, n);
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
    if (!strcmp(q, "keys")) return radio_keys(v, out, size, now);
    if (v->job.on) return radio_error(out, size, "busy");   /* nothing between its steps */
    if (!strcmp(q, "back")) return radio_back(v, r, out, size, now);
    if (!strncmp(q, "press ", 6)) return radio_press(v, r, q + 6, out, size, now);
    if (!strncmp(q, "memories ", 9)) return radio_list(v, r, q + 9, out, size, now);
    if (!strncmp(q, "settings ", 9)) return radio_settings_page(v, r, q + 9, out, size, now);
    if (!strncmp(q, "channel ", 8)) return radio_channel(v, r, q + 8, out, size, now);
    if (!strncmp(q, "write ", 6)) return radio_write(v, r, q + 6, 0, out, size, now);
    if (!strncmp(q, "clear ", 6)) return radio_write(v, r, q + 6, 1, out, size, now);
    if (!strncmp(q, "set ", 4)) return radio_set_setting(v, r, q + 4, out, size, now);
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
    } else if (!strcmp(q, "volume") || !strcmp(q, "squelch")) {
        what = *q == 'v' ? RADIO_SET_VOLUME : RADIO_SET_SQUELCH;
        if (*arg < '0' || *arg > '9' || strlen(arg) > 2) return radio_error(out, size, "bad_request");
        value = (uint32_t)strtoul(arg, &end, 10);
        if (*end || value > RADIO_LEVEL_MAX) return radio_error(out, size, "bad_request");
    } else if (!strcmp(q, "oper")) {
        static const char *const words[] = {"fm", "fm-n", 0, "am", "am-n"};
        for (value = 0; value < 5; value++) if (words[value] && !strcmp(arg, words[value])) break;
        if (value == 5) return radio_error(out, size, "bad_request");
        what = RADIO_SET_OPER;
    } else if (!strcmp(q, "step")) {
        for (value = 0; value < 15; value++) if (radio_steps[value] && !strcmp(arg, radio_steps[value])) break;
        if (value == 15) return radio_error(out, size, "bad_request");
        what = RADIO_SET_STEP;
    } else if (!strcmp(q, "tonevalue")) {
        int dtcs = !strncmp(arg, "dtcs ", 5), tsql = !strncmp(arg, "tsql ", 5);
        if (!dtcs && !tsql && strncmp(arg, "tone ", 5)) return radio_error(out, size, "bad_request");
        const uint16_t *table = dtcs ? radio_dtcs : radio_ctcss;
        unsigned count = dtcs ? 104 : 50, i;
        char text[8];
        for (i = 0; i < count; i++) {
            if (dtcs) snprintf(text, sizeof text, "%03u", table[i]);
            else snprintf(text, sizeof text, "%u.%u", table[i] / 10, table[i] % 10);
            if (!strcmp(arg + 5, text)) break;
        }
        if (i == count) return radio_error(out, size, "bad_request");
        what = RADIO_SET_TONE_VALUE;
        value = (dtcs ? RADIO_TONE_DTCS : tsql ? RADIO_TONE_TSQL : RADIO_TONE_TONE) << 8 | i;
    } else if (!main_side && strcmp(q, "tune") && strcmp(q, "memory")) {
        /* The value is the word's place in its list (target/radio_set.h). */
        static const struct { const char *verb; uint8_t what; const char *words[4]; } sets[] = {
            {"power", RADIO_SET_POWER, {"low", "mid", "high"}}, {"duplex", RADIO_SET_DUPLEX, {"off", "minus", "plus"}},
            {"tone", RADIO_SET_TONE, {"off", "tone", "tsql", "dtcs"}}, {"skip", RADIO_SET_SKIP, {"off", "skip", "pskip"}},
            {"scan", RADIO_SET_SCAN, {"off", "on"}}, {"monitor", RADIO_SET_MONITOR, {"off", "on"}}};
        for (unsigned i = 0; i < sizeof sets / sizeof *sets; i++)
            if (!strcmp(q, sets[i].verb))
                for (value = 0; value < 4 && sets[i].words[value]; value++)
                    if (!strcmp(arg, sets[i].words[value])) { what = sets[i].what; break; }
        if (!what) return radio_error(out, size, "bad_request");
    } else if (!main_side) {
        int tune = !strcmp(q, "tune");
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
        if (radio_aprs(v, side) && what != RADIO_SET_POWER && what != RADIO_SET_VOLUME && what != RADIO_SET_SQUELCH) return radio_error(out, size, "aprs_side");
        id = rin_set(r, (uint8_t)what, (uint8_t)side, value, now);
    } else if (dial) {
        if (!radio_aprs(v, side) && !radio_vfo(radio_side(v, side)) && steps != 1 && steps != -1)
            return radio_error(out, size, "one_step_only");
        id = rin_key_on(r, (uint8_t)(LINK_IN_DIAL | side), (uint8_t)(int8_t)steps, now);
    } else {
        uint8_t screen = v->s[LINK_STATE_SCREEN];
        if (screen != 3 && screen != 4) return radio_error(out, size, "not_home");
        /* Go by the flag, as the status does: the screen number (3 A, 4 B) follows
         * it a moment later, and has caught up by the time a queued key goes out. */
        unsigned main_b = !!(v->s[LINK_STATE_FLAGS] & LINK_STATE_MAIN_B);
        if (side == main_b) return (unsigned)snprintf(out, size, "{\"v\":%d,\"ok\":1,\"id\":0}", RADIO_API_V);
        id = rin_key_on(r, (uint8_t)(3 + main_b), RADIO_SWAP_MAIN, now);
    }
    return (unsigned)snprintf(out, size, "{\"v\":%d,\"ok\":1,\"id\":%u}", RADIO_API_V, id);
}
