/* No-RF APRS workstation: live snapshot, policy, AX.25/FCS, stuffing/NRZI.
 * Never calls stock code, writes stock state or arms the flashed beacon. */
#include "../../platform/plat.h"
#include "../../aprs_packet.h"
void page(uint8_t *, struct overlay *);
void tick(void);
MODULE_HEADER_HOOKS(1,page,tick);

struct aprs_config aprs_cfg;
struct aprs_input aprs_input_live;
struct aprs_packet aprs_packet_live;
uint32_t aprs_builds;
uint8_t aprs_initialized, aprs_freeze, aprs_configured_valid;
uint8_t aprs_configured_record[12];

#ifdef MODULE_HOST_TEST
static uint8_t ram[0x14000];
static uint32_t host_pass;
void host_poke(uint32_t a,uint8_t v) { if(a<sizeof ram) ram[a]=v; }
static uint8_t rd(uint32_t a) { return a<sizeof ram ? ram[a] : 0; }
static uint32_t now(void) { return host_pass++; }
#else
static uint8_t rd(uint32_t a) __attribute__((noipa));
static uint8_t rd(uint32_t a) { return *(const volatile uint8_t *)a; }
static uint32_t now(void) { return ((const volatile struct plat_tick *)TICK_ADDR)->passes; }
#endif
static void snapshot(struct aprs_input *s)
{
    unsigned i;
    s->state=rd(0x13909); s->mode=rd(0x13b7e); s->age_slot=rd(0x13b7f);
    s->age_hi=rd(0x13b80); s->age_lo=rd(0x13b81);
    for(i=0;i<12;++i) { s->record[i]=rd(0x13b8a+i); s->configured[i]=aprs_configured_valid ? aprs_configured_record[i] : 0; }
}
void tick(void)
{
    struct aprs_input a,b;
    unsigned i; uint32_t pass=now();
    static uint32_t previous;
    if (aprs_freeze) return;
    if (!aprs_initialized) {
        aprs_config_default(&aprs_cfg); aprs_initialized=1;
    } else if ((uint32_t)(pass-previous)<200u) return;
    previous=pass;
    snapshot(&a); snapshot(&b);
    for(i=0;i<sizeof a;++i) if(((uint8_t *)&a)[i]!=((uint8_t *)&b)[i]) {
        aprs_packet_live.frame_len=0; aprs_packet_live.symbol_count=0;
        aprs_packet_live.verdict=APRS_UNSTABLE; return;
    }
    aprs_input_live=a;
    aprs_packet_build(&a,&aprs_cfg,&aprs_packet_live);
    ++aprs_builds;
}
static void text(uint8_t *r, const char *s)
{ unsigned i; for(i=0;i<PAGE_COLS && s[i];++i) r[i]=(uint8_t)s[i]; }
void page(uint8_t *buf,struct overlay *o)
{
    static const char sig[]="CPU M";
    static const char *const verdicts[]={"APRS READY GPS", "APRS BAD POSITION", "APRS WAIT GPS",
        "APRS MANUAL MISMATCH", "APRS BAD CONFIG", "APRS PACKET FULL", "APRS SNAPSHOT CHANGED"};
    unsigned i,r,start,verdict=aprs_packet_live.verdict;
    (void)o;
    for(i=0;i<5;++i) if(buf[PAGE_HDR+PAGE_COLS+7+i]!=(uint8_t)sig[i]) return;
    for(r=4;r<7;++r) for(i=0;i<PAGE_COLS;++i) buf[PAGE_HDR+r*PAGE_COLS+i]=' ';
    text(buf+PAGE_HDR+4*PAGE_COLS,verdict==0 && aprs_packet_live.manual ? "APRS READY MANUAL NOFIX" :
         verdict<7 ? verdicts[verdict] : "APRS UNKNOWN");
    if(!aprs_packet_live.frame_len) return;
    start=(2u+aprs_cfg.path_count)*7u+2u;
    for(r=0;r<2;++r) for(i=0;i<PAGE_COLS;++i) {
        unsigned k=start+r*PAGE_COLS+i;
        uint8_t ch;
        if(k+2u>=aprs_packet_live.frame_len) return;
        ch=aprs_packet_live.frame[k];
        buf[PAGE_HDR+(5+r)*PAGE_COLS+i]=(ch>=32 && ch<=126)?ch:'.';
    }
}
#ifdef MODULE_HOST_TEST
void test_hooks(unsigned frame)
{
    unsigned i,v=(frame/2000u)%4;
    static const uint8_t record[12]={47,0x41,0xdc,'N',122,0x4f,0xba,'W',0,0,0x0f,0x32};
    for(i=0;i<12;++i) { host_poke(0x13b8a+i,record[i]); host_poke(0x11043+i,record[i]); }
    host_poke(0x13909,v==1?3:1); host_poke(0x13b7e,v==1?2:0);
    host_poke(0x13b7f,v==1?1:255); host_poke(0x13b80,v==1?0:255);
    host_poke(0x13b81,v==1?48:255);
    aprs_configured_valid=1;
    for(i=0;i<12;++i) aprs_configured_record[i]=record[i];
    if(v==3) aprs_configured_record[0]=46;
    if(aprs_initialized) aprs_cfg.no_fix_manual=(uint8_t)(v==2 || v==3);
    if(v==3) host_poke(0x11043,46);
}
#endif
