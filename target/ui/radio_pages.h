/* MAIN page adapters. One bounded row builder, no libc or heap. */
#ifndef ID5100_RADIO_PAGES_H
#define ID5100_RADIO_PAGES_H
struct radio_line { char text[27]; unsigned len; };
static void append(struct radio_line *l,const char *text)
{
    while (*text && l->len<26) l->text[l->len++]=*text++;
    l->text[l->len]=0;
}
static void number_field(struct radio_line *l,uint32_t v,unsigned width)
{
    char d[11]={0};
    unsigned i=10;
    do { d[--i]=(char)('0'+v%10); v/=10; } while (i && (v || 10-i<width));
    append(l,d+i);
}
static void frequency(struct radio_line *l,uint32_t hz)
{
    if (!hz) { append(l,"---.----"); return; }
    number_field(l,hz/1000000,1);
    append(l,".");
    number_field(l,hz%1000000/100,4);
}
static void elapsed(struct radio_line *l,uint32_t seconds)
{
    unsigned minutes=seconds>=60;
    number_field(l,minutes?seconds/60:seconds,1);
    append(l,minutes?"m":"s");
}
static void put_line(uint8_t *buf,unsigned row,struct radio_line *l)
{
    aprs_editor_row(buf,row,l->text);
    l->len=0;
    l->text[0]=0;
}
static void wx_value(struct radio_line *l,int value,const char *unit)
{
    if (value==WX_MISSING) { append(l,"--"); return; }
    if (value<0) { append(l,"-"); value=-value; }
    number_field(l,(unsigned)value,1);
    append(l,unit);
}
static void distance_field(struct radio_line *l,unsigned km10,unsigned bearing)
{
    unsigned km=stock_km(),v=aprs_view_distance(km10,km);
    number_field(l,v/10,1); append(l,"."); number_field(l,v%10,1);
    append(l,km?"km ":"mi ");
    if (bearing<360) {
        static const char *const compass[]={"N","NE","E","SE","S","SW","W","NW"};
        append(l,compass[((bearing+22)/45)%8]);
    }
}
static int local_position(struct aprs_coordinate *p)
{
    struct aprs_input in;
    if (!aprs_gps_snapshot(&in,rd8)) return 0;
    aprs_geo_from_fix(&in,p);
    return 1;
}
static void wx_page(uint8_t *buf,uint32_t now)
{
    struct radio_line l={0};
    struct aprs_coordinate here;
    unsigned range[2]={0},bearing[2]={0},first=0,fix=local_position(&here);
    EDITOR->items=traffic.wx[1].call[0]?2:1;
    DRIVE->wx_index=2;
    if (!traffic.wx[0].call[0]) {
        aprs_editor_row(buf,0,"WEATHER");
        aprs_editor_row(buf,2,"Waiting for an APRS WX");
        aprs_editor_row(buf,3,"report on band A");
        return;
    }
    if (fix) {
        for (unsigned i=0;i<2;++i)
            if (traffic.wx[i].located) aprs_geo_range(&here,&traffic.wx[i].pos,&range[i],&bearing[i]);
        first=traffic.wx[1].located && (!traffic.wx[0].located || range[1]<range[0]);
    }
    unsigned idx=first^(EDITOR->item%EDITOR->items);
    DRIVE->wx_index=(uint8_t)idx;
    const struct wx_report *w=&traffic.wx[idx];
    append(&l,"WX  "); append(&l,w->call); append(&l,"  "); elapsed(&l,(now-w->when)/1000);
    put_line(buf,0,&l);
    wx_value(&l,w->temp," F   "); append(&l," RH "); wx_value(&l,w->humidity,"%");
    put_line(buf,2,&l);
    append(&l,"Wind ");
    if (w->direction>0 && w->direction<=360) number_field(&l,w->direction,3);
    else append(&l,"---");
    append(&l,"/"); wx_value(&l,w->wind<0?WX_MISSING:w->wind,"mph G"); wx_value(&l,w->gust,"");
    put_line(buf,3,&l);
    append(&l,"Rain 1h ");
    if (w->rain>=0) {
        number_field(&l,w->rain/100,1); append(&l,"."); number_field(&l,w->rain%100,2); append(&l," in");
    } else append(&l,"--");
    put_line(buf,4,&l);
    if (w->pressure>0) {
        number_field(&l,w->pressure/10,1); append(&l,"."); number_field(&l,w->pressure%10,1);
        append(&l," hPa"); append(&l,w->trend>0?" rising":w->trend<0?" falling":"");
        put_line(buf,5,&l);
    }
    if (fix && w->located) distance_field(&l,range[idx],bearing[idx]);
    if (EDITOR->items==2) append(&l,"  Dial WX");
    put_line(buf,6,&l);
}

struct repeater {
    uint32_t hz;
    struct aprs_coordinate pos;
    char name[11],mode[3];
};
static const struct repeater directory[]={
#ifdef APRS_PNW_DIRECTORY
#include "pnw_records.inc"
#elif defined(APRS_UI_HOST_TEST)
    {145100000u,{2820000,-7320000},"TEST1","FM"},
    {440200000u,{2821000,-7320000},"TEST2","DV"},
#endif
    {0,{0,0},"",""}
};

static void nearby_page(uint8_t *buf)
{
    struct radio_line l={0};
    struct aprs_coordinate here;
    unsigned n=sizeof directory/sizeof directory[0]-1u;
    aprs_editor_row(buf,0,"NEARBY   WA / OR");
    if (!n) { aprs_editor_row(buf,2,"Build with --repeater-csv"); return; }
    if (!local_position(&here)) { aprs_editor_row(buf,2,"Waiting for GPS"); return; }
    /* Five closest by local planar estimate, then exact range for display.
     * Scaling keeps squared coordinates within 32 bits even far outside PNW. */
    uint32_t best[5]={UINT32_MAX,UINT32_MAX,UINT32_MAX,UINT32_MAX,UINT32_MAX};
    unsigned order[5]={0};
    if (here.latitude<38*60000 || here.latitude>53*60000 ||
        here.longitude< -130*60000 || here.longitude> -112*60000) {
        aprs_editor_row(buf,2,"Outside PNW directory");
        return;
    }
    unsigned filter=DRIVE->near_filter;
    if (filter==3 && !DRIVE->moving) {
        aprs_editor_row(buf,2,"Ahead needs GPS movement");
        aprs_editor_row(buf,6,"QUICK changes filter");
        return;
    }
    int dx=0,dy=0;
    if (filter==3) aprs_geo_offset(DRIVE->course,50,&dx,&dy);
    unsigned found=0;
    for (unsigned i=0;i<n;++i) {
        if ((filter==1 && directory[i].mode[0]!='F') ||
            (filter==2 && directory[i].mode[0]!='D')) continue;
        int x=(directory[i].pos.longitude-here.longitude)/64;
        int y=(directory[i].pos.latitude-here.latitude)/44;
        if (filter==3 && x*dx-y*dy<=0) continue;
        uint32_t score=(uint32_t)(x*x+y*y);
        if (filter==4) {
            unsigned peak=0;
            for (unsigned k=0;k<12;++k) {
                const struct coverage_sample *c=&DRIVE->coverage[k];
                if (c->hz==directory[i].hz && near_cell(c,&here) && c->peak>peak) peak=c->peak;
            }
            if (!peak) continue;
            score=((1023u-peak)<<20) + (score>>11);
        }
        ++found;
        for (unsigned j=0;j<5;++j) if (score<best[j]) {
            for (unsigned k=4;k>j;--k) { best[k]=best[k-1]; order[k]=order[k-1]; }
            best[j]=score; order[j]=i; break;
        }
    }
    static const char *const modes[]={"All","FM","DV","Ahead","Local RSSI"};
    if (!found) {
        aprs_editor_row(buf,2,modes[filter]);
        aprs_editor_row(buf,3,"No matches");
        aprs_editor_row(buf,6,"QUICK changes filter");
        return;
    }
    EDITOR->items=(uint8_t)(found<5?found:5);
    unsigned pick=EDITOR->item%EDITOR->items;
    for (unsigned j=0;j<EDITOR->items;++j) {
        const struct repeater *r=&directory[order[j]];
        unsigned distance,bearing;
        aprs_geo_range(&here,&r->pos,&distance,&bearing);
        append(&l,j==pick?"> ":"  "); append(&l,r->name);
        while (l.len<13) append(&l," ");
        distance_field(&l,distance,bearing);
        put_line(buf,j+2,&l);
    }
    const struct repeater *r=&directory[order[pick]];
    append(&l,r->mode); append(&l," "); frequency(&l,r->hz);
    append(&l," "); append(&l,modes[filter]);
    for (unsigned i=0;i<5;++i)
        if (WATCH->slot[i].hz==r->hz && WATCH->slot[i].seen) {
            append(&l,"  heard "); elapsed(&l,(heard_now()-WATCH->slot[i].last_busy)/1000);
        }
    put_line(buf,0,&l);
}

static void messages_page(uint8_t *buf,uint32_t now)
{
    struct radio_line l={0};
    const struct inbox *box=&DRIVE->inbox;
    unsigned pick,at,k;
    EDITOR->items=box->message[1].from[0]?2:1;
    if (!box->message[0].from[0]) {
        aprs_editor_row(buf,0,"MESSAGES");
        aprs_editor_row(buf,2,aprs_config_configured(&aprs_settings_active()->packet)?
                        "None received":"Configure station first");
        return;
    }
    pick=EDITOR->item%EDITOR->items;
    const struct inbox_message *m=&box->message[pick];
    append(&l,m->from); append(&l,"  "); elapsed(&l,(now-m->when)/1000); append(&l," ago");
    if (EDITOR->items>1) { append(&l,"  "); number_field(&l,pick+1,1); append(&l,"/2"); }
    put_line(buf,0,&l);
    for (at=0,k=2;k<5 && m->text[at];++k) {
        /* Break at a space where the rest does not fit. */
        unsigned n=0,cut;
        while (n<26 && m->text[at+n]) ++n;
        cut=n;
        if (m->text[at+n] && k<4) {
            while (cut && m->text[at+cut]!=' ') --cut;
            if (!cut || n-cut>8) cut=n;
        }
        for (n=0;n<cut;++n) l.text[n]=m->text[at+n];
        l.text[cut]=0;
        put_line(buf,k,&l);
        at+=cut;
        if (m->text[at]==' ') ++at;
    }
    aprs_editor_row(buf,6,EDITOR->items>1?"No ack sent   Dial: other":"No ack sent");
    DRIVE->inbox.unread&=(uint8_t)~(1u<<pick);
}

#ifdef APRS_HEAD_PANEL
static void radio_panel(void);
#endif
static void network_detail(uint8_t *buf)
{
    struct radio_line l={0};
    append(&l,"A busy ");
    if (!DRIVE->rx.percent) append(&l,"--");
    else { number_field(&l,DRIVE->rx.percent-1,1); append(&l,"%"); }
    append(&l,"  last minute");
    put_line(buf,0,&l);
    append(&l,"Far ");
    if (DRIVE->rx.far_call[0]) {
        append(&l,DRIVE->rx.far_call); append(&l," ");
        distance_field(&l,DRIVE->rx.far_km10,360);
    } else append(&l,"--");
    put_line(buf,2,&l);
    for (unsigned j=0;j<3;++j) aprs_editor_row(buf,j+3,DRIVE->rx.routes[j]);
    aprs_editor_row(buf,6,"* used   + more   QUICK");
}

#ifdef APRS_HEAD_PANEL
static void weather_graph(uint8_t *buf)
{
    unsigned index=DRIVE->wx_index;
    (void)buf;
    if (index==2) { radio_panel(); return; }
    const struct wx_graph *g=&DRIVE->rx.graph[index];
    const int16_t *v=DRIVE->graph==1?g->temperature:g->pressure;
    struct adl_builder b;
    struct radio_line l={0};
    int low=30000,high=-30000;
    for (unsigned j=0;j<g->count;++j) if (v[j]!=WX_MISSING) {
        if (v[j]<low) low=v[j];
        if (v[j]>high) high=v[j];
    }
    adl_begin(&b,ADL_RECORD,ADL_SCREEN_PANEL);
    adl_rect(&b,ADL_CLEAR,0,0,PANEL_CONTENT_WIDTH,128);
    adl_rect(&b,ADL_CLEAR,PANEL_CONTENT_WIDTH,0,320-PANEL_CONTENT_WIDTH,14);
    adl_row(&b,6,3,12,0,0);
    if (high<low) append(&l,"No readings");
    else {
        append(&l,DRIVE->graph==1?"F  ":"hPa x10  ");
        wx_value(&l,low," to "); wx_value(&l,high,"");
        for (unsigned i=0;i<g->count;++i) if (v[i]!=WX_MISSING) {
            unsigned h=high==low ? 35u:3u+(unsigned)(v[i]-low)*59u/(unsigned)(high-low);
            adl_rect(&b,ADL_FILL,250-22*i,104-h,15,h);
        }
    }
    adl_text(&b,6,21,264,12,l.text);
    adl_text(&b,6,111,260,12,"Reports    newest >");
    (void)adl_end(&b,0);
}
#endif

static void radio_rows(uint8_t *buf)
{
    struct radio_line l={0};
    uint32_t now=heard_now();
    for (unsigned i=0;i<7;++i) aprs_editor_row(buf,i,"");
    aprs_editor_row(buf,1,"APRS MENU / BACK: STATUS");
    switch (EDITOR->page) {
    case EDITOR_ACTIVITY: {
        EDITOR->items=5;
        const struct watch_slot *picked=&WATCH->slot[EDITOR->item%5];
        append(&l,"G"); number_field(&l,DRIVE->group+1,1); append(&l," QUICK "); append(&l,picked->pinned?"unpin":"pin");
        const char *name=memory_name(picked->hz);
        if (name) { append(&l," "); append(&l,name); }
        else if (picked->seen) { append(&l," peak "); number_field(&l,picked->peak,1); }
        put_line(buf,0,&l);
        for (unsigned i=0;i<5;++i) {
            const struct watch_slot *s=&WATCH->slot[i];
            append(&l,i==EDITOR->item?">":" "); append(&l,s->pinned?"*":" ");
            const char *label=memory_name(s->hz);
            if (label && EDITOR->item!=i) {
                for (unsigned k=0;k<8 && label[k];++k) {
                    char t[2]={label[k],0};
                    append(&l,t);
                }
                while (l.len<10) append(&l," ");
            } else frequency(&l,s->hz);
            append(&l," ");
            for (int j=9;j>=0;--j) {
                char mark[2]={" .+#"[(s->history>>(j*2))&3u],0};
                append(&l,mark);
            }
            append(&l," ");
            if (s->seen) elapsed(&l,(now-s->last_busy)/1000);
            put_line(buf,i+2,&l);
        }
        break;
    }
    case EDITOR_WX: wx_page(buf,now); break;
    case EDITOR_NETWORK:
        if (DRIVE->network) { network_detail(buf); break; }
        append(&l,"RX "); number_field(&l,traffic.total,1);
        append(&l,"  prev min "); number_field(&l,traffic.previous,1);
        put_line(buf,0,&l);
        append(&l,"Direct "); number_field(&l,traffic.direct,1);
        append(&l,"  Via "); number_field(&l,traffic.total-traffic.direct,1);
        put_line(buf,2,&l);
        for (unsigned i=0;i<3;++i) {
            if (!traffic.hops[i].count) continue;
            append(&l,traffic.hops[i].call);
            while (l.len<13) append(&l," ");
            number_field(&l,traffic.hops[i].count,1); append(&l," relayed");
            put_line(buf,i+3,&l);
        }
        append(&l,"Own "); number_field(&l,traffic.own,1); append(&l,"  "); append(&l,traffic.echo);
        put_line(buf,6,&l);
        break;
    case EDITOR_NEARBY: nearby_page(buf); break;
    case EDITOR_MESSAGES: messages_page(buf,now); break;
    }
}

#ifdef APRS_HEAD_PANEL
static void radio_panel(void)
{
    struct adl_builder b;
    adl_begin(&b,ADL_RECORD,ADL_SCREEN_PANEL);
    adl_rect(&b,ADL_CLEAR,0,0,PANEL_CONTENT_WIDTH,128);
    adl_rect(&b,ADL_CLEAR,PANEL_CONTENT_WIDTH,0,320-PANEL_CONTENT_WIDTH,14);
    adl_rect(&b,ADL_FILL,0,0,PANEL_CONTENT_WIDTH,19);
    adl_row(&b,8,4,ADL_STYLE(12,0,1),0,0);
    for (unsigned i=0;i<5;++i) {
        unsigned y=25+20*i;
        unsigned selected=(EDITOR->page==EDITOR_ACTIVITY || EDITOR->page==EDITOR_NEARBY) &&
                          EDITOR->item==i && rd8(0xd1cu+PAGE_HDR+PAGE_COLS*(i+2))=='>';
        if (selected) adl_rect(&b,ADL_FILL,4,y-3,274,17);
        adl_row(&b,9,y,ADL_STYLE(12,0,selected),i+2,0);
    }
    (void)adl_end(&b,0);
}

#endif
#endif
