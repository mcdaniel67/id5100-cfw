#ifndef ID5100_F_LAYOUT_H
#define ID5100_F_LAYOUT_H
#include <stdint.h>

/* User order of the 15 function keys: F-1 positions 1..5 are slots 0..4,
 * F-2 are 5..9, F-3 are 10..14. map[destination] = source, both zero based.
 * A valid map is a permutation: each source appears exactly once. */
#define F_LAYOUT_SLOTS 15u
#define F_LAYOUT_NONE 0xffu

/* Identity: every key in its original slot. */
static inline void f_layout_reset(uint8_t map[F_LAYOUT_SLOTS])
{
    for (unsigned i = 0; i < F_LAYOUT_SLOTS; ++i) map[i] = (uint8_t)i;
}

static inline int f_layout_valid(const uint8_t map[F_LAYOUT_SLOTS])
{
    uint32_t seen = 0;
    for (unsigned i = 0; i < F_LAYOUT_SLOTS; ++i) {
        if (map[i] >= F_LAYOUT_SLOTS) return 0;
        seen |= (uint32_t)1 << map[i];
    }
    return seen == ((uint32_t)1 << F_LAYOUT_SLOTS) - 1u;
}

/* Exchange the sources shown at two destinations. Returns 1 on success
 * (a == b is a no-op), or 0 with the map untouched if a slot is out of range
 * or the map is invalid. */
static inline int f_layout_swap(uint8_t map[F_LAYOUT_SLOTS], unsigned a, unsigned b)
{
    if (a >= F_LAYOUT_SLOTS || b >= F_LAYOUT_SLOTS || !f_layout_valid(map)) return 0;
    uint8_t source = map[a];
    map[a] = map[b];
    map[b] = source;
    return 1;
}

/* Inverse lookup: the destination showing source, or F_LAYOUT_NONE if source
 * is out of range or the map is invalid. */
static inline unsigned f_layout_dest(const uint8_t map[F_LAYOUT_SLOTS], unsigned source)
{
    if (source >= F_LAYOUT_SLOTS || !f_layout_valid(map)) return F_LAYOUT_NONE;
    unsigned i = 0;
    while (map[i] != source) ++i;
    return i;
}

/* Slot preference zero restores stock order. Always derive from the
 * original row bank so moving the pin twice restores the previous key. */
static inline void f_layout_row(uint8_t out[5], const uint8_t bank[15],
                                unsigned offset, unsigned key)
{
    unsigned pin = key && key < F_LAYOUT_SLOTS ? key - 1u : 14u;
    for (unsigned i = 0; i < 5; ++i) {
        unsigned slot = offset + i;
        out[i] = bank[slot == pin ? 14u : slot == 14u ? pin : slot];
    }
}

#endif
