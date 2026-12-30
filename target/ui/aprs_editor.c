#include "aprs_editor.h"
#include "home_key.h"
#ifdef APRS_F_LAYOUT
#include "f_codec.h"
#endif
#include "../aprs_channel.h"
#include "../ais.h"
#include "../platform/plat.h"
static void row(uint8_t *b,unsigned n,const char *s)
{ unsigned i=0;while(*s && i<PAGE_COLS)b[PAGE_HDR+n*PAGE_COLS+i++]=(uint8_t)*s++;while(i<PAGE_COLS)b[PAGE_HDR+n*PAGE_COLS+i++]=' '; }
void aprs_editor_row(uint8_t *b,unsigned n,const char *s){row(b,n,s);}
static unsigned add(char *b,unsigned n,const char *s)
{while(*s && n<26)b[n++]=*s++;b[n]=0;return n;}
static unsigned num(char *b,unsigned n,uint32_t v)
{char d[10];unsigned k=0;do{d[k++]=(char)('0'+v%10);v/=10;}while(v);while(k&&n<26)b[n++]=d[--k];b[n]=0;return n;}
void aprs_editor_notice(struct aprs_editor *s,const char *text)
{unsigned i=0;while(*text&&i<26)s->notice[i++]=*text++;s->notice[i]=0;}
void aprs_editor_init(struct aprs_editor *s)
{unsigned i;for(i=0;i<sizeof *s;++i)((uint8_t *)s)[i]=0;s->magic=APRS_EDITOR_MAGIC;}
static unsigned wrap(unsigned value,int delta,unsigned count)
{int n=(int)value+delta;while(n<0)n+=(int)count;return (unsigned)n%count;}
static char *field_text(struct aprs_preferences *p,unsigned f,unsigned *length)
{
    *length=6;
    if(f==0)return p->packet.source.call;
    if(f==6)return p->packet.path[0].call;
    if(f==8)return p->packet.path[1].call;
    if(f==4){*length=24;return p->packet.comment;}
    *length=0;return 0;
}
#ifdef APRS_STORAGE_ENABLE
#define SAVE_LABEL "Save & apply"
#else
#define SAVE_LABEL "Apply RAM (no persistence)"
#endif
static const char *const fields[FIELD_COUNT]={"Callsign","SSID","Symbol table","Symbol code","Comment","Path hops","Path 1 call","Path 1 SSID","Path 2 call","Path 2 SSID","Interval","Last Heard","Apply RAM only",SAVE_LABEL,"Cancel edits","Status details","Radar","APRS channel",
    "Activity", "Weather", "Network", "Nearby repeaters", "Messages", "Radar view", "List order", "SmartBeacon",
#ifdef APRS_F_LAYOUT
    "Swap keys",
#endif
    "Home key"};
/* Only offer the last row when another supported position exists. */
static unsigned field_count(void)
{
    unsigned key;
    for (key = 1; key <= APRS_HOME_KEY_MAX; ++key)
        if (home_key_code(key)) return FIELD_COUNT;
    return FIELD_HOME_KEY;
}

static char home_state(const struct aprs_editor *s, unsigned key)
{
    if (key > APRS_HOME_KEY_MAX || !(s->home_seen & (1u << key))) return '?';
    return s->home_blank & (1u << key) ? '+' : 'X';
}

static void home_value(char *b, unsigned key, const struct aprs_editor *s)
{
    unsigned n = num(b, add(b, 0, "F-"), home_key_page(key));
    n = num(b, add(b, n, "/"), home_key_column(key) + 1u);
#ifdef APRS_F_LAYOUT
    (void)s;
#else
    char state = home_state(s, key);
#ifdef APRS_F_SWAP
    add(b, n, !key ? " restore" : state == 'X' ? " swap" : state == '+' ? " free" : " unseen");
#else
    add(b, n, state == 'X' ? " in use" : state == '+' ? " free" : " unseen");
#endif
#endif
}

#ifdef APRS_F_LAYOUT
/* Names identify sources on the normal bank, before stock mode filtering.
 * text[0] is zero before the first choice and then holds slot + 1. */
static const char *const names[F_LAYOUT_SLOTS] = {
    "V/M", "CALL", "MW", "SCAN", "MONI", "SKIP", "DTMF", "VOICE",
    "LOW", "GPS", "DUP", "TONE", "REC", "SCOPE", "APRS"
};
static void slot_line(uint8_t *b, unsigned index, const char *prefix, unsigned slot, unsigned source)
{
    char line[27];
    unsigned n = num(line, add(line, 0, prefix), 1u + slot / 5u);
    n = num(line, add(line, n, "/"), 1u + slot % 5u);
    add(line, add(line, n, "  "), names[source]);
    row(b, index, line);
}
static void layout_render(const struct aprs_editor *s, uint8_t *b)
{
    uint8_t map[F_LAYOUT_SLOTS];
    unsigned slot = s->cursor, first = (unsigned char)s->text[0];
    row(b, 0, first ? "Swap keys / second" : "Swap keys / first");
    if (!first && slot == F_LAYOUT_SLOTS) {
        row(b, 2, "Restore stock order");
        row(b, 3, "MW F-1/3     APRS F-3/5");
        row(b, 5, "OK to review reset");
        row(b, 6, "BACK cancels");
    } else if (slot >= F_LAYOUT_SLOTS || first > F_LAYOUT_SLOTS || !f_unpack(map, s->layout)) {
        row(b, 2, "Invalid layout");
        row(b, 6, "BACK cancels");
    } else if (!first) {
        slot_line(b, 2, "> F-", slot, map[slot]);
        row(b, 4, "Dial to browse all keys");
        row(b, 5, "OK picks the first key");
        row(b, 6, "BACK cancels");
    } else {
        --first;
        slot_line(b, 2, "  F-", first, map[first]);
        slot_line(b, 3, "> F-", slot, map[slot]);
        if (slot == first) {
            row(b, 5, "Dial to choose second key");
            row(b, 6, "BACK changes first key");
        } else {
            slot_line(b, 4, "New F-", first, map[slot]);
            slot_line(b, 5, "New F-", slot, map[first]);
            row(b, 6, "OK stages / BACK reselects");
        }
    }
}
static int stage_order(struct aprs_editor *s, unsigned a, unsigned b)
{
    uint8_t map[F_LAYOUT_SLOTS];
    if (a == F_LAYOUT_SLOTS && b == F_LAYOUT_SLOTS) f_layout_reset(map);
    else {
        if (!f_unpack(map, s->layout)) return 0;
        if (a == F_LAYOUT_NONE) a = f_layout_dest(map, 14u);
        if (!f_layout_swap(map, a, b)) return 0;
    }
    if (!f_pack(s->layout, map)) return 0;
    s->home_key = (uint8_t)((f_layout_dest(map, 14u) + 1u) % F_LAYOUT_SLOTS);
    return 1;
}
static void layout_key(struct aprs_editor *s, unsigned key)
{
    unsigned first = (unsigned char)s->text[0];
    if (key == EDITOR_BACK) {
        if (first) {
            s->cursor = (uint8_t)(first - 1u);
            s->text[0] = 0;
            return;
        }
        s->selected = FIELD_LAYOUT;
    } else if (key == EDITOR_QUICK || key == EDITOR_MENU) {
        if (first > F_LAYOUT_SLOTS || s->cursor >= F_LAYOUT_SLOTS + !first) return;
        if (!first && s->cursor < F_LAYOUT_SLOTS) {
            s->text[0] = (char)(s->cursor + 1u);
            return;
        }
        if (first == s->cursor + 1u) return;
        if (!stage_order(s, first ? first - 1u : F_LAYOUT_SLOTS, s->cursor)) return;
        aprs_editor_notice(s, first ? "Keys swapped. Save all?" : "Restore order. Save all?");
        s->selected = FIELD_SAVE;
    } else return;
    s->page = EDITOR_SETTINGS;
}
#endif

static void value(char *b,unsigned f,const struct aprs_preferences *p)
{
    unsigned n=0;b[0]=0;
    switch(f){
    case 0:add(b,0,p->packet.source.call);break;
    case 1:num(b,0,p->packet.source.ssid);break;
    case 2:b[0]=(char)p->packet.table;b[1]=0;break;
    case 3:b[0]=(char)p->packet.symbol;b[1]=0;break;
    case 4:add(b,0,p->packet.comment);break;
    case 5:num(b,0,p->packet.path_count);break;
    case 6:add(b,0,p->packet.path[0].call);break;
    case 7:num(b,0,p->packet.path[0].ssid);break;
    case 8:add(b,0,p->packet.path[1].call);break;
    case 9:num(b,0,p->packet.path[1].ssid);break;
    case 10:n=num(b,0,p->interval_s);add(b,n,"s");break;
    case FIELD_SMART:add(b,0,aprs_pref_smart(p)?"On":"Off");break;

    default:break;
    }
}
unsigned aprs_editor_key(struct aprs_editor *s,unsigned key,struct aprs_preferences *p)
{
    unsigned i,length;char *text;
    s->notice[0]=0;
    if(s->page==EDITOR_ACTIONS || s->page==EDITOR_HEARD){s->page=EDITOR_STATUS;s->selected=0;}
    if (s->page >= EDITOR_ACTIVITY) {
        if (key == EDITOR_BACK || key == EDITOR_MENU) {
            s->selected=(uint8_t)(FIELD_ACTIVITY+s->page-EDITOR_ACTIVITY);
            s->page=EDITOR_SETTINGS;
        }
        return EDITOR_NONE;
    }
    if (s->page == EDITOR_CHANNEL || s->page == EDITOR_RADAR) {
        if (key == EDITOR_BACK || key == EDITOR_MENU) {
            s->selected = s->page == EDITOR_CHANNEL ? FIELD_CHANNEL : FIELD_RADAR;
            s->page = EDITOR_SETTINGS;
        } else if (key == EDITOR_QUICK) {
            if (s->page == EDITOR_CHANNEL) return EDITOR_SET_CHANNEL;
            if (s->radar_valid) {
                s->radar_detail = 1;
                s->page = EDITOR_HEARD_DETAIL;
            }
        }
        return EDITOR_NONE;
    }
    if(s->page==EDITOR_STATUS){
        /* BACK on the main page is stock's: it leaves APRS. */
        if(key==EDITOR_MENU){s->page=EDITOR_SETTINGS;s->selected=0;return EDITOR_NONE;}
        if(key==EDITOR_AUTO_BUTTON)s->selected=MAIN_AUTO;
        else if(key==EDITOR_BEACON_BUTTON)s->selected=MAIN_SEND;
        else if(key!=EDITOR_QUICK)return EDITOR_NONE;
        /* Buttons act on what they showed, never a fresh toggle. */
        if(s->selected==MAIN_AUTO)return s->displayed_auto=='D'?EDITOR_DISARM:s->displayed_auto=='A'?EDITOR_ARM:EDITOR_NONE;
        if(s->selected==MAIN_SEND)return s->displayed_beacon=='N'?EDITOR_SEND:s->displayed_beacon=='C'?EDITOR_DISARM:EDITOR_NONE;
        if(s->selected<MAIN_COUNT(s))s->page=EDITOR_HEARD_DETAIL; /* caller snapshots the entry */
        return EDITOR_NONE;
    }
    if(s->page==EDITOR_DETAILS || s->page==EDITOR_HEARD_DETAIL){
        if(key==EDITOR_BACK || key==EDITOR_MENU){
            if(s->page==EDITOR_DETAILS){s->page=EDITOR_SETTINGS;s->selected=FIELD_STATUS;}
            else if (s->radar_detail) { s->radar_detail=0; s->page=EDITOR_RADAR; }
            else s->page=EDITOR_STATUS;
        }
        return EDITOR_NONE;
    }
#ifdef APRS_F_LAYOUT
    if (s->page == EDITOR_VALUE && s->field == FIELD_LAYOUT) {
        layout_key(s, key);
        return EDITOR_NONE;
    }
#endif
    if (s->page == EDITOR_VALUE && s->field == FIELD_HOME_KEY) {
        if (key == EDITOR_BACK) {
            s->selected = FIELD_HOME_KEY;
        } else if (key == EDITOR_MENU || key == EDITOR_QUICK) {
            if (!home_key_code(s->cursor)) return EDITOR_NONE;
#ifndef APRS_F_SWAP
            if (home_state(s, s->cursor) == 'X') return EDITOR_NONE;
#endif
            /* Choosing a destination is not permission to save unrelated drafts.
             * Put the actual Save command under the cursor for confirmation. */
#ifdef APRS_F_LAYOUT
            if (!stage_order(s, F_LAYOUT_NONE, s->cursor ? s->cursor - 1u : 14u)) return EDITOR_NONE;
#else
            s->home_key = s->cursor;
#endif
            s->selected = FIELD_SAVE;
            unsigned n = num(s->notice, add(s->notice, 0, "Pin APRS F-"), home_key_page(s->cursor));
            n = num(s->notice, add(s->notice, n, "/"), home_key_column(s->cursor)+1);
#ifdef APRS_STORAGE_ENABLE
            add(s->notice, n, "  Save all?");
#else
            add(s->notice, n, "  RAM only");
#endif
        } else return EDITOR_NONE;
        s->page = EDITOR_SETTINGS;
        return EDITOR_NONE;
    }
    if(key==EDITOR_BACK || key==EDITOR_MENU){
        if(s->page==EDITOR_VALUE){
            if(key==EDITOR_BACK)*p=s->before;
            else if((text=field_text(p,s->field,&length))!=0){
                unsigned end=length;while(end&&s->text[end-1]==' ')--end;
                for(i=0;i<length;++i)text[i]=i<end?s->text[i]:0;
                text[length]=0;
            }
            s->page=EDITOR_SETTINGS;s->selected=s->field;
        }else{s->page=EDITOR_STATUS;s->selected=MAIN_AUTO;}
        return EDITOR_NONE;
    }
    if(key!=EDITOR_QUICK)return EDITOR_NONE;
    if(s->page==EDITOR_SETTINGS){
        if (s->selected >= field_count()) return EDITOR_NONE;
        if(s->selected==FIELD_LAST_HEARD){s->page=EDITOR_STATUS;s->selected=MAIN_AUTO;return EDITOR_NONE;}
        if(s->selected==FIELD_APPLY)return EDITOR_APPLY;
        if(s->selected==FIELD_SAVE)return EDITOR_SAVE;
        if(s->selected==FIELD_CANCEL){s->page=EDITOR_STATUS;s->selected=MAIN_AUTO;return EDITOR_REVERT;}
        if (s->selected==FIELD_ORIENTATION) return EDITOR_ORIENTATION;
        if (s->selected==FIELD_ORDER) return EDITOR_ORDER;
        if (s->selected >= FIELD_ACTIVITY && s->selected <= FIELD_MESSAGES) {
            s->page=(uint8_t)(EDITOR_ACTIVITY+s->selected-FIELD_ACTIVITY);
            s->item=0;
            s->items=1;
            return EDITOR_NONE;
        }
        if (s->selected == FIELD_RADAR) {
            s->page = EDITOR_RADAR;
            s->zoom = s->auto_range = 1;
            s->contact = s->radar_valid = 0;
            return EDITOR_NONE;
        }
        if (s->selected == FIELD_CHANNEL) { s->page=EDITOR_CHANNEL; return EDITOR_NONE; }
        if(s->selected==FIELD_STATUS){s->page=EDITOR_DETAILS;return EDITOR_NONE;}
        s->field=s->selected;s->before=*p;s->cursor=0;
        if (s->field == FIELD_HOME_KEY) s->cursor = s->home_key;
        text=field_text(p,s->field,&length);
        for(i=0;i<24;++i)s->text[i]=' ';
        s->text[24]=0;
#ifdef APRS_F_LAYOUT
        if (s->field == FIELD_LAYOUT) s->text[0] = 0;
#endif
        if(text){unsigned ended=0;for(i=0;i<length;++i){if(!text[i])ended=1;s->text[i]=ended?' ':text[i];}}
        s->page=EDITOR_VALUE;return EDITOR_NONE;
    }
    text=field_text(p,s->field,&length);(void)text;
    if(length)s->cursor=(uint8_t)wrap(s->cursor,1,length);
    else{s->page=EDITOR_SETTINGS;s->selected=s->field;}
    return EDITOR_NONE;
}
void aprs_editor_dial(struct aprs_editor *s,unsigned dial,int delta,struct aprs_preferences *p)
{
    unsigned length;char *text;
    if(delta>16)delta=16;
    if(delta< -16)delta= -16;
    if(!delta)return;
    s->notice[0]=0;
    if (s->page >= EDITOR_ACTIVITY) {
        if (s->items) s->item=(uint8_t)wrap(s->item,delta,s->items);
        return;
    }
    if (s->page == EDITOR_CHANNEL) {
        s->channel = (uint8_t)wrap(s->channel, delta, APRS_CHANNELS);
        return;
    }
    if (s->page == EDITOR_RADAR) {
        if (!dial) { s->auto_range = 0; s->zoom = (uint8_t)wrap(s->zoom, delta, 5); }
        else if (s->visible) s->contact = (uint8_t)wrap(s->contact, delta, s->visible);
        s->radar_valid = 0;
        return;
    }
    if(s->page==EDITOR_STATUS || s->page==EDITOR_SETTINGS){
        s->selected=(uint8_t)wrap(s->selected,delta,s->page==EDITOR_STATUS?MAIN_COUNT(s):field_count());return;
    }
    if(s->page!=EDITOR_VALUE)return;
    text=field_text(p,s->field,&length);(void)text;
    if(length){
        if(!dial)s->cursor=(uint8_t)wrap(s->cursor,delta,length);
        else if(s->field==4)s->text[s->cursor]=(char)(32u+wrap((unsigned char)s->text[s->cursor]-32u,delta,95));
        else{
            static const char alphabet[]=" ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
            unsigned k=0;while(k<sizeof alphabet-1&&alphabet[k]!=s->text[s->cursor])++k;
            s->text[s->cursor]=alphabet[wrap(k<sizeof alphabet-1?k:0,delta,sizeof alphabet-1)];
        }
        return;
    }
    switch(s->field){
    case 1:p->packet.source.ssid=(uint8_t)wrap(p->packet.source.ssid,delta,16);break;
    case 2:p->packet.table=(uint8_t)(33u+wrap(p->packet.table-33u,delta,94));break;
    case 3:p->packet.symbol=(uint8_t)(33u+wrap(p->packet.symbol-33u,delta,94));break;
    case 5:p->packet.path_count=(uint8_t)wrap(p->packet.path_count,delta,3);break;
    case 7:p->packet.path[0].ssid=(uint8_t)wrap(p->packet.path[0].ssid,delta,16);break;
    case 9:p->packet.path[1].ssid=(uint8_t)wrap(p->packet.path[1].ssid,delta,16);break;
    case 10:{int v=(int)p->interval_s+delta*30;if(v<60)v=60;if(v>3600)v=3600;p->interval_s=(uint16_t)v;break;}
#ifdef APRS_F_LAYOUT
    case FIELD_LAYOUT:
        s->cursor = (uint8_t)wrap(s->cursor, delta, F_LAYOUT_SLOTS + !s->text[0]);
        break;
#endif
    case FIELD_HOME_KEY: {
        int step = delta > 0 ? 1 : -1;
        while (delta) {
            /* Slot 0 is always supported. Skip gaps in qualified mappings. */
            do s->cursor = (uint8_t)wrap(s->cursor, step, APRS_HOME_KEY_MAX + 1u);
            while (!home_key_code(s->cursor));
            delta -= step;
        }
        break;
    }
    case FIELD_SMART:if(delta&1)p->band^=APRS_PREF_SMART;break;

    default:break;
    }
}
void aprs_editor_render(struct aprs_editor *s,const struct aprs_preferences *p,unsigned armed,unsigned status,uint8_t *b)
{
    unsigned i,n,start,dirty=status&0x80u;char linebuf[27],v[27];
    status&=0x7fu;(void)armed;
    /* Caller renders only while it owns the qualified Version text page.
     * Row 1 is the transport's binding marker; the panel never draws it. */
    for(i=0;i<PAGE_LINES;++i)row(b,i,"");
    row(b,1,"APRS MENU / BACK: STATUS");
    if (s->page == EDITOR_CHANNEL) {
        char title[27];
        aprs_title(title,s->channel);
        row(b,0,s->notice[0] ? s->notice : title);
        row(b,2,aprs_profiles[s->channel].name);
        row(b,3,aprs_tx_allowed(s->channel) ? "Bell 202" : "RX only");
        row(b,5,"Dial to browse");
        row(b,6,"QUICK to select");
        return;
    }
    if(s->page==EDITOR_SETTINGS){
        row(b,0,s->notice[0]?s->notice:status==3?"SETTINGS   saving...":dirty?"SETTINGS   unsaved edits":
            status==2?"SETTINGS   RAM only":"SETTINGS");
        start=s->selected-s->selected%EDITOR_LIST_ROWS;
        for(i=0;i<EDITOR_LIST_ROWS&&start+i<field_count();++i){
            n=add(linebuf,0,start+i==s->selected?"> ":"  ");
            n=add(linebuf,n,fields[start+i]);value(v,start+i,p);
            if(start+i==FIELD_HOME_KEY)home_value(v,s->home_key,s);
            if(start+i==FIELD_ORIENTATION)add(v,0,s->heading_up?"Track up":"North up");
            if(start+i==FIELD_ORDER)add(v,0,s->nearest?"Nearest":"Newest");
            if(start+i==FIELD_MESSAGES && s->unread)add(v,num(v,0,s->unread)," new");
            if(v[0]){while(n<14u)linebuf[n++]=' ';linebuf[n]=0;add(linebuf,n,v);}row(b,i+2,linebuf);
        }
        return;
    }
#ifdef APRS_F_LAYOUT
    if (s->field == FIELD_LAYOUT) {
        layout_render(s, b);
        return;
    }
#endif
    if (s->field == FIELD_HOME_KEY) {
        unsigned page = home_key_page(s->cursor);
        char state = home_state(s, s->cursor);
        row(b,0,"APRS Home key");
        /* Panel rows 2 and 3 share the same origin for field and caret. */
        for (i = 0; i < 5; ++i) {
            unsigned slot = (page - 1u) * 5u + i + 1u;
            linebuf[5*i] = (char)('1' + i);
            linebuf[5*i+1] = '=';
            linebuf[5*i+2] = home_state(s, slot == 15u ? 0u : slot);
            linebuf[5*i+3] = linebuf[5*i+4] = ' ';
        }
        linebuf[25] = 0;
        row(b,2,linebuf);
        n = 5u * home_key_column(s->cursor);
        for (i = 0; i < n; ++i) linebuf[i] = ' ';
        add(linebuf,n,"^^^");
        row(b,3,linebuf);
        home_value(v,s->cursor,s);
        row(b,4,v);
#ifdef APRS_F_LAYOUT
        uint8_t map[F_LAYOUT_SLOTS];
        (void)state;
        if (s->cursor < F_LAYOUT_SLOTS && f_unpack(map, s->layout)) {
            unsigned slot = s->cursor ? s->cursor - 1u : 14u;
            unsigned from = f_layout_dest(map, 14u);
            if (slot == from) row(b,5,"APRS already here");
            else slot_line(b, 5, "New F-", from, map[slot]);
        } else row(b,5,"Invalid layout");
        row(b,6,"Save then restart radio");
#elif defined(APRS_F_SWAP)
        /* Source names identify the normal row before mode filtering. */
        static const char *const source[] = {"", "V/M", "CALL", "MW", "SCAN", "MONI",
            "SKIP", "DTMF", "VOICE", "LOW", "GPS", "DUP", "TONE", "REC", "SCOPE"};
        (void)state;
        if (s->cursor && s->cursor < sizeof source / sizeof *source) {
            n = add(linebuf, 0, source[s->cursor]);
            add(linebuf, n, " moves to F-3/5");
            row(b,5,linebuf);
        } else row(b,5,"Restore stock order? OK");
        row(b,6,"Save then restart radio");
#else
        row(b,5,state == 'X' ? "Dial to a free key or BACK" :
                state == '?' ? "Unseen: QUICK to review" : "QUICK to review pin");
        row(b,6,"+ free  X used  ? unseen");
#endif
        return;
    }
    row(b,0,fields[s->field]);field_text((struct aprs_preferences *)p,s->field,&n);
    if(n){row(b,2,s->text);for(i=0;i<26;++i)linebuf[i]=i==s->cursor?'^':' ';linebuf[26]=0;row(b,3,linebuf);row(b,4,"LEFT cursor / RIGHT value");}
    else{value(v,s->field,p);row(b,2,v);row(b,4,"Turn dial to change value");}
    row(b,5,"MENU keeps / BACK cancels");row(b,6,"QUICK: NEXT / DONE");
    if(s->notice[0])row(b,5,s->notice);
}

/* AX.25 address at frame+at as CALL or CALL-SSID; 0 when malformed. */
static unsigned address(const uint8_t *frame, unsigned at, char out[10])
{
    unsigned i, n = 0, ssid;
    for(i=at;i<at+6u && frame[i]!=0x40u;++i){
        unsigned c=frame[i]>>1;
        if((frame[i]&1u) || !((c>='A' && c<='Z') || (c>='0' && c<='9')))return 0;
        out[n++]=(char)c;
    }
    if(!n)return 0;
    while(i<at+6u)if(frame[i++]!=0x40u)return 0;
    ssid=(frame[at+6u]>>1)&15u;
    if(ssid){
        out[n++]='-';
        if(ssid>=10u)out[n++]='1';
        out[n++]=(char)('0'+ssid%10u);
    }
    out[n]=0;
    return n;
}

/* Generic path aliases a digipeater marks as used (new-N paradigm); the
 * station that repeated the frame is the named entry before them. */
static int alias(const char *call)
{
    static const char *const names[] = {"WIDE", "RELAY", "TRACE", "TEMP", "ECHO", "GATE"};
    unsigned i, k;
    for (i = 0; i < sizeof names / sizeof names[0]; ++i) {
        for (k = 0; names[i][k] && call[k] == names[i][k]; ++k) {}
        if (!names[i][k]) return 1;
    }
    return 0;
}

int aprs_heard_own(const uint8_t *frame, unsigned length, const char *call, unsigned ssid, char digi[10])
{
    char source[10], mine[10];
    unsigned i, n = 0;
    if(length < 15u || !address(frame,7,source))return 0;
    while(n<6u && call[n])mine[n]=call[n],++n;
    if(ssid){mine[n++]='-';if(ssid>=10u)mine[n++]='1';mine[n++]=(char)('0'+ssid%10u);}
    mine[n]=0;
    for(i=0;i<10u && source[i]==mine[i];++i)if(!source[i])break;
    if(i>=10u || source[i]!=mine[i])return 0;
    /* Our source is ours whatever the path says: it never enters Last Heard.
     * Untraced paths carry no H bit, so the repeater may stay unknown. */
    aprs_last_hop(frame,length,digi);
    return 1;
}

unsigned aprs_last_hop(const uint8_t *frame,unsigned length,char digi[10])
{
    char hop[10]={0};
    unsigned i,at,used=0;
    digi[0]=0;
    if (length<14u) return 0;
    for(at=14u;!(frame[at-1u]&1u) && at+7u<=length;at+=7u){
        if(!address(frame,at,hop))break;
        if (frame[at+6u]&0x80u) {
            used=1;
            if (!alias(hop)) for(i=0;i<10u;++i)digi[i]=hop[i];
        }
    }
    return used;
}

static int same_entry(const struct aprs_heard_entry *a, const struct aprs_heard_entry *b)
{
    unsigned n;
    if(a->object!=b->object)return 0;
    for(n=0;n<sizeof a->call;++n){
        if(a->call[n]!=b->call[n])return 0;
        if(!a->call[n])return 1;
    }
    return 1;
}
static void drop(struct aprs_heard *heard, unsigned i)
{
    for(;i+1u<heard->count;++i)heard->entries[i]=heard->entries[i+1u];
    --heard->count;
}
uint32_t aprs_heard_position_age(const struct aprs_heard_entry *e, uint32_t now)
{
    return now-e->time_ms+((((e->time_ms>>16)-e->position_at)&127u)<<16);
}
/* Put entry at `front`, replacing its older record or the oldest one. */
static int insert(struct aprs_heard *heard, struct aprs_heard_entry *entry, unsigned front)
{
    unsigned i;
    int result=1;
    for(i=0;i<heard->count;++i){
        const struct aprs_heard_entry *old=&heard->entries[i];
        if(!same_entry(old,entry))continue;
        entry->packets=old->packets<APRS_HEARD_PACKETS_MAX?(old->packets+1u)&0x7fffu:APRS_HEARD_PACKETS_MAX;
        /* A status or message must not erase where the station is. */
        if(!entry->has_position && old->has_position &&
           aprs_heard_position_age(old,entry->time_ms)<APRS_HEARD_POSITION_MS){
            entry->has_position=1;
            entry->position=old->position;
            entry->position_at=old->position_at;
            if(old->motion==255)entry->motion=255;
        }
        result=2;
        break;
    }
    if(i==heard->count){
        if(heard->count<APRS_HEARD_CAPACITY)++heard->count;
        else --i;
    }
    for(;i>front;--i)heard->entries[i]=heard->entries[i-1u];
    heard->entries[front]=*entry;
    return result;
}

int aprs_heard_object(struct aprs_heard *heard, const uint8_t *frame, unsigned length, uint32_t now)
{
    struct aprs_heard_entry entry={0};
    struct aprs_report report;
    unsigned i,n,live,objects=0,oldest=0,known=0,ais;
    char sender[10];
    if(length<15u || !address(frame,7,sender))return 0;
    for(i=13;i<length && !(frame[i]&1u);i+=7u){}
    if(i+3u>=length || frame[i+1u]!=3u || frame[i+2u]!=0xf0u)return 0;
    ais=ais_frame(frame,length)!=0;     /* no sending station beside them, so ships may fill the list */
    frame+=i+3u;
    n=length-i-3u;
    if(!aprs_geo_object(frame,n,entry.call,&live,&report))return 0;
    entry.object=1;
    for(i=0;i<heard->count;++i){
        if(!heard->entries[i].object)continue;
        ++objects;
        oldest=i;
        if(same_entry(&heard->entries[i],&entry)){
            known=1;
            if(!live){drop(heard,i);return 0;}
        }
    }
    if(!live)return 0;
    if(!known && !ais && objects>=APRS_HEARD_OBJECTS)drop(heard,oldest);
    entry.time_ms=now;
    entry.length=length&511u;
    entry.packets=1;
    entry.has_position=1;
    entry.position=report.position;
    entry.position_at=(now>>16)&127u;
    entry.speed_knots=report.speed_knots&1023u;
    if(report.weather)entry.motion=255;
    else if(report.course && report.speed_knots)
        entry.motion=(uint8_t)(report.course%360u/2u+1u);
    /* "sender comment" */
    for(i=0;sender[i];++i)entry.packet[i]=sender[i];
    if(report.text_length)entry.packet[i++]=' ';
    for(n=0;n<report.text_length && i<26u;++n){
        unsigned c=frame[report.text+n];
        entry.packet[i++]=(char)(c>=32u && c<=126u?c:'.');
    }
    return insert(heard,&entry,heard->count && !ais?1u:0u);
}

int aprs_heard_add(struct aprs_heard *heard, const uint8_t *frame, unsigned length, uint32_t now)
{
    struct aprs_heard_entry entry = {0};
    unsigned i, n = 0, ssid, at = 0;
    if(length < 15u)return 0;
    for(i=7;i<13u && frame[i]!=0x40u;++i){
        unsigned c=frame[i]>>1;
        if((frame[i]&1u) || !((c>='A' && c<='Z') || (c>='0' && c<='9')))return 0;
        entry.call[n++]=(char)c;
    }
    if(!n)return 0;
    while(i<13u)if(frame[i++]!=0x40u)return 0;
    ssid=(frame[13]>>1)&15u;
    if(ssid){
        entry.call[n++]='-';
        if(ssid>=10u)entry.call[n++]='1';
        entry.call[n]=(char)('0'+ssid%10u);
    }
    entry.time_ms=now;
    entry.length=length&511u;
    entry.packets=1;
    /* Preview APRS UI text after the final AX.25 address and PID. */
    for(i=13;i<length && !(frame[i]&1u);i+=7u){}
    for (unsigned path=20; path<=i && path<length; path+=7)
        if (frame[path]&0x80u) entry.repeated=1;
    if(i+3u<=length && frame[i+1u]==3u && frame[i+2u]==0xf0u){
        i+=3u;
        if(i<length){
            struct aprs_report report;
            unsigned end=length;
            entry.has_position=aprs_geo_report(frame,frame+i,length-i,&report)!=0;
            entry.position=report.position;
            entry.position_at=(now>>16)&127u;
            entry.mic=report.mic&15u;
            entry.speed_knots=(report.speed_knots>1023u?1023u:report.speed_knots)&1023u;
            if(report.weather)entry.motion=255;
            else if(report.course && report.speed_knots)
                entry.motion=(uint8_t)(report.course%360u/2u+1u);
            /* Mic-E position bytes are not text: preview its comment. */
            if(report.text){i+=report.text;end=i+report.text_length;}
            length=end;
        }
        for(;i<length && at<26u;++i){
            unsigned c=frame[i];
            entry.packet[at++]=(char)(c>=32u && c<=126u?c:'.');
        }
    }
    return insert(heard,&entry,0);
}

static unsigned heard_age(char *line, unsigned at, uint32_t seconds)
{
    if(seconds>=86400u)return add(line,num(line,at,seconds/86400u),"d");
    if(seconds>=3600u)return add(line,num(line,at,seconds/3600u),"h");
    if(seconds>=60u)return add(line,num(line,at,seconds/60u),"m");
    return add(line,num(line,at,seconds),"s");
}

void aprs_heard_speed(char out[10], const struct aprs_heard_entry *entry, unsigned km)
{
    char line[27];
    unsigned i, n;
    out[0]=0;
    if(!entry->speed_knots)return;
    n=num(line,0,(entry->speed_knots*(km?1852u:1151u)+500u)/1000u);
    add(line,n,km?" km/h":" mph");
    for(i=0;i<9u && line[i];++i)out[i]=line[i];
    out[i]=0;
}

static const char *const compass[]={"N","NE","E","SE","S","SW","W","NW"};
static const char *const mic_status[]={"","Off duty","En route","In service","Returning",
    "Committed","Special","Priority","EMERGENCY","Custom 0","Custom 1","Custom 2","Custom 3",
    "Custom 4","Custom 5","Custom 6"};

void aprs_heard_render(struct aprs_editor *editor, const struct aprs_heard *heard,
                       uint32_t now, const struct aprs_coordinate *from, unsigned km, uint8_t *page)
{
    const struct aprs_heard_entry *entry=&heard->detail;
    char line[27];
    unsigned i, n;
    (void)editor;
    for(i=0;i<PAGE_LINES;++i)row(page,i,"");
    row(page,1,"APRS MENU / BACK: STATUS");
    n=add(line,0,entry->call);
    add(line,num(line,add(line,n,"  "),entry->length)," B");
    row(page,0,line);
    n=add(line,heard_age(line,0,(now-entry->time_ms)/1000u)," ago  ");
    add(line,num(line,n,entry->packets),entry->packets==1?" pkt":" pkts");
    row(page,2,line);
    if(entry->has_position && from){
        unsigned range, bearing;
        aprs_geo_range(from,&entry->position,&range,&bearing);
        range=aprs_view_distance(range,km);
        n=add(line,num(line,0,range/10u),".");
        n=add(line,num(line,n,range%10u),km?" km":" mi");
        if(bearing<360u){
            n=add(line,num(line,add(line,n,"  "),bearing)," T ");
            n=add(line,n,compass[((bearing+22u)/45u)%8u]);
        }
        if(((entry->time_ms>>16)&127u)!=entry->position_at){  /* later packets had none */
            n=add(line,n,"  ");
            add(line,heard_age(line,n,aprs_heard_position_age(entry,now)/1000u)," old");
        }
        row(page,3,line);
    }else row(page,3,entry->has_position?"GPS wait":"No packet position");
    row(page,4,entry->packet);
    if(entry->speed_knots){
        char speed[10];
        aprs_heard_speed(speed,entry,km);
        n=add(line,0,speed);
        if(entry->motion && entry->motion!=255){
            unsigned course=(entry->motion-1u)*2u;
            n=add(line,num(line,add(line,n,"  "),course)," T ");
            add(line,n,compass[((course+22u)/45u)%8u]);
        }
        row(page,5,line);
    }
    row(page,6,entry->object?"Object / item":mic_status[entry->mic]);
}
