/* Render staged radio NRZI through the same C refill core; stdout is PCM16LE. */
#include <stdio.h>
#include <stdlib.h>
#include "../aprs_fixed.h"
#include "../aprs_packet.h"
int main(int argc,char **argv)
{
    uint8_t symbols[APRS_PACKED_MAX];
    struct aprs_state state;
    uint16_t out[8]; unsigned i,count;
    if(argc!=2 || !(count=(unsigned)strtoul(argv[1],0,10)) || count>APRS_SYMBOL_MAX) return 2;
    if(fread(symbols,1,(count+7)/8,stdin)!=(count+7)/8) return 3;
    aprs_state_begin(&state,(uint16_t)count,379,189,0);
    while(!state.done) {
        aprs_refill(&state,out,symbols);
        for(i=0;i<8;++i) {
            uint16_t pcm=(uint16_t)(((int)out[i]-512)*256);
            putchar(pcm&255); putchar(pcm>>8);
        }
    }
    return ferror(stdout)?4:0;
}
