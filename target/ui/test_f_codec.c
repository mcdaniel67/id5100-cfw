#include "f_codec.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define N F_LAYOUT_SLOTS
#define B F_CODEC_BYTES

/* Guard bytes on both sides of each output. */
static void round_trip(const uint8_t map[N])
{
    uint8_t packed[B + 2], back[N + 2];
    memset(packed, 0xa5, sizeof packed);
    memset(back, 0xa5, sizeof back);
    assert(f_pack(packed + 1, map) == 1);
    assert(f_unpack(back + 1, packed + 1) == 1);
    assert(!memcmp(back + 1, map, N));
    assert(packed[0] == 0xa5 && packed[B + 1] == 0xa5);
    assert(back[0] == 0xa5 && back[N + 1] == 0xa5);
}

static void pack_fails(const uint8_t map[N])
{
    uint8_t out[B], old[B];
    memset(out, 0x5a, B); memset(old, 0x5a, B);
    assert(f_pack(out, map) == 0 && !memcmp(out, old, B));
}

static void unpack_fails(const uint8_t in[B])
{
    uint8_t out[N], old[N];
    memset(out, 0x5a, N); memset(old, 0x5a, N);
    assert(f_unpack(out, in) == 0 && !memcmp(out, old, N));
}

/* Heap's algorithm over n slots from base. */
static unsigned long permute(uint8_t map[N], unsigned base, unsigned n)
{
    if (n == 1) { round_trip(map); return 1; }
    unsigned long count = 0;
    for (unsigned i = 0; i < n; ++i) {
        count += permute(map, base, n - 1);
        if (i + 1 < n) assert(f_layout_swap(map, base + (n % 2 ? 0 : i), base + n - 1));
    }
    return count;
}

int main(void)
{
    /* Fixed bytes: these are the stored format, so they must not change. */
    static const uint8_t id_bytes[B] = {0x10, 0x32, 0x54, 0x76, 0x98, 0xba, 0xdc, 0x1e};
    static const uint8_t rev_bytes[B] = {0xde, 0xbc, 0x9a, 0x78, 0x56, 0x34, 0x12, 0x10};
    uint8_t id[N], rev[N], map[N], in[B], out[N];

    f_layout_reset(id);
    for (unsigned i = 0; i < N; ++i) rev[i] = (uint8_t)(14 - i);
    assert(f_pack(in, id) && !memcmp(in, id_bytes, B));
    assert(f_pack(in, rev) && !memcmp(in, rev_bytes, B));
    assert(f_unpack(map, id_bytes) && !memcmp(map, id, N));
    assert(f_unpack(map, rev_bytes) && !memcmp(map, rev, N));

    /* Every swap, then all orders of the first and last 8 slots. */
    for (unsigned a = 0; a < N; ++a)
        for (unsigned b = 0; b < N; ++b) {
            memcpy(map, id, N);
            assert(f_layout_swap(map, a, b));
            round_trip(map);
        }
    memcpy(map, id, N);
    assert(permute(map, 0, 8) == 40320 && permute(map, 7, 8) == 40320);

    /* Every wrong value in every slot, including ones a nibble would alias. */
    for (unsigned i = 0; i < N; ++i)
        for (unsigned v = 0; v < 256; ++v) {
            memcpy(map, id, N);
            map[i] = (uint8_t)v;
            if (v == i) round_trip(map); else pack_fails(map);
        }

    /* Every value of every byte pair. Anything accepted must be a valid map
     * that packs to the same bytes, so each map has one encoding. */
    unsigned long accepted = 0;
    for (unsigned a = 0; a < B; ++a)
        for (unsigned b = a + 1; b < B; ++b)
            for (unsigned v = 0; v < 65536; ++v) {
                memcpy(in, id_bytes, B);
                in[a] = (uint8_t)v; in[b] = (uint8_t)(v >> 8);
                memset(out, 0x5a, N);
                if (f_unpack(out, in)) {
                    uint8_t again[B];
                    ++accepted;
                    assert(f_layout_valid(out));
                    assert(f_pack(again, out) && !memcmp(again, in, B));
                } else {
                    unpack_fails(in);
                }
            }
    /* 21 pairs of map bytes hold 4 sources (4!); 7 include byte 7, with 3 (3!). */
    assert(accepted == 21 * 24 + 7 * 6);

    /* Every other format nibble, and blank storage. */
    for (unsigned f = 0; f < 16; ++f) {
        memcpy(in, id_bytes, B);
        in[7] = (uint8_t)(f << 4 | 14);
        if (f != F_CODEC_FORMAT) unpack_fails(in);
    }
    memset(in, 0, B); unpack_fails(in);
    memset(in, 0xff, B); unpack_fails(in);

    puts("F codec: fixed bytes, round trips, invalid maps, corrupt bytes and format passed");
    return 0;
}
