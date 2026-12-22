#include "aprs_packet.h"

static void zero(void *p, unsigned n)
{ unsigned i; for (i=0; i<n; ++i) ((uint8_t *)p)[i]=0; }
void aprs_config_default(struct aprs_config *c)
{
    /* Copy bounded literals without reading past their terminators. */
    static const struct aprs_config defaults = {
        {"NOCALL",0}, {"AP5100",0}, {{"WIDE1",1},{"WIDE2",1}},
        "", 1, '/', '>', 0
    };
    const uint8_t *p=(const uint8_t *)&defaults;
    unsigned i;
    for (i=0; i<sizeof *c; ++i) ((uint8_t *)c)[i]=p[i];
}
static int coord_ok(const uint8_t *p, unsigned max, char a, char b)
{
    unsigned minute=((unsigned)p[1]<<8)|p[2];
    return (p[3]==(uint8_t)a || p[3]==(uint8_t)b) && p[0]<=max &&
           minute<60000u && (p[0]<max || minute==0) && (p[0] || minute);
}
static int call_ok(const struct aprs_call *c)
{
    unsigned i, n=0;
    if (c->ssid>15 || c->call[6]) return 0;
    for (i=0; i<6; ++i) {
        unsigned ch=(uint8_t)c->call[i];
        if (!ch) break;
        if (!((ch>='A' && ch<='Z') || (ch>='0' && ch<='9'))) return 0;
        ++n;
    }
    return n!=0;
}
int aprs_config_valid(const struct aprs_config *c)
{
    unsigned i;
    if (!call_ok(&c->source) || !call_ok(&c->destination) || c->path_count>2 ||
        c->table<33 || c->table>126 || c->symbol<33 || c->symbol>126 ||
        c->no_fix_manual>1 || c->comment[24]) return 0;
    for (i=0; i<c->path_count; ++i) if (!call_ok(&c->path[i])) return 0;
    for (i=0; i<24 && c->comment[i]; ++i)
        if ((uint8_t)c->comment[i]<32 || (uint8_t)c->comment[i]>126) return 0;
    return 1;
}
int aprs_call_configured(const struct aprs_call *c)
{
    static const char placeholder[] = "NOCALL";
    unsigned i;
    if (!call_ok(c)) return 0;
    for (i=0; i<6; ++i) if (c->call[i] != placeholder[i]) return 1;
    return 0;
}
int aprs_config_configured(const struct aprs_config *c)
{
    return aprs_config_valid(c) && aprs_call_configured(&c->source);
}
static int put(struct aprs_packet *p, unsigned ch)
{
    if (p->frame_len>=APRS_FRAME_MAX) return 0;
    p->frame[p->frame_len++]=(uint8_t)ch;
    return 1;
}
static void number(struct aprs_packet *p, uint32_t v, unsigned width)
{
    char text[6]; unsigned i;
    for (i=0; i<width; ++i) { text[i]=(char)('0'+v%10); v/=10; }
    while (i) put(p, (unsigned)text[--i]);
}
static void coord(struct aprs_packet *p, const uint8_t *c, unsigned width)
{
    unsigned minutes=(((unsigned)c[1]<<8)|c[2])+5u;
    unsigned hundredths=minutes/10u, deg=c[0];
    if (hundredths==6000u) { hundredths=0; ++deg; }
    number(p,deg,width); number(p,hundredths/100u,2); put(p,'.');
    number(p,hundredths%100u,2); put(p,c[3]);
}
static void address(struct aprs_packet *p, const struct aprs_call *c, unsigned flags)
{
    unsigned i, end=0;
    for (i=0; i<6; ++i) {
        unsigned ch=(uint8_t)c->call[i];
        if (!ch) end=1;
        put(p,(end ? ' ' : ch)<<1);
    }
    put(p,0x60u | ((unsigned)c->ssid<<1) | flags);
}
uint16_t aprs_crc16(const uint8_t *data, unsigned n)
{
    uint16_t c=0xffff; unsigned i,j;
    for (i=0;i<n;++i) { c^=data[i]; for(j=0;j<8;++j) c=(uint16_t)((c>>1)^((c&1)?0x8408:0)); }
    return (uint16_t)(c^0xffff);
}
static int emit(struct aprs_packet *p, unsigned bit, unsigned *level)
{
    unsigned index=p->symbol_count;
    if (index>=APRS_SYMBOL_MAX) return 0;
    if (!bit) *level^=1u;
    if (*level) p->packed[index>>3]|=(uint8_t)(1u<<(index&7u));
    ++p->symbol_count;
    return 1;
}
static int flag(struct aprs_packet *p, unsigned *level)
{ unsigned i; for(i=0;i<8;++i) if(!emit(p,(0x7eu>>i)&1u,level)) return 0; return 1; }
/* FCS, 40 opening flags, bit stuffing, NRZI and 3 closing flags; shared by
 * every frame kind so they are encoded identically. */
static int finish(struct aprs_packet *p)
{
    uint16_t crc; unsigned i,j,ones=0,level=1;
    if (p->frame_len>APRS_FRAME_MAX-2) goto full;
    crc=aprs_crc16(p->frame,p->frame_len); put(p,crc&255); put(p,crc>>8);
    for(i=0;i<40;++i) if(!flag(p,&level)) goto full;
    for(i=0;i<p->frame_len;++i) for(j=0;j<8;++j) {
        unsigned bit=(p->frame[i]>>j)&1u;
        if(!emit(p,bit,&level)) goto full;
        if(bit) { if(++ones==5) { if(!emit(p,0,&level)) goto full; ones=0; } }
        else ones=0;
    }
    for(i=0;i<3;++i) if(!flag(p,&level)) goto full;
    return 1;
full:
    p->frame_len=0; p->symbol_count=0; p->verdict=APRS_PACKET_FULL; return 0;
}
unsigned aprs_position_verdict(const struct aprs_input *in, unsigned policy, unsigned *manual)
{
    uint32_t aux=0; unsigned i,live;
    *manual=0;
    if (policy>1) return APRS_BAD_CONFIG;
    for(i=8;i<12;++i) aux=(aux<<8)|in->record[i];
    if (!coord_ok(in->record,90,'N','S') || !coord_ok(in->record+4,180,'E','W') ||
        aux==0x7fffffffu || in->state>3) return APRS_BAD_CONTAINER;
    live=in->state==3 && (in->mode==2 || in->mode==3) &&
         in->age_slot!=0xff && !(in->age_hi==0xff && in->age_lo==0xff);
    if (live) return APRS_ALLOWED;
    *manual=1;
    if (!policy) return APRS_NO_FIX;
    for(i=0;i<12;++i) if(in->record[i]!=in->configured[i]) return APRS_MANUAL_MISMATCH;
    return APRS_ALLOWED;
}
int aprs_packet_build(const struct aprs_input *in, const struct aprs_config *c,
                      struct aprs_packet *p)
{
    return aprs_packet_build_moving(in,c,0,0,p);
}
int aprs_packet_build_moving(const struct aprs_input *in, const struct aprs_config *c,
                             unsigned course, unsigned knots, struct aprs_packet *p)
{
    uint32_t aux=0; unsigned i,manual;
    zero(p,sizeof *p);
    if (!aprs_config_configured(c)) { p->verdict=APRS_BAD_CONFIG; return 0; }
    p->verdict=(uint8_t)aprs_position_verdict(in,c->no_fix_manual,&manual);
    p->manual=(uint8_t)manual;
    if (p->verdict==APRS_BAD_CONTAINER || p->verdict==APRS_BAD_CONFIG) return 0;
    for(i=8;i<12;++i) aux=(aux<<8)|in->record[i];
    address(p,&c->destination,0x80);
    address(p,&c->source,c->path_count ? 0 : 1);
    for(i=0;i<c->path_count;++i) address(p,&c->path[i],i+1==c->path_count ? 1 : 0);
    put(p,3); put(p,0xf0); put(p,'!'); coord(p,in->record,2);
    put(p,c->table); coord(p,in->record+4,3); put(p,c->symbol);
    if (course && course<=360u && knots && knots<=999u) {
        number(p,course,3); put(p,'/'); number(p,knots,3);
    }
    /* /A= is unsigned feet. Negative/out-of-range altitude is omitted. */
    if (aux<=9999990u) {
        put(p,'/'); put(p,'A'); put(p,'='); number(p,(aux+5u)/10u,6);
    }
    if (c->comment[0]) { put(p,' '); for(i=0;i<24 && c->comment[i];++i) put(p,c->comment[i]); }
    if (p->manual) { static const char label[]=" NOFIX"; for(i=0;i<6;++i) put(p,label[i]); }
    if (!finish(p)) return 0;
    return p->verdict==APRS_ALLOWED;
}
/* Addressed-message frame (aprs_message.c builds and validates `info`): the
 * same header, FCS, flags, stuffing and NRZI as the position frame. */
int aprs_info_frame_build(const struct aprs_config *c, const struct aprs_call *source,
                          const uint8_t *info, unsigned info_len, struct aprs_packet *p)
{
    unsigned i;
    zero(p,sizeof *p);
    p->verdict=APRS_BAD_CONFIG;
    if (!aprs_config_configured(c) || !aprs_call_configured(source) || !info_len) return 0;
    address(p,&c->destination,0x80);
    address(p,source,c->path_count ? 0 : 1);
    for(i=0;i<c->path_count;++i) address(p,&c->path[i],i+1==c->path_count ? 1 : 0);
    put(p,3); put(p,0xf0);
    for(i=0;i<info_len;++i) if(!put(p,info[i])) { p->frame_len=0; p->verdict=APRS_PACKET_FULL; return 0; }
    p->verdict=APRS_ALLOWED;
    return finish(p);
}
