#ifndef APRS_CHANNEL_H
#define APRS_CHANNEL_H
#include <stdint.h>

enum { APRS_NA, APRS_SOUND_VHF, APRS_SOUND_UHF, APRS_AIS_1, APRS_AIS_2 };
enum { APRS_NONE = 2 };
extern uint8_t aprs_channel, aprs_owner, aprs_dial_owner;
static const struct aprs_profile {
    uint32_t hz;
    uint8_t fast;                           /* 1: G3RUH 9600, 2: AIS */
    char name[17];
} aprs_profiles[] = {
#ifdef APRS_BANK
#include "aprs_bank.inc"
#else
    {144390000u,0,"N AMERICA"},
    {144350000u,1,"PUGET VHF"},
    {440800000u,1,"PUGET UHF"},
    {161975000u,2,"AIS SHIPS 1"},           /* marine channels 87B and 88B, the same ships on both */
    {162025000u,2,"AIS SHIPS 2"},
#ifdef DMR_CAPTURE
    {440725000u,0,"DMR RX"},
#endif
#endif
};
enum { APRS_CHANNELS = sizeof aprs_profiles / sizeof aprs_profiles[0] };

#ifdef DMR_CAPTURE
#ifdef APRS_BANK
#error DMR_CAPTURE requires the standard channel list
#endif
static inline int aprs_dmr(unsigned channel) { return channel == 5u; }
#endif
static inline uint32_t aprs_frequency(unsigned channel)
{
    return channel < APRS_CHANNELS ? aprs_profiles[channel].hz : 0;
}
static inline int aprs_fast(unsigned channel)
{
    return channel < APRS_CHANNELS && aprs_profiles[channel].fast != 0;
}
static inline int aprs_ais(unsigned channel)
{
    return channel < APRS_CHANNELS && aprs_profiles[channel].fast == 2u;
}
static inline int aprs_tx_allowed(unsigned channel)
{
#ifdef APRS_BANK
    (void)channel;
    return 0;
#else
    return channel == APRS_NA;
#endif
}
static inline int aprs_tuned(unsigned channel, uint32_t hz)
{
    return channel < APRS_CHANNELS && hz - (aprs_frequency(channel) - 200u) <= 400u;
}

/* At most 24 characters including sub-kHz digits, plus terminator. */
static inline void aprs_title(char *line, unsigned channel)
{
    unsigned i = 0, d, hz = aprs_frequency(channel);
    const char *p = "APRS ";
    while (*p) line[i++] = *p++;
    ++channel;
    if (channel >= 10) line[i++] = '0' + channel / 10;
    line[i++] = '0' + channel % 10;
    line[i++] = ' ';
    for (d=100000000; d; d/=10) {
        if (d==100000) line[i++] = '.';
        line[i++] = '0' + hz / d % 10;
        if (d<=1000 && !(hz%d)) break;
    }
#ifdef DMR_CAPTURE
    if (aprs_dmr(channel-1)) p = " DMR";
    else
#endif
    p = aprs_ais(channel-1) ? " AIS" : aprs_fast(channel-1) ? " 9600" : " 1200";
    while (*p) line[i++] = *p++;
    line[i] = 0;
}
#endif
