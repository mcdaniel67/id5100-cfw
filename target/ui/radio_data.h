/* Passive, bounded observations for the driving pages. No tuning or PTT. */
#ifndef ID5100_RADIO_DATA_H
#define ID5100_RADIO_DATA_H
#include "drive_state.h"

struct watch_slot {
    uint32_t hz, last_busy, history;
    uint16_t peak;
    uint8_t seen, pinned;
};
struct watch_table {
    struct watch_slot slot[5];
    uint32_t sampled, epoch;
};
#define WATCH_OFFSET 160u
_Static_assert(sizeof(struct aprs_editor)<=WATCH_OFFSET, "watch overlaps editor");
_Static_assert(WATCH_OFFSET+sizeof(struct watch_table)<=256, "watch overlaps Last Heard");
#ifdef APRS_UI_HOST_TEST
#define WATCH ((struct watch_table *)(void *)(aprs_ui_test_ram+APRS_EDITOR_ADDR+WATCH_OFFSET))
#else
#define WATCH ((struct watch_table *)(APRS_EDITOR_ADDR+WATCH_OFFSET))
#endif

struct wx_report {
    uint32_t when;
    struct aprs_coordinate pos;
    char call[10];
    int16_t temp, wind, direction, gust, rain, humidity, pressure, trend;
    uint8_t located;
};
struct relay { char call[10]; uint16_t count; };
struct packet_summary {
    struct wx_report wx[2];
    struct relay hops[3];
    uint32_t total, direct, own, minute;
    uint16_t current, previous;
    char echo[10];
};
static struct packet_summary traffic;

static void wipe(void *p, unsigned n)
{
    uint8_t *bytes=p;
    while (n--) *bytes++=0;
}

static void observe(uint32_t hz, unsigned busy, unsigned raw, uint32_t now)
{
    unsigned i, choice=5;
    if (hz<108000000u || hz>999999999u) return;
    for (i=0;i<5;++i) {
        struct watch_slot *s=&WATCH->slot[i];
        if (s->hz==hz) { choice=i; break; }
        if (s->pinned) continue;
        if (!s->hz && choice!=5 && !WATCH->slot[choice].hz) continue;
        if (choice==5 || !s->hz || (WATCH->slot[choice].hz &&
            s->history < WATCH->slot[choice].history)) choice=i;
    }
    if (choice==5) return;
    struct watch_slot *s=&WATCH->slot[choice];
    if (s->hz!=hz) { wipe(s,sizeof *s); s->hz=hz; }
    unsigned level=busy ? (raw>=512u ? 3u : 2u) : 1u;
    if ((s->history&3u)<level) s->history=(s->history&~3u)|level;
    if (busy) {
        learn_signal(hz,raw);
        s->last_busy=now;
        s->seen=1;
        if (raw>s->peak) s->peak=(uint16_t)raw;
    }
}

#ifdef APRS_UI_HOST_TEST
static unsigned test_rssi[2];
static unsigned rssi(unsigned band) { return test_rssi[band]; }
#else
static unsigned rssi(unsigned band)
{
    /* Read the stock converter result as a single word. Never start the ADC. */
    return *(volatile uint16_t *)(band ? 0x88044u : 0x880a2u)&1023u;
}
#endif

static void radio_tick(uint32_t now)
{
    if ((uint32_t)(now-WATCH->sampled)<50u) return;
    WATCH->sampled=now;
    drive_fix(now);
    unsigned steps=(now-WATCH->epoch)/30000u;
    if (steps) {
        WATCH->epoch+=steps*30000u;
        for (unsigned i=0;i<5;++i) {
            struct watch_slot *s=&WATCH->slot[i];
            s->history=steps>=16 ? 0 : s->history<<(2*steps);
        }
    }
    steps=(now-traffic.minute)/60000u;
    if (steps) {
        traffic.minute+=steps*60000u;
        traffic.previous=steps==1 ? traffic.current : 0;
        traffic.current=0;
        DRIVE->rx.percent=steps==1 && DRIVE->rx.total ?
            (uint16_t)(1u+100u*DRIVE->rx.busy/DRIVE->rx.total):0;
        DRIVE->rx.busy=DRIVE->rx.total=0;
    }
    if ((rd8(0x12422u)&0x80u) || rd8(0x11fddu)) return;
    for (unsigned b=0;b<2;++b) {
        uint32_t base=0x670u+32*b,hz=rd32(base);
        unsigned busy=rd8(base+21u)&0x80u;
        unsigned raw=rssi(b);
        if (hz!=rd32(base)) continue;
        if (b==aprs_owner && aprs_tuned(aprs_channel,hz)) {
            ++DRIVE->rx.total;
            if (busy) ++DRIVE->rx.busy;
        }
        observe(hz,busy,raw,now);
    }
}

static int digits(const uint8_t *s,unsigned n)
{
    int v=0;
    for (unsigned i=0;i<n;++i) {
        if (s[i]<'0' || s[i]>'9') return -1;
        v=10*v+s[i]-'0';
    }
    return v;
}

#define WX_MISSING (-1000)
static int same_call(const char *a,const char *b)
{
    for (unsigned i=0;i<10;++i) {
        if (a[i]!=b[i]) return 0;
        if (!a[i]) return 1;
    }
    return 0;
}

static void weather_packet(const uint8_t *p,unsigned n,const struct aprs_heard_entry *e)
{
    struct wx_report w={0};
    unsigned at;
    if (!n) return;
    if (*p=='_') {
        if (n<17 || digits(p+1,8)<0 || p[9]!='c' || p[13]!='s') return;
        w.direction=digits(p+10,3);
        w.wind=digits(p+14,3);
        at=17;
    } else {
        at=(*p=='!' || *p=='=') ? 20 : 27;
        if (!e->has_position || n<at+7 || p[at-1]!='_' || p[at+3]!='/') return;
        w.pos=e->position;
        w.located=1;
        w.direction=digits(p+at,3);
        w.wind=digits(p+at+4,3);
        at+=7;
    }
    w.temp=w.rain=w.humidity=w.pressure=w.gust=WX_MISSING;
    for (;at<n;) {
        unsigned tag=p[at++],width=tag=='b'?5:tag=='h'?2:3;
        if (at+width>n) break;
        int v=digits(p+at,width);
        if (tag=='t' && p[at]=='-') {
            int t=digits(p+at+1,2);
            if (t>=0) w.temp=(int16_t)-t;
        } else if (v>=0) {
            if (tag=='t') w.temp=(int16_t)v;
            else if (tag=='r') w.rain=(int16_t)v;
            else if (tag=='g') w.gust=(int16_t)v;
            else if (tag=='h') w.humidity=(int16_t)(v?v:100);
            else if (tag=='b' && v>0 && v<20000) w.pressure=(int16_t)v;
            else if (tag!='p' && tag!='P' && tag!='L' && tag!='l' && tag!='s') break;
        }
        at+=width;
    }
    if (w.temp==WX_MISSING && w.pressure==WX_MISSING && w.gust==WX_MISSING) return;
    for (unsigned i=0;i<10;++i) w.call[i]=e->call[i];
    w.when=e->time_ms;
    unsigned match=same_call(w.call,traffic.wx[0].call)?0:1;
    const struct wx_report *old=&traffic.wx[match];
    if (same_call(old->call,w.call) && old->pressure>0 && w.pressure>0)
        w.trend=(int16_t)(w.pressure-old->pressure);
    struct wx_graph history=DRIVE->rx.graph[match];
    if (!same_call(old->call,w.call)) wipe(&history,sizeof history);
    if (match) {
        traffic.wx[1]=traffic.wx[0];
        DRIVE->rx.graph[1]=DRIVE->rx.graph[0];
    }
    for (unsigned j=11;j;--j) {
        history.temperature[j]=history.temperature[j-1];
        history.pressure[j]=history.pressure[j-1];
    }
    history.temperature[0]=w.temp;
    history.pressure[0]=w.pressure;
    if (history.count<12) ++history.count;
    DRIVE->rx.graph[0]=history;
    traffic.wx[0]=w;
}

static void radio_packet(const uint8_t *frame,unsigned n,struct aprs_heard_entry *e)
{
    char call[10]={0};
    unsigned i,own_position=e->has_position && aprs_heard_position_age(e,e->time_ms)==0;
    ++traffic.total;
    remember_path(frame,n,e->call);
    if (!e->repeated && own_position && DRIVE->valid) {
        unsigned distance,bearing;
        aprs_geo_range(&DRIVE->fix,&e->position,&distance,&bearing);
        if (distance>DRIVE->rx.far_km10 || !DRIVE->rx.far_call[0]) {
            DRIVE->rx.far_km10=distance>65535u?65535u:(uint16_t)distance;
            for (unsigned j=0;j<10;++j) DRIVE->rx.far_call[j]=e->call[j];
        }
    }
    if (traffic.current<65535u) ++traffic.current;
    if (!aprs_last_hop(frame,n,call)) ++traffic.direct;
    if (call[0]) {
        unsigned slot=0;
        for (i=0;i<3;++i) {
            if (same_call(traffic.hops[i].call,call)) { slot=i; break; }
            if (traffic.hops[i].count<traffic.hops[slot].count) slot=i;
        }
        struct relay *r=&traffic.hops[slot];
        if (!same_call(call,r->call)) {
            for (i=0;i<10;++i) r->call[i]=call[i];
            r->count=0;
        }
        if (r->count<65535u) ++r->count;
    }
    for (i=13;i<n && !(frame[i]&1u);i+=7) {}
    if (i+3<n && frame[i+1]==3 && frame[i+2]==0xf0)
    {
        const uint8_t *payload=frame+i+3;
        /* Fixed weather offsets mean nothing in a Mic-E or status text. */
        if (*payload=='_' || *payload=='!' || *payload=='=' || *payload=='/' || *payload=='@')
            weather_packet(payload,n-i-3,e);
    }
}
#endif
