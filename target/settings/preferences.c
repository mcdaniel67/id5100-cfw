#include "preferences.h"
static void be16(uint8_t *p, unsigned n) { p[0]=(uint8_t)(n>>8);p[1]=(uint8_t)n; }
static void be32(uint8_t *p, uint32_t n) { be16(p,n>>16);be16(p+2,n); }
static uint32_t u32(const uint8_t *p) { return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3]; }
static unsigned u16(const uint8_t *p) { return (unsigned)p[0]<<8|p[1]; }
void aprs_preferences_default(struct aprs_preferences *p)
{ aprs_config_default(&p->packet);p->band=0;p->interval_s=180; }
int aprs_preferences_valid(const struct aprs_preferences *p)
{
    return p->interval_s>=APRS_PREFS_MIN_INTERVAL &&
        p->interval_s<=APRS_PREFS_MAX_INTERVAL && !p->packet.no_fix_manual &&
        p->packet.destination.ssid==0 &&
        aprs_config_valid(&p->packet);
}
int aprs_preferences_equal(const struct aprs_preferences *a, const struct aprs_preferences *b)
{
    unsigned i;
    const uint8_t *x=(const uint8_t *)&a->packet,*y=(const uint8_t *)&b->packet;
    for(i=0;i<sizeof a->packet;++i) if(x[i]!=y[i]) return 0;
    return a->band==b->band && a->interval_s==b->interval_s;
}
void aprs_preferences_encode(uint8_t out[APRS_RECORD_BYTES], const struct aprs_preferences *p, uint32_t seq)
{
    unsigned i;
    /* Packet config consists exclusively of byte fields; do not serialize C
     * padding or target-endian uint16s. Record schema 1 has 64 payload bytes. */
    for(i=0;i<APRS_RECORD_BYTES;++i) out[i]=0;
    be32(out,0x41505331u);be16(out+4,1);be16(out+6,APRS_RECORD_BYTES);be32(out+8,seq);
    for(i=0;i<sizeof p->packet;++i) out[12+i]=((const uint8_t *)&p->packet)[i];
    /* Bytes 76 (km) and 77 (SmartBeaconing) came later; older builds ignore
     * them and keep miles and the fixed interval. */
    out[73]=(uint8_t)aprs_pref_band(p);be16(out+74,p->interval_s);out[76]=(uint8_t)aprs_pref_km(p);out[77]=(uint8_t)aprs_pref_smart(p);
    /* Older builds ignore this and the bytes runtime.c adds: 79 (high channel bits), 80-90 (origin), 91 (remote), 92 (Home key). */
    out[78]=(uint8_t)(p->band&APRS_PREF_RESUME_BITS);
    be16(out+116,aprs_crc16(out,116));
    be32(out+120,0x444f4e45u);be32(out+124,seq); /* committed in final 8-byte write */
}
int aprs_preferences_decode(const uint8_t in[APRS_RECORD_BYTES], struct aprs_preferences *p,uint32_t *seq)
{
    unsigned i;
    if(u32(in)!=0x41505331u || u16(in+4)!=1 || u16(in+6)!=APRS_RECORD_BYTES ||
       u32(in+120)!=0x444f4e45u || u32(in+124)!=u32(in+8) ||
       u16(in+116)!=aprs_crc16(in,116) || in[118] || in[119]) return 0;
    for(i=0;i<sizeof p->packet;++i) ((uint8_t *)&p->packet)[i]=in[12+i];
    if(in[73]>1u || in[76]>1u || in[77]>1u) return 0;
    p->band=(uint8_t)(in[73] | (in[76]?APRS_PREF_KM:0u) | (in[77]?APRS_PREF_SMART:0u) | (in[78]&APRS_PREF_RESUME_BITS));p->interval_s=(uint16_t)u16(in+74);*seq=u32(in+8);
    return aprs_preferences_valid(p);
}
void aprs_origin_encode(uint8_t r[APRS_RECORD_BYTES], const uint8_t origin[APRS_ORIGIN_BYTES])
{
    unsigned i;
    for(i=0;i<APRS_ORIGIN_BYTES;++i) r[80+i]=origin[i];
    be16(r+116,aprs_crc16(r,116));
}
void aprs_origin_decode(const uint8_t r[APRS_RECORD_BYTES], uint8_t origin[APRS_ORIGIN_BYTES])
{ unsigned i; for(i=0;i<APRS_ORIGIN_BYTES;++i) origin[i]=r[80+i]; }
typedef char packet_wire_size[(sizeof(struct aprs_config)==61u)?1:-1];
