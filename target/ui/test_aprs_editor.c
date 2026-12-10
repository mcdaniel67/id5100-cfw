#include "aprs_editor.h"
#include "../platform/plat.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
/* AX.25 address field: six shifted characters, then SSID byte. */
static unsigned ax25(uint8_t *out, const char *call, unsigned ssid, unsigned repeated, unsigned last)
{
    unsigned i, n=(unsigned)strlen(call);
    for(i=0;i<6u;++i)out[i]=(uint8_t)((i<n?call[i]:' ')<<1);
    out[6]=(uint8_t)(0x60u|ssid<<1|(repeated?0x80u:0u)|(last?1u:0u));
    return 7;
}
static void test_own(void)
{
    uint8_t f[64];
    char digi[10]={0};
    struct aprs_heard heard={0};
    unsigned n=0;
    n+=ax25(f+n,"APRS",0,0,0);
    n+=ax25(f+n,"NI7O",9,0,0);
    n+=ax25(f+n,"W7ACC",10,1,0);     /* repeated by W7ACC-10 */
    n+=ax25(f+n,"WIDE2",1,0,1);      /* not yet used */
    f[n++]=3;f[n++]=0xf0;memcpy(f+n,"!4740.00N/12200.00W>",20);n+=20;
    assert(aprs_heard_own(f,n,"NI7O",9,digi) && !strcmp(digi,"W7ACC-10"));
    assert(!aprs_heard_own(f,n,"NI7O",7,digi));          /* different SSID */
    assert(!aprs_heard_own(f,n,"NI7OX",9,digi));         /* different call */
    f[20]&=(uint8_t)~0x80u;                              /* untraced: ours, repeater unknown */
    assert(aprs_heard_own(f,n,"NI7O",9,digi) && !digi[0]);
    f[20]|=0x80u; f[27]|=0x80u;                          /* traced DIGI*,WIDE2*: the named digi */
    assert(aprs_heard_own(f,n,"NI7O",9,digi) && !strcmp(digi,"W7ACC-10"));
    {   /* fill-in digi: W7XYZ-1*,WIDE1*,WIDE2-1 reports W7XYZ-1, not the alias */
        uint8_t g[64]; unsigned m=0;
        m+=ax25(g+m,"APRS",0,0,0); m+=ax25(g+m,"NI7O",9,0,0);
        m+=ax25(g+m,"W7XYZ",1,1,0); m+=ax25(g+m,"WIDE1",0,1,0); m+=ax25(g+m,"WIDE2",1,0,1);
        g[m++]=3;g[m++]=0xf0;g[m++]='>';
        assert(aprs_heard_own(g,m,"NI7O",9,digi) && !strcmp(digi,"W7XYZ-1"));
    }
    assert(aprs_heard_add(&heard,f,n,1000)==1 && aprs_heard_add(&heard,f,n,2000)==2);
    assert(heard.count==1 && heard.entries[0].packets==2);
    f[8]=0x01; assert(!aprs_heard_own(f,n,"NI7O",9,digi) && aprs_heard_add(&heard,f,n,3000)==0);
}

static void test_heard(void)
{
    struct aprs_heard heard = {0};
    uint8_t frame[22] = {0};
    unsigned i;
    for(i=7;i<13u;++i)frame[i]=(uint8_t)(' '<<1);
    frame[7]=(uint8_t)('A'<<1);
    frame[13]=31u;
    frame[14]=3u;
    frame[15]=0xf0u;
    memcpy(frame+16,"!test",6);
    aprs_heard_add(&heard,frame,sizeof frame,1000);
    assert(heard.count==1 && strcmp(heard.entries[0].call,"A-15")==0);
    assert(strcmp(heard.entries[0].packet,"!test.")==0);
    frame[7]=(uint8_t)('B'<<1);
    aprs_heard_add(&heard,frame,sizeof frame,2000);
    frame[7]=(uint8_t)('A'<<1);
    aprs_heard_add(&heard,frame,sizeof frame,3000);
    assert(heard.count==2 && heard.entries[0].time_ms==3000);
    assert(heard.entries[0].packets==2 && heard.entries[1].packets==1);
    heard.entries[0].packets=UINT16_MAX;
    aprs_heard_add(&heard,frame,sizeof frame,3000);
    assert(heard.entries[0].packets==UINT16_MAX);
    for(i=0;i<APRS_HEARD_CAPACITY;++i){
        frame[7]=(uint8_t)(('C'+i)<<1);
        aprs_heard_add(&heard,frame,sizeof frame,4000u+i);
    }
    assert(heard.count==APRS_HEARD_CAPACITY);
    assert(heard.entries[APRS_HEARD_CAPACITY-1].time_ms==4000);
}

static void test_station_range(void)
{
    struct aprs_coordinate from = {0, 0}, to;
    unsigned km10, bearing;
    const uint8_t north[] = "!0100.00N/00000.00E>";
    const uint8_t west[] = "@010000z0000.00N/00100.00W>";
    const uint8_t ambiguous[] = "!0100.  N/00000.00E>";
    const uint8_t invalid[] = "!9060.00N/18100.00E>";
    uint8_t compressed[] = "!/!!!!!!!!>   ";
    unsigned i, x = 180u * 190463u, y = 90u * 380926u;
    assert(aprs_geo_position(north,sizeof north-1,&to));
    aprs_geo_range(&from,&to,&km10,&bearing);
    assert(km10==1112 && bearing==0);
    assert(aprs_geo_position(west,sizeof west-1,&to));
    aprs_geo_range(&from,&to,&km10,&bearing);
    assert(km10==1112 && bearing==270);
    assert(!aprs_geo_position(ambiguous,sizeof ambiguous-1,&to));
    assert(!aprs_geo_position(invalid,sizeof invalid-1,&to));
    assert(!aprs_geo_position(north,10,&to));
    for(i=4;i>0;--i){
        compressed[i+1]=(uint8_t)(33u+y%91u); y/=91u;
        compressed[i+5]=(uint8_t)(33u+x%91u); x/=91u;
    }
    assert(aprs_geo_position(compressed,sizeof compressed-1,&to));
    assert(to.latitude==0 && to.longitude==0);
    aprs_geo_range(&from,&to,&km10,&bearing);
    assert(!km10 && bearing==360);
    from.longitude=10740000; to.longitude=-10740000;
    aprs_geo_range(&from,&to,&km10,&bearing);
    assert(km10==2224 && bearing==90);
    from.longitude=0; to.longitude=10800000;
    aprs_geo_range(&from,&to,&km10,&bearing);
    assert(km10>=200140 && km10<=200170 && bearing==360);
}

int main(void)
{
    struct aprs_editor s;struct aprs_preferences p;
    struct {uint32_t before;uint8_t page[PAGE_BYTES];uint32_t after;} b={0x12345678,{0},0x87654321};
    unsigned i;test_station_range();test_heard();test_own();aprs_editor_init(&s);aprs_preferences_default(&p);
    /* Main list: Beacon now, Auto TX, two stations, Settings, Status. */
    s.heard_count=2;
    assert(aprs_editor_key(&s,EDITOR_QUICK,&p)==EDITOR_SEND); /* row 0: never an automatic arm */
    assert(aprs_editor_key(&s,EDITOR_BACK,&p)==EDITOR_NONE&&s.page==EDITOR_STATUS); /* BACK is stock's */
    aprs_editor_dial(&s,0,1,&p);assert(s.selected==MAIN_AUTO);
    s.displayed_auto=0;assert(aprs_editor_key(&s,EDITOR_QUICK,&p)==EDITOR_NONE); /* no label, no command */
    assert(!strcmp(aprs_editor_auto_label(&s,0),"Auto TX: OFF"));assert(aprs_editor_key(&s,EDITOR_QUICK,&p)==EDITOR_ARM);
    assert(!strcmp(aprs_editor_auto_label(&s,1),"Auto TX: ON"));assert(aprs_editor_key(&s,EDITOR_QUICK,&p)==EDITOR_DISARM);
    (void)aprs_editor_auto_label(&s,2);assert(aprs_editor_key(&s,EDITOR_QUICK,&p)==EDITOR_DISARM);
    (void)aprs_editor_auto_label(&s,3);
    assert(aprs_editor_key(&s,EDITOR_QUICK,&p)==EDITOR_ARM); /* a faulted runner is re-armed, not disarmed */
    s.selected=MAIN_STATIONS+1;aprs_editor_key(&s,EDITOR_QUICK,&p);assert(s.page==EDITOR_HEARD_DETAIL);
    aprs_editor_key(&s,EDITOR_BACK,&p);assert(s.page==EDITOR_STATUS&&s.selected==MAIN_STATIONS+1);
    s.selected=(uint8_t)MAIN_STATUS(&s);aprs_editor_key(&s,EDITOR_QUICK,&p);assert(s.page==EDITOR_DETAILS);
    assert(aprs_editor_key(&s,EDITOR_QUICK,&p)==EDITOR_NONE&&s.page==EDITOR_DETAILS);
    aprs_editor_key(&s,EDITOR_BACK,&p);assert(s.page==EDITOR_STATUS&&s.selected==MAIN_STATUS(&s));
    aprs_editor_dial(&s,0,1,&p);assert(s.selected==0); /* wraps to Beacon now */
    aprs_editor_dial(&s,0,-1,&p);assert(s.selected==MAIN_STATUS(&s));
    s.selected=(uint8_t)MAIN_SETTINGS(&s);aprs_editor_key(&s,EDITOR_QUICK,&p);assert(s.page==EDITOR_SETTINGS);
    aprs_editor_key(&s,EDITOR_BACK,&p);assert(s.page==EDITOR_STATUS&&s.selected==MAIN_SETTINGS(&s));
    aprs_editor_key(&s,EDITOR_MENU,&p);assert(s.page==EDITOR_SETTINGS&&s.selected==0); /* MENU: settings */
    /* Settings: five rows, no help row, title says unsaved edits. */
    aprs_editor_render(&s,&p,0,0x80u,b.page);
    assert(!memcmp(b.page+PAGE_HDR,"SETTINGS   unsaved edits",24));
    assert(!memcmp(b.page+PAGE_HDR+PAGE_COLS*6,"  Comment",9));
    s.selected=FIELD_UNITS;aprs_editor_render(&s,&p,0,0,b.page);
    assert(!memcmp(b.page+PAGE_HDR,"SETTINGS ",9)&&!memcmp(b.page+PAGE_HDR+PAGE_COLS*4,"> Distance    miles",19));
    aprs_editor_key(&s,EDITOR_QUICK,&p);aprs_editor_dial(&s,1,1,&p);assert(aprs_pref_km(&p)&&!aprs_pref_band(&p));
    aprs_editor_key(&s,EDITOR_QUICK,&p);assert(s.page==EDITOR_SETTINGS);
    s.selected=11;aprs_editor_key(&s,EDITOR_QUICK,&p);aprs_editor_dial(&s,1,-1,&p);assert(aprs_pref_km(&p)&&aprs_pref_band(&p));
    aprs_editor_key(&s,EDITOR_BACK,&p);assert(aprs_pref_km(&p)&&!aprs_pref_band(&p)); /* cancel keeps units */
    p.band=0;
    s.selected=10;aprs_editor_key(&s,EDITOR_QUICK,&p);aprs_editor_dial(&s,1,1,&p);assert(p.interval_s==210);
    aprs_editor_key(&s,EDITOR_BACK,&p);assert(p.interval_s==180&&s.page==EDITOR_SETTINGS);
    s.selected=0;aprs_editor_key(&s,EDITOR_QUICK,&p);aprs_editor_dial(&s,1,1,&p);
    aprs_editor_key(&s,EDITOR_MENU,&p);assert(p.packet.source.call[0]=='O'); /* edit buffer committed */
    s.selected=1;aprs_editor_key(&s,EDITOR_QUICK,&p);aprs_editor_dial(&s,1,16,&p);assert(p.packet.source.ssid==9);
    aprs_editor_key(&s,EDITOR_QUICK,&p);assert(s.page==EDITOR_SETTINGS);
    s.selected=FIELD_APPLY;assert(aprs_editor_key(&s,EDITOR_QUICK,&p)==EDITOR_APPLY);
    s.selected=FIELD_SAVE;assert(aprs_editor_key(&s,EDITOR_QUICK,&p)==EDITOR_SAVE);
    s.selected=FIELD_CANCEL;assert(aprs_editor_key(&s,EDITOR_QUICK,&p)==EDITOR_REVERT&&s.page==EDITOR_STATUS);
    for(i=0;i<10000;++i){
        if(i%13==0)aprs_editor_key(&s,EDITOR_MENU,&p);
        else if(i%7==0)aprs_editor_key(&s,EDITOR_QUICK,&p);
        else aprs_editor_dial(&s,i%2,(i%5)-2,&p);
        aprs_editor_render(&s,&p,i%3,0,b.page);
        assert(b.before==0x12345678&&b.after==0x87654321);
    }
    puts("APRS editor: main list, displayed Auto TX, settings rows and units, draft edit/cancel, bounds and fixed-page guards passed");return 0;
}
