#include <assert.h>
#include <stdio.h>
#include "g3ruh_baseband.h"

int main(int argc,char **argv)
{
    struct aprs_input fix={.state=3,.mode=2,.record={12,0,0,'N',123,0,0,'W'}};
    struct aprs_config c={.source={"N7TST",7},.destination={"APTEST",0},
        .table='/',.symbol='>',.comment="offline fixture"};
    struct aprs_packet packet;
    struct g3ruh_source source;
    int16_t sample;
    unsigned n=0;
    assert(aprs_packet_build(&fix,&c,&packet));
    packet.verdict=APRS_NO_FIX;
    assert(!g3ruh_begin(&source,&packet) && !g3ruh_next(&source,&sample));
    packet.verdict=APRS_ALLOWED;
    packet.frame[5]^=1;
    assert(!g3ruh_begin(&source,&packet));
    packet.frame[5]^=1;
    assert(g3ruh_begin(&source,&packet));
    FILE *out=argc>1?fopen(argv[1],"wb"):NULL;
    if (argc>1) assert(out);
    while (g3ruh_next(&source,&sample)) {
        assert(sample>=-20000 && sample<=20000);
        if (out) { fputc(sample&255,out); fputc(((uint16_t)sample)>>8,out); }
        ++n;
    }
    assert(n==16u*packet.symbol_count);
    if (out) assert(!fclose(out));
    printf("G3RUH fixture: %u signed 153600 Hz samples, bounds and verdict checks passed\n",n);
    return 0;
}
