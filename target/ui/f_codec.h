#ifndef ID5100_F_CODEC_H
#define ID5100_F_CODEC_H
#include "f_layout.h"

/* Stored form of an f_layout.h map (map[destination] = source), 8 bytes.
 * Destination i is one nibble of byte i / 2: low for even i, high for odd.
 * The spare nibble, high in byte 7, is the format. Zeroed and erased (0xff)
 * storage both fail to unpack. */
#define F_CODEC_BYTES 8u
#define F_CODEC_FORMAT 1u

/* Both return 1, or 0 with the output untouched if the input is invalid. */
static inline int f_pack(uint8_t out[F_CODEC_BYTES], const uint8_t map[F_LAYOUT_SLOTS])
{
    if (!f_layout_valid(map)) return 0;
    for (unsigned i = 0; i < F_CODEC_BYTES; ++i) {
        unsigned high = 2u * i + 1u;
        out[i] = (uint8_t)(map[2u * i] |
                           (high < F_LAYOUT_SLOTS ? map[high] : F_CODEC_FORMAT) << 4);
    }
    return 1;
}

static inline int f_unpack(uint8_t map[F_LAYOUT_SLOTS], const uint8_t in[F_CODEC_BYTES])
{
    uint8_t draft[F_LAYOUT_SLOTS];
    if (in[F_CODEC_BYTES - 1u] >> 4 != F_CODEC_FORMAT) return 0;
    for (unsigned i = 0; i < F_LAYOUT_SLOTS; ++i)
        draft[i] = (uint8_t)(in[i / 2u] >> (i % 2u ? 4 : 0) & 15u);
    if (!f_layout_valid(draft)) return 0;
    for (unsigned i = 0; i < F_LAYOUT_SLOTS; ++i) map[i] = draft[i];
    return 1;
}

#endif
