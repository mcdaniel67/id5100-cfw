#include "f_layout.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define N F_LAYOUT_SLOTS

static void check_inverse(const uint8_t map[N])
{
    assert(f_layout_valid(map));
    for (unsigned i = 0; i < N; ++i) {
        assert(f_layout_dest(map, map[i]) == i);
        assert(map[f_layout_dest(map, i)] == i);
    }
}

/* Heap's algorithm: visit every order of the first n slots by swaps alone. */
static unsigned long permute(uint8_t map[N], unsigned base, unsigned n)
{
    if (n == 1) { check_inverse(map); return 1; }
    unsigned long count = 0;
    for (unsigned i = 0; i < n; ++i) {
        count += permute(map, base, n - 1);
        if (i + 1 < n) assert(f_layout_swap(map, base + (n % 2 ? 0 : i), base + n - 1));
    }
    return count;
}

/* Model of the row path: copy a (possibly swapped) row, then drop labels the
 * radio's mode does not offer, then ask the remote gate about the result.
 * The bank is synthetic. LABELS_OK mirrors SOFTKEY_OK in modules/link0/link0.c;
 * labels 3 (MW), 7 (DTMF) and 8 (VOICE) can transmit or write a memory. */
#define LABELS_OK (1u << 0 | 1u << 1 | 1u << 2 | 1u << 4 | 1u << 5 | 1u << 6 | 1u << 9 | \
                   1u << 10 | 1u << 11 | 1u << 12 | 1u << 14 | 1u << 15 | 1u << 21)
static const uint8_t bank[N] = {1, 2, 4, 3, 5, 6, 9, 7, 10, 11, 12, 8, 14, 15, 0};

static int remote_ok(unsigned label) { return label < 32 && (LABELS_OK >> label & 1); }
static int dangerous(unsigned label) { return label == 3 || label == 7 || label == 8; }

/* offered: one bit per label value, as a mode filter sees it. */
static void mode_filter(uint8_t row[5], uint32_t offered)
{
    for (unsigned i = 0; i < 5; ++i) if (!(offered >> row[i] & 1)) row[i] = 0;
}

static void check_page_set(const uint8_t keys[N], uint32_t offered, unsigned key)
{
    unsigned pin = key && key < N ? key - 1 : 14;
    for (unsigned row = 0; row < N; row += 5) {
        uint8_t out[7];
        memset(out, 0xa5, sizeof out);
        f_layout_row(out + 1, keys, row, key);
        assert(out[0] == 0xa5 && out[6] == 0xa5);
        mode_filter(out + 1, offered);
        for (unsigned i = 0; i < 5; ++i) {
            unsigned slot = row + i;
            unsigned source = keys[slot == pin ? 14 : slot == 14 ? pin : slot];
            unsigned want = offered >> source & 1 ? source : 0;
            /* The filter follows the function, not the position it moved to. */
            assert(out[1 + i] == want);
            /* So does the gate: a moved key is no more reachable than before. */
            assert(remote_ok(out[1 + i]) == !dangerous(want));
        }
    }
}

static void check_filter_and_remote(void)
{
    uint8_t keys[N], out[5];
    /* Every subset of the synthetic bank's 14 functions, for every pin. */
    for (uint32_t subset = 0; subset < 1u << 14; ++subset) {
        uint32_t offered = 0;
        for (unsigned i = 0; i < 14; ++i) if (subset >> i & 1) offered |= 1u << bank[i];
        for (unsigned key = 0; key <= N; ++key) check_page_set(bank, offered, key);
    }
    /* Every function, including the dangerous ones, on slot 14 by default. */
    for (unsigned turn = 0; turn < N; ++turn) {
        for (unsigned i = 0; i < N; ++i) keys[i] = bank[(i + turn) % N];
        for (unsigned key = 0; key <= 255; ++key) check_page_set(keys, ~0u, key);
    }
    /* Labels the gate does not know, including ones past its 32-bit mask. */
    for (unsigned label = 0; label < 256; ++label) {
        memcpy(keys, bank, N);
        keys[2] = (uint8_t)label;
        f_layout_row(out, keys, 10, 3);
        assert(out[4] == label);
        if (label >= 22) assert(!remote_ok(out[4]));
    }
    /* Why the gate must read the swapped row: judged by the stock row, a
     * dangerous key pinned to slot 14 would look like the blank it replaced. */
    for (unsigned slot = 0; slot < 14; ++slot) {
        if (!dangerous(bank[slot])) continue;
        f_layout_row(out, bank, 10, slot + 1);
        assert(remote_ok(bank[14]) && !remote_ok(out[4]));
    }
}

int main(void)
{
    uint8_t id[N], map[N], old[N];

    memset(id, 0xff, sizeof id);
    assert(!f_layout_valid(id));
    f_layout_reset(id);
    for (unsigned i = 0; i < N; ++i) assert(id[i] == i);
    check_inverse(id);

    /* Every value pair at every slot pair: valid only if the sources still
     * cover both slots. Invalid maps reject swap and inverse unchanged. */
    for (unsigned a = 0; a < N; ++a)
        for (unsigned b = a + 1; b < N; ++b)
            for (unsigned x = 0; x < 256; ++x)
                for (unsigned y = 0; y < 256; ++y) {
                    memcpy(map, id, N);
                    map[a] = (uint8_t)x; map[b] = (uint8_t)y;
                    int want = (x == a && y == b) || (x == b && y == a);
                    assert(f_layout_valid(map) == want);
                    if (want) continue;
                    memcpy(old, map, N);
                    assert(!f_layout_swap(map, a, b) && !memcmp(map, old, N));
                    assert(f_layout_dest(map, a) == F_LAYOUT_NONE);
                }

    /* Every swap, including a == b: exact result, and its own undo. */
    for (unsigned a = 0; a < N; ++a)
        for (unsigned b = 0; b < N; ++b) {
            memcpy(map, id, N);
            assert(f_layout_swap(map, a, b));
            for (unsigned i = 0; i < N; ++i)
                assert(map[i] == (i == a ? b : i == b ? a : i));
            check_inverse(map);
            /* Then every second swap moves the sources, not the slot numbers. */
            for (unsigned c = 0; c < N; ++c)
                for (unsigned d = 0; d < N; ++d) {
                    memcpy(old, map, N);
                    assert(f_layout_swap(map, c, d));
                    for (unsigned i = 0; i < N; ++i)
                        assert(map[i] == old[i == c ? d : i == d ? c : i]);
                    check_inverse(map);
                    assert(f_layout_swap(map, c, d) && !memcmp(map, old, N));
                }
            assert(f_layout_swap(map, a, b) && !memcmp(map, id, N));
        }

    /* Out-of-range arguments change nothing. */
    static const unsigned bad[] = {15, 16, 255, 256, 0x100u + 3u, ~0u};
    for (unsigned k = 0; k < sizeof bad / sizeof *bad; ++k) {
        assert(f_layout_dest(id, bad[k]) == F_LAYOUT_NONE);
        for (unsigned i = 0; i < N; ++i) {
            memcpy(map, id, N);
            assert(!f_layout_swap(map, i, bad[k]) && !f_layout_swap(map, bad[k], i));
            assert(!memcmp(map, id, N));
        }
    }

    /* 15! is out of reach; take all 8! orders of the first and last 8 slots,
     * the second run on top of the first's final order. */
    memcpy(map, id, N);
    assert(permute(map, 0, 8) == 40320 && permute(map, 7, 8) == 40320);

    f_layout_reset(map);
    assert(!memcmp(map, id, N));
    for (unsigned key = 0; key <= 255; ++key) {
        for (unsigned row = 0; row < 15; row += 5)
            f_layout_row(map + row, id, row, key);
        check_inverse(map);
        unsigned pin = key && key < 15 ? key-1 : 14;
        for (unsigned i = 0; i < 15; ++i)
            assert(map[i] == (i == pin ? 14 : i == 14 ? pin : i));
    }
    check_filter_and_remote();
    puts("F layout: reset, validation, swaps, inverse, bounds, rows, mode filter and remote model passed");
    return 0;
}
