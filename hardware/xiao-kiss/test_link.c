/* Host test: target/modules/link0 against simulated SCI4 registers, decoded by
 * main/link_rx.h exactly as the XIAO does. cc -std=c11 ... test_link.c */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define MODULE_HOST_TEST
#include "../../target/modules/aprsrx/afsk.h"
static uint8_t registers[0x90000];
static uint32_t words[0x90000 / 4];
static struct afsk_frame fake_slots[AFSK_SLOTS];
#include "main/link_rx.h"
static struct parser parser;
static struct link_rx rx;
static unsigned ax_seen, last_ax_len;
static uint8_t last_ax[MAX_AX];
static unsigned commits_seen;
void host_tx(uint8_t b) {
    unsigned len = feed(&parser, b);
    if (!len)
        return;
    const uint8_t *ax;
    unsigned n;
    int ev = link_rx_body(&rx, parser.data, len, &ax, &n);
    if (ev == LINK_EV_AX25) {
        ax_seen++;
        last_ax_len = n;
        memcpy(last_ax, ax, n);
    } else if (ev == LINK_EV_COMMIT)
        commits_seen++;
}
#include "../../target/modules/link0/link0.c"
#include "host_dtc.h"

#define BLOCK (registers + 0xc94)
static void idle_sci(void) {
    words[0x80014 / 4] = 0xffff7f09; /* SCI4 module stopped, as at boot */
    registers[0x88264] = 0x84;       /* TDRE | TEND always (an instant UART) */
}
static void ticks(unsigned n) {
    while (n--)
        tick();
}
static void receiver(uint32_t wr) {
    words[0x1b700 / 4] = 0x41525831;
    registers[0x1b705] = 1;
    words[0x1b724 / 4] = 0x1eb7c;
    words[0x1b728 / 4] = wr;
}

int main(void) {
    srand(5100);
    idle_sci();
    ticks(20000);
    assert(!k.on && !k.runs && !rx.polls && !rx.stats_seen && (MSTP & STOP));
    link_mode = MIRROR;
    for (unsigned i = 0; i < LINK_BLOCK; i++)
        BLOCK[i] = (uint8_t)rand();

    /* 1. Cold start: the diff sweep plus refresh converge and publish everything. */
    ticks(40000);
    assert(rx.complete && commits_seen);
    assert(!memcmp(rx.published, BLOCK, LINK_BLOCK));
    assert(!rx.bad);

    /* 2. Sparse edits (S-meter, clock, a draw-list record) arrive in one commit. */
    unsigned before = commits_seen;
    BLOCK[0x10] ^= 0xff;
    BLOCK[0x200] = 0xc0; /* END and ESC must survive stuffing */
    BLOCK[0x201] = 0xdb;
    memset(BLOCK + 0x340, 0xa5, 0x100);
    ticks(3000);
    assert(commits_seen > before);
    assert(!memcmp(rx.published, BLOCK, LINK_BLOCK));

    /* 3. A XIAO that reboots (mirror lost) converges from refresh alone. */
    memset(&rx, 0, sizeof rx);
    memset(&parser, 0, sizeof parser);
    ticks(80000);
    assert(rx.complete && !memcmp(rx.published, BLOCK, LINK_BLOCK));

    /* 4. AX.25 frames take priority and arrive intact, typed. */
    receiver(0);
    ticks(2000); /* attach (after any frame in flight) skips old slots */
    struct afsk_frame *f = &fake_slots[0];
    f->seq = 0;
    f->len = 40;
    for (unsigned i = 0; i < 40; i++)
        f->data[i] = (uint8_t)(0x82 + i);
    receiver(1);
    unsigned ax_before = ax_seen;
    ticks(2000);
    assert(ax_seen == ax_before + 1 && last_ax_len == 40 && !memcmp(last_ax, f->data, 40));

    /* 5. Stats frames arrive and decode. */
    ticks(5000);
    assert(rx.stats_seen && link_be32(rx.stats.ax_sent) == 1);

    /* Only a current CRC-valid status response earns a receipt. */
    for (unsigned i = 0; i < 5000; ++i) {
        if (peer.pending && rx.waiting && !memcmp(rx.challenge, peer.seq, 4) &&
            k.passes - peer.last <= 100) break;
        tick();
    }
    assert(peer.pending && rx.waiting && !memcmp(rx.challenge, peer.seq, 4));
    uint8_t resp[20];
    unsigned count = link_reply(resp, &rx, 1);
    unsigned previous = rx.receipts;
    for (int trial = 0; trial < 3; trial++) {
        for (unsigned j = 0; j < count; j++) {
            R(0x88265) = resp[j] ^ (trial == 0 && j == 2);
            SSR = 0xc4;
            tick();
            SSR = 0x84;
            ticks(12);
        }
        assert(peer.accepted == (trial ? 1u : 0u));
    }
    ticks(200);
    assert(peer.phone == 1 && peer.invalid == 1 && rx.receipts == previous + 1);
    assert(!rx.waiting);
    /* Drop one exchange, then exercise 256 consecutive polls with changing
     * phone state, foreground jitter and a stale but CRC-valid reply. */
    unsigned first = peer.accepted;
    ticks(2 * STATS_TICKS);
    for (unsigned i = 0; i < 256; i++) {
        for (unsigned j = 0; j < 2 * STATS_TICKS; j++) {
            if (rx.waiting && peer.pending && !memcmp(rx.challenge, peer.seq, 4) &&
                k.passes - peer.last < 100) break;
            tick();
        }
        assert(rx.waiting && peer.pending);
        if (!i) {
            for (unsigned j = 0; j < count; j++) {
                R(0x88265) = resp[j];
                SSR = 0xc4;
                tick();
                SSR = 0x84;
            }
            assert(peer.pending && peer.accepted == first);
        }
        count = link_reply(resp, &rx, i & 1);
        for (unsigned j = 0; j < count; j++) {
            R(0x88265) = resp[j];
            SSR = 0xc4;
            tick();
            SSR = 0x84;
            ticks(5 + rand() % 20);
        }
        ticks(200);
        assert(peer.accepted == first + i + 1 && peer.phone == (i & 1));
        assert(rx.receipts == previous + i + 2 && !rx.waiting);
    }
    SSR |= 0x38;
    tick();
    assert(!(SSR & 0x38) && peer.errors == 1);
    /* A reset with stale RAM must reacquire SCI4. */
    MSTP |= STOP;
    SCR = 0;
    ticks(500);
    assert(k.on && (SCR & 0x30) == 0x30);
    link_mode = QUIET;
    ticks(2000);
    assert(!k.on && !SCR && !(R(0x8c060) & 0x20));
    unsigned polls = rx.polls;
    link_mode = PROBE;
    ticks(10000);
    assert(link_mode == QUIET && rx.polls == polls + 1 && !k.on);
    receiver(1);
    ticks(20);
    fake_slots[1] = *f;
    fake_slots[1].seq = 1;
    receiver(2);
    unsigned heard = ax_seen;
    ticks(5000);
    assert(!k.on && ax_seen == heard + 1 && rx.polls == polls + 1);
    link_mode = MIRROR;
    ticks(500);
    /* 7. Another SCI4 owner: we never take a running SCI4, and we count the miss. */
    sci_off();
    words[0x80014 / 4] &= ~(1u << 27); /* someone else enabled SCI4 */
    unsigned lost = k.wire_lost;
    BLOCK[0x20] ^= 1;
    ticks(500);
    assert(k.wire_lost > lost && !k.on);
    idle_sci();
    printf("link stream passed: %u commits, %u runs, %u refreshes, %u wire_lost\n",
           (unsigned)k.commits, (unsigned)k.runs, (unsigned)k.refreshes, (unsigned)k.wire_lost);
    return 0;
}
