#include "aprs_editor.h"
#include "../platform/plat.h"
static void row(uint8_t *b,unsigned n,const char *s)
{ unsigned i=0;while(*s && i<PAGE_COLS)b[PAGE_HDR+n*PAGE_COLS+i++]=(uint8_t)*s++;while(i<PAGE_COLS)b[PAGE_HDR+n*PAGE_COLS+i++]=' '; }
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
static const char *const fields[]={"Callsign","SSID","Symbol table","Symbol code","Comment","Path hops","Path 1 call","Path 1 SSID","Path 2 call","Path 2 SSID","Interval seconds","TX band (RX stays A)","Apply RAM only",SAVE_LABEL,"Cancel edits"};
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
    case 11:add(b,0,p->band?"B":"A");break;
    default:break;
    }
}
unsigned aprs_editor_key(struct aprs_editor *s,unsigned key,struct aprs_preferences *p)
{
    unsigned i,length;char *text;
    s->notice[0]=0;
    if(s->page==EDITOR_STATUS){if(key==EDITOR_MENU){s->page=EDITOR_ACTIONS;s->selected=0;}return EDITOR_NONE;}
    if(s->page==EDITOR_DETAILS){
        if(key==EDITOR_BACK || key==EDITOR_MENU){s->page=EDITOR_ACTIONS;s->selected=ACTION_DETAILS;}
        return EDITOR_NONE;
    }
    if(s->page==EDITOR_HEARD || s->page==EDITOR_HEARD_DETAIL){
        if(key==EDITOR_BACK || key==EDITOR_MENU){
            if(s->page==EDITOR_HEARD_DETAIL)s->page=EDITOR_HEARD;
            else{s->page=EDITOR_ACTIONS;s->selected=ACTION_HEARD;}
        }else if(key==EDITOR_QUICK && s->page==EDITOR_HEARD && s->heard_count)
            s->page=EDITOR_HEARD_DETAIL;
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
        }else if(s->page==EDITOR_SETTINGS){s->page=EDITOR_ACTIONS;s->selected=ACTION_SETUP;}
        else s->page=EDITOR_STATUS;
        return EDITOR_NONE;
    }
    if(key!=EDITOR_QUICK)return EDITOR_NONE;
    if(s->page==EDITOR_ACTIONS){
        switch(s->selected){
        case ACTION_SEND:return EDITOR_SEND;
        case ACTION_AUTO:return s->displayed_auto=='D'?EDITOR_DISARM:EDITOR_ARM;
        case ACTION_HEARD:s->page=EDITOR_HEARD;s->selected=0;return EDITOR_NONE;
        case ACTION_DETAILS:s->page=EDITOR_DETAILS;return EDITOR_NONE;
        case ACTION_SETUP:s->page=EDITOR_SETTINGS;s->selected=0;return EDITOR_NONE;
        default:s->page=EDITOR_STATUS;return EDITOR_NONE;
        }
    }
    if(s->page==EDITOR_SETTINGS){
        if(s->selected==12)return EDITOR_APPLY;
        if(s->selected==13)return EDITOR_SAVE;
        if(s->selected==14){s->page=EDITOR_ACTIONS;s->selected=ACTION_SETUP;return EDITOR_REVERT;}
        s->field=s->selected;s->before=*p;s->cursor=0;
        text=field_text(p,s->field,&length);
        for(i=0;i<24;++i)s->text[i]=' ';
        s->text[24]=0;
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
    if(s->page==EDITOR_ACTIONS || s->page==EDITOR_SETTINGS){
        s->selected=(uint8_t)wrap(s->selected,delta,s->page==EDITOR_ACTIONS?ACTION_COUNT:15);return;
    }
    if(s->page==EDITOR_HEARD && s->heard_count)
        s->selected=(uint8_t)wrap(s->selected,delta,s->heard_count);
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
    case 11:p->band=(uint8_t)wrap(p->band,delta,2);break;
    default:break;
    }
}
void aprs_editor_render(struct aprs_editor *s,const struct aprs_preferences *p,unsigned armed,unsigned status,uint8_t *b)
{
    unsigned i,n,start,dirty=status&0x80u;char linebuf[27],v[27];
    status&=0x7fu;
    /* Caller renders only while it owns the qualified Version text page. */
    for(i=0;i<PAGE_LINES;++i)row(b,i,"");
    row(b,1,"APRS MENU / BACK: STATUS");
    if(s->page==EDITOR_ACTIONS){
        const char *items[ACTION_COUNT]={"Beacon now",armed==3?"Clear fault + ARM":armed==2?"Cancel pending beacon":armed?"DISARM automatic TX":"ARM automatic TX","Last Heard","Status details","Station setup","Back to monitor"};
        row(b,0,"APRS MENU");s->displayed_auto=armed==1||armed==2?'D':'A';start=s->selected/4u*4u;
        for(i=0;i<4&&start+i<ACTION_COUNT;++i){n=add(linebuf,0,start+i==s->selected?"> ":"  ");add(linebuf,n,items[start+i]);row(b,i+2,linebuf);}
        row(b,6,"QUICK: SELECT MENU: MONITOR");
    }else if(s->page==EDITOR_SETTINGS){
        row(b,0,status==3?"APRS SETUP / SAVING":status==1&&!dirty?"APRS SETUP / SAVED":status==2&&!dirty?"APRS SETUP / RAM ONLY":"APRS SETUP (DRAFT)");start=s->selected/4u*4u;
        for(i=0;i<4&&start+i<15;++i){
            n=add(linebuf,0,start+i==s->selected?"> ":"  ");
            n=add(linebuf,n,fields[start+i]);value(v,start+i,p);
            if(v[0]){n=add(linebuf,n,": ");add(linebuf,n,v);}row(b,i+2,linebuf);
        }
        row(b,6,"QUICK: EDIT MENU: BACK");
    }else{
        row(b,0,fields[s->field]);field_text((struct aprs_preferences *)p,s->field,&n);
        if(n){row(b,2,s->text);for(i=0;i<26;++i)linebuf[i]=i==s->cursor?'^':' ';linebuf[26]=0;row(b,3,linebuf);row(b,4,"LEFT cursor / RIGHT value");}
        else{value(v,s->field,p);row(b,2,v);row(b,4,"Turn dial to change value");}
        row(b,5,"MENU keeps / BACK cancels");row(b,6,"QUICK: NEXT / DONE");
    }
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
    char source[10], mine[10], hop[10];
    unsigned i, n = 0, at;
    if(length < 15u || !address(frame,7,source))return 0;
    while(n<6u && call[n])mine[n]=call[n],++n;
    if(ssid){mine[n++]='-';if(ssid>=10u)mine[n++]='1';mine[n++]=(char)('0'+ssid%10u);}
    mine[n]=0;
    for(i=0;i<10u && source[i]==mine[i];++i)if(!source[i])break;
    if(i>=10u || source[i]!=mine[i])return 0;
    /* Our source is ours whatever the path says: it never enters Last Heard.
     * Untraced paths carry no H bit, so the repeater may stay unknown. */
    digi[0]=0;
    for(at=14u;!(frame[at-1u]&1u) && at+7u<=length;at+=7u){
        if(!address(frame,at,hop))break;
        if((frame[at+6u]&0x80u) && !alias(hop))for(i=0;i<10u;++i)digi[i]=hop[i];
    }
    return 1;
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
    entry.length=(uint16_t)length;
    entry.packets=1;
    /* Preview APRS UI text after the final AX.25 address and PID. */
    for(i=13;i<length && !(frame[i]&1u);i+=7u){}
    if(i+3u<=length && frame[i+1u]==3u && frame[i+2u]==0xf0u){
        i+=3u;
        entry.has_position=(uint8_t)aprs_geo_position(frame+i,length-i,&entry.position);
        for(;i<length && at<26u;++i){
            unsigned c=frame[i];
            entry.packet[at++]=(char)(c>=32u && c<=126u?c:'.');
        }
    }
    for(i=0;i<heard->count;++i){
        for(n=0;n<sizeof entry.call && heard->entries[i].call[n]==entry.call[n];++n){}
        if(n==sizeof entry.call){
            entry.packets=heard->entries[i].packets;
            if(entry.packets<UINT16_MAX)++entry.packets;
            break;
        }
    }
    n=i<heard->count?2u:1u;
    if(i==heard->count && heard->count<APRS_HEARD_CAPACITY)++heard->count;
    if(i==APRS_HEARD_CAPACITY)--i;
    for(;i>0;--i)heard->entries[i]=heard->entries[i-1];
    heard->entries[0]=entry;
    return (int)n;
}

static unsigned heard_age(char *line, unsigned at, uint32_t seconds)
{
    if(seconds>=86400u)return add(line,num(line,at,seconds/86400u),"d");
    if(seconds>=3600u)return add(line,num(line,at,seconds/3600u),"h");
    if(seconds>=60u)return add(line,num(line,at,seconds/60u),"m");
    return add(line,num(line,at,seconds),"s");
}

void aprs_heard_render(struct aprs_editor *editor, const struct aprs_heard *heard,
                       uint32_t now, const struct aprs_coordinate *from, uint8_t *page)
{
    unsigned i, start=editor->selected/4u*4u;
    char line[27];
    for(i=0;i<PAGE_LINES;++i)row(page,i,"");
    row(page,0,"APRS LAST HEARD");
    row(page,1,"APRS MENU / BACK: STATUS");
    if(!heard->count){row(page,2,"No stations heard");return;}
    if(editor->page==EDITOR_HEARD_DETAIL){
        const struct aprs_heard_entry *entry=&heard->detail;
        unsigned n=add(line,0,entry->call);
        add(line,num(line,add(line,n,"  "),entry->length)," B");
        row(page,2,line);
        n=add(line,heard_age(line,0,(now-entry->time_ms)/1000u)," ago  ");
        add(line,num(line,n,entry->packets),entry->packets==1?" pkt":" pkts");
        row(page,3,line);
        if(entry->has_position && from){
            unsigned range, bearing;
            aprs_geo_range(from,&entry->position,&range,&bearing);
            n=add(line,num(line,0,range/10u),".");
            n=add(line,num(line,n,range%10u)," km");
            if(bearing<360u){
                static const char *const compass[]={"N","NE","E","SE","S","SW","W","NW"};
                n=add(line,num(line,add(line,n,"  "),bearing)," T ");
                add(line,n,compass[((bearing+22u)/45u)%8u]);
            }
            row(page,4,line);
        }else row(page,4,entry->has_position?"GPS wait":"No packet position");
        row(page,5,entry->packet);
        row(page,6,"BACK: STATION LIST");
        return;
    }
    for(i=0;i<4u && start+i<heard->count;++i){
        const struct aprs_heard_entry *entry=&heard->entries[start+i];
        unsigned n=add(line,0,start+i==editor->selected?"> ":"  ");
        n=add(line,n,entry->call);
        n=add(line,n,"  ");
        heard_age(line,n,(now-entry->time_ms)/1000u);
        row(page,i+2u,line);
    }
    row(page,6,"QUICK: DETAILS");
}
