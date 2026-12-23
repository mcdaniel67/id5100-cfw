/* Temporary FM channel on either side. Stock owns the synthesizer and mode.
 * The active work record is unaligned, as in E8 FFF27076. Never use
 * the VFO save path (FFF27A46) or write the receiver feedback words. */
#ifndef APRS_CHANNEL_TUNE_H
#define APRS_CHANNEL_TUNE_H

struct channel_origin {
    uint32_t hz, offset;
    uint16_t memory, bank_memory;
    uint8_t mode, rx_flags, duplex_flags, tone_flags;
};

static inline uint32_t channel_work(unsigned band) { return 0x122a1u + 0x39u * band; }
static inline uint32_t channel_rx(unsigned band) { return 0x670u + 0x20u * band; }
static inline uint8_t channel_mode(unsigned band) { return rd8(0x13981u + band); }

static inline int fm_ready(unsigned band)
{
    return band < 2 && rd8(channel_work(band) + 9u) == 0 &&
        !(channel_mode(band) & 0xd0u) && !(rd8(0x1640u + 0x5cu * band) & 0x10u) &&
        !(rd8(0x1397fu + band) & 0x40u) && !rd8(0x1832u + 0x60u * band) &&
        (rd8(0x1397bu) & 0x80u) &&
        !rd8(0xb1bu + band) && !(rd8(0xb29u + band) & 0xd0u) &&
        !(rd8(0x163eu + 0x5cu * band) & 3u);
}

static inline int channel_confirmed(unsigned band, uint32_t hz)
{
    return rd32(channel_work(band)) == hz && rd32(channel_rx(band)) == hz &&
        rd32(0xb20u + 4u * band) == hz && rd32(0xb2cu + 4u * band) == hz &&
        !rd8(0xb1bu + band) && !(rd8(0xb29u + band) & 0xc0u);
}

static inline void channel_snapshot(unsigned band, struct channel_origin *origin)
{
    const uint32_t work = channel_work(band);
    origin->hz = rd32(work);
    origin->offset = rd32(work + 4u);
    origin->mode = channel_mode(band);
    origin->memory = rd16(0x1233bu + 2u * band);
    origin->bank_memory = rd16(0x12337u + 2u * band);
    origin->rx_flags = rd8(work + 8u);
    origin->duplex_flags = rd8(work + 12u);
    origin->tone_flags = rd8(work + 14u);
}

static inline int channel_same_selection(unsigned band, const struct channel_origin *origin)
{
    return channel_mode(band) == origin->mode && rd8(channel_work(band) + 9u) == 0 &&
        rd16(0x1233bu + 2u * band) == origin->memory &&
        rd16(0x12337u + 2u * band) == origin->bank_memory;
}

static inline int channel_matches(unsigned band, uint32_t hz, const struct channel_origin *origin)
{
    const uint32_t work = channel_work(band);
    return channel_same_selection(band, origin) && rd32(work) == hz && !rd32(work + 4u) &&
        rd8(work + 8u) == (origin->rx_flags & 0xf0u) &&
        rd8(work + 12u) == (origin->duplex_flags & 0xf3u) &&
        rd8(work + 14u) == (origin->tone_flags & 0xf0u);
}

static inline int channel_origin_matches(unsigned band, const struct channel_origin *origin)
{
    const uint32_t work = channel_work(band);
    return channel_same_selection(band, origin) && rd32(work) == origin->hz &&
        rd32(work + 4u) == origin->offset && rd8(work + 8u) == origin->rx_flags &&
        rd8(work + 12u) == origin->duplex_flags && rd8(work + 14u) == origin->tone_flags;
}

static inline void channel_write32(uint32_t address, uint32_t value)
{
#ifdef APRS_UI_HOST_TEST
    wr8(address, (uint8_t)(value >> 24));
    wr8(address + 1u, (uint8_t)(value >> 16));
    wr8(address + 2u, (uint8_t)(value >> 8));
    wr8(address + 3u, (uint8_t)value);
#else
    __asm__ volatile("mov.l %0, [%1]" :: "r"(value), "r"(address) : "memory");
#endif
}

static inline void channel_queue(unsigned band, uint32_t hz)
{
    channel_write32(channel_work(band), hz);
#ifdef APRS_UI_HOST_TEST
    extern void aprs_test_tune_band(unsigned, uint32_t);
    aprs_test_tune_band(band, hz);
#else
    ((void (*)(uint32_t))0xfff43071u)(band);
#endif
}

static inline void request_fm(unsigned band, uint32_t hz)
{
    const uint32_t work = channel_work(band);
    channel_write32(work + 4u, 0);
    wr8(work + 8u, rd8(work + 8u) & 0xf0u);
    wr8(work + 12u, rd8(work + 12u) & 0xf3u);
    wr8(work + 14u, rd8(work + 14u) & 0xf0u);
    channel_queue(band, hz);
}

static inline void restore_fm(unsigned band, const struct channel_origin *origin)
{
    const uint32_t work = channel_work(band);
    channel_write32(work + 4u, origin->offset);
    wr8(work + 8u, origin->rx_flags);
    wr8(work + 12u, origin->duplex_flags);
    wr8(work + 14u, origin->tone_flags);
    channel_queue(band, origin->hz);
}

static inline int aprs_dial_take(unsigned band)
{
    if (band >= 2) return 0;
#ifdef APRS_UI_HOST_TEST
    extern int aprs_test_dial_take(unsigned);
    return aprs_test_dial_take(band);
#else
    extern volatile int8_t aprs_dial_steps[2];
    int delta = aprs_dial_steps[band];
    aprs_dial_steps[band] = 0;
    return delta;
#endif
}

static inline void aprs_dial_discard(void)
{
    (void)aprs_dial_take(0);
    (void)aprs_dial_take(1);
}

#endif
