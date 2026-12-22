/* Private RAM carved from the original settings reservation. The settings
 * object and FCU context retain their addresses. No persistent writes. */
#ifndef ID5100_DRIVE_STATE_H
#define ID5100_DRIVE_STATE_H
#define DRIVE_ADDR 0x1c940u
struct wx_graph {
    int16_t temperature[12], pressure[12];
    uint8_t count;
};
struct coverage_sample {
    uint32_t hz;
    int16_t lat,lon; /* hundredths of a degree, local reception point */
    uint16_t peak;
};
#define INBOX_SIZE 2u
struct inbox_message { uint32_t when; char from[10], id[6], text[68]; };
struct inbox {
    struct inbox_message message[INBOX_SIZE]; /* newest first */
    uint8_t unread;                           /* bit n: message n */
};
struct drive_state {
    struct aprs_coordinate anchor,fix;
    uint32_t fix_at,anchor_at,course_at;
    uint16_t course;
    uint8_t anchored,moving,valid;
    uint8_t heading_up,near_filter,group,network,graph;
    uint8_t wx_index;
    uint32_t favorite[3][5];
    struct coverage_sample coverage[12];
    uint8_t coverage_next;
    struct {
        struct wx_graph graph[2];
        char far_call[10];
        uint16_t far_km10,busy,total,percent;
        char routes[3][27];
    } rx;
    struct inbox inbox;   /* outside rx: a channel change keeps it */
};
_Static_assert(APRS_SETTINGS_ADDR+sizeof(struct aprs_settings)<=DRIVE_ADDR,"settings overlap");
_Static_assert(DRIVE_ADDR+sizeof(struct drive_state)<=0x1cbc0u,"FCU overlap");
#ifdef APRS_UI_HOST_TEST
#define DRIVE ((struct drive_state *)(void *)(aprs_ui_test_ram+DRIVE_ADDR))
#define MOTION ((struct aprs_motion *)(void *)(aprs_ui_test_ram+APRS_MOTION_ADDR))
#else
#define DRIVE ((struct drive_state *)DRIVE_ADDR)
#define MOTION ((struct aprs_motion *)APRS_MOTION_ADDR)
#endif

static const struct { uint32_t hz; char name[13]; } memory_names[]={
#ifdef APRS_MEMORY_NAMES
#include "memory_names.inc"
#elif defined(APRS_UI_HOST_TEST)
    {146520000u,"TEST SIMPLEX"},
#endif
    {0,{0}}
};

static const char *memory_name(uint32_t hz)
{
    unsigned lo=0,hi=sizeof memory_names/sizeof memory_names[0]-1u;
    while (lo<hi) {
        unsigned mid=(lo+hi)/2;
        if (memory_names[mid].hz<hz) lo=mid+1;
        else hi=mid;
    }
    return hz && memory_names[lo].hz==hz?memory_names[lo].name:0;
}

/* Speed and course for SmartBeaconing. The 0.1 km steps drive_fix() uses for
 * Track up are too coarse for a speed; this compares raw fixes. */
static void motion_fix(const struct aprs_coordinate *fix,uint32_t now)
{
    struct aprs_motion *m=MOTION;
    uint32_t age=now-m->base_at;
    if (m->base_at && age<APRS_MOTION_WINDOW_MS) return;
    if (m->base_at) {
        const struct aprs_coordinate base={m->latitude,m->longitude};
        unsigned course;
        int knots=aprs_geo_speed(&base,fix,age,&course);
        m->valid=knots>=0;
        if (knots>=0) {
            m->speed_knots=(uint16_t)knots;
            m->course=(uint16_t)course;
            m->at=now;
        }
    }
    m->latitude=fix->latitude;
    m->longitude=fix->longitude;
    m->base_at=now?now:1u;
}

/* Derive travel direction from actual measured fixes, ignoring short
 * displacements. Never turn a stale or manual location into a heading. */
static void drive_fix(uint32_t now)
{
    struct drive_state *d=DRIVE;
    struct aprs_input input;
    unsigned range,bearing;
    if ((uint32_t)(now-d->fix_at)<1000u) return;
    if ((uint32_t)(now-d->fix_at)>5000u) d->moving=d->anchored=0;
    d->fix_at=now;
    d->valid=(uint8_t)aprs_gps_snapshot(&input,rd8);
    if (!d->valid) { d->anchored=d->moving=0; MOTION->valid=0; MOTION->base_at=0; return; }
    aprs_geo_from_fix(&input,&d->fix);
    motion_fix(&d->fix,now);
    if (now-d->course_at>30000u) d->moving=0;
    if (d->anchored && now-d->anchor_at<90000u) {
        aprs_geo_range(&d->anchor,&d->fix,&range,&bearing);
        if (range<1) return;
        if (bearing<360 && range<=1u+(now-d->anchor_at)/1000u) {
            d->course=(uint16_t)bearing;
            d->course_at=now;
            d->moving=1;
        } else d->moving=0;
    }
    d->anchor=d->fix;
    d->anchor_at=now;
    d->anchored=1;
}

static int near_cell(const struct coverage_sample *c,const struct aprs_coordinate *p)
{
    int x=c->lon-p->longitude/600,y=c->lat-p->latitude/600;
    return x>=-1 && x<=1 && y>=-1 && y<=1;
}
static void learn_signal(uint32_t hz,unsigned raw)
{
    if (!DRIVE->valid) return;
    for (unsigned i=0;i<12;++i) {
        struct coverage_sample *c=&DRIVE->coverage[i];
        if (c->hz==hz && near_cell(c,&DRIVE->fix)) {
            if (raw>c->peak) c->peak=(uint16_t)raw;
            return;
        }
    }
    struct coverage_sample *c=&DRIVE->coverage[DRIVE->coverage_next];
    c->hz=hz; c->peak=(uint16_t)raw;
    c->lat=(int16_t)(DRIVE->fix.latitude/600);
    c->lon=(int16_t)(DRIVE->fix.longitude/600);
    DRIVE->coverage_next=(DRIVE->coverage_next+1u)%12u;
}

static void remember_path(const uint8_t *f,unsigned size,const char *call)
{
    char *s=DRIVE->rx.routes[0];
    unsigned n=0;
    for (unsigned i=2;i;--i)
        for (unsigned j=0;j<27;++j) DRIVE->rx.routes[i][j]=DRIVE->rx.routes[i-1][j];
    for (;n<9 && call[n];++n) s[n]=call[n];
    for (unsigned at=14;at+7<=size && !(f[at-1]&1u);at+=7) {
        char hop[12];
        unsigned k=0,ssid=(f[at+6]>>1)&15;
        for (unsigned i=0;i<6 && f[at+i]!=0x40;++i) {
            unsigned c=f[at+i]>>1;
            if (c<33 || c>126) break;
            hop[k++]=(char)c;
        }
        if (!k) break;
        if (ssid) {
            hop[k++]='-';
            if (ssid>=10) hop[k++]='1';
            hop[k++]=(char)('0'+ssid%10);
        }
        if (f[at+6]&128u) hop[k++]='*';
        if (n+1+k>26) { if (n<26) s[n++]='+'; break; }
        s[n++]='>';
        for (unsigned j=0;j<k;++j) s[n++]=hop[j];
    }
    s[n]=0;
}
#endif
