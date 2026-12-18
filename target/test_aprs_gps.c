#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "aprs_gps.h"
static uint8_t ram[0x20000];
static void station(struct aprs_config *c)
{
    aprs_config_default(c);
    memcpy(c->source.call, "N7TST", 5);
    c->source.call[5] = 0; c->source.call[6] = 0;
    c->source.ssid = 7;
}
static unsigned reads, change;
static uint8_t read8(uint32_t address)
{
    if (change && ++reads == 30) ram[0x14d00] = 0;
    return ram[address];
}
static int contains(const struct aprs_packet *p, const char *text)
{
    unsigned i, n = (unsigned)strlen(text);
    for (i = 0; i + n <= p->frame_len; ++i) if (!memcmp(p->frame+i, text, n)) return 1;
    return 0;
}
int main(int argc, char **argv)
{
    uint8_t text[20] = "12345678N123456789W";
    struct aprs_input in;
    struct aprs_config cfg;
    struct aprs_packet packet;
    unsigned i;
    if (argc == 2) {
        if (strlen(argv[1]) != 19) return 2;
        assert(aprs_gps_decode(1, 0x20, (const uint8_t *)argv[1], &in));
        station(&cfg);
        assert(aprs_packet_build(&in, &cfg, &packet));
        for (i = 0; i < packet.frame_len; ++i) printf("%02x", packet.frame[i]);
        puts(""); return 0;
    }
    assert(aprs_gps_decode(1, 0xb8, text, &in));
    assert(in.record[0] == 12 && ((unsigned)in.record[1]*256u + in.record[2]) == 34568u);
    assert(in.record[4] == 123 && ((unsigned)in.record[5]*256u + in.record[6]) == 45679u);
    station(&cfg); assert(aprs_packet_build(&in, &cfg, &packet));
    assert(contains(&packet, "!1234.57N/12345.68W>"));
    assert(!contains(&packet, "/A=") && !contains(&packet, "NOFIX"));
    assert(aprs_gps_decode(2, 0x20, text, &in));
    assert(!aprs_gps_decode(0, 0x20, text, &in));
    assert(!aprs_gps_decode(3, 0x20, text, &in)); /* manual source never measured */
    assert(!aprs_gps_decode(1, 0, text, &in));
    text[2] = '6'; assert(!aprs_gps_decode(1, 0x20, text, &in)); text[2] = '3';
    text[8] = 'X'; assert(!aprs_gps_decode(1, 0x20, text, &in)); text[8] = 'N';
    memcpy(text, "90000001N123456789W", 19); assert(!aprs_gps_decode(1, 0x20, text, &in));
    memcpy(text, "89599999N179599999W", 19); assert(aprs_gps_decode(1, 0x20, text, &in));
    assert(in.record[0] == 90 && !in.record[1] && !in.record[2]);
    assert(in.record[4] == 180 && !in.record[5] && !in.record[6]);
    memcpy(ram+0x14d0f, "12345678N123456789W", 19);
    ram[0x13909] = 1; ram[0x14d00] = 0x20;
    assert(aprs_gps_snapshot(&in, read8));
    change = 1; reads = 0;
    assert(!aprs_gps_snapshot(&in, read8));
    puts("live GPS: source vs validity, coordinates, rounding, expiry, coherent snapshot and omitted unknown altitude passed");
    return 0;
}
