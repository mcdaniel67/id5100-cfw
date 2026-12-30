#include "journal.h"
int aprs_journal_load(struct aprs_journal *s,const struct aprs_store_io *io,void *ctx,struct aprs_preferences *p)
{
    uint8_t other[APRS_RECORD_BYTES];
    struct aprs_preferences a,b;
    uint32_t sa=0,sb=0;int va,vb;
    s->io=io;s->ctx=ctx;s->seq=0;s->slot=255;s->phase=STORE_IDLE;s->waiting=0;
    va=io->read(ctx,0,s->record) && aprs_preferences_decode(s->record,&a,&sa);
    vb=io->read(ctx,1,other) && aprs_preferences_decode(other,&b,&sb);
    if(!va && !vb) return 0;
    /* Ambiguous half-range/equal differing generations fail closed. */
    if(va && vb && ((sa-sb)==0x80000000u || (sa==sb && !aprs_preferences_equal(&a,&b)))) return 0;
    if(vb && (!va || (int32_t)(sb-sa)>0)) {
        unsigned i;
        /* Keep the validated bytes for fields outside the preferences ABI. */
        for(i=0;i<APRS_RECORD_BYTES;++i) s->record[i]=other[i];
        *p=b;s->seq=sb;s->slot=1;
    }
    else { *p=a;s->seq=sa;s->slot=0; }
    return 1;
}
int aprs_journal_begin(struct aprs_journal *s,const struct aprs_preferences *p,uint32_t now)
{
    if(!s->io || !aprs_preferences_valid(p) || (s->phase!=STORE_IDLE && s->phase!=STORE_DONE && s->phase!=STORE_ERROR)) return 0;
    s->target=s->slot==0?1:0;s->offset=0;s->waiting=0;s->started=now;
    aprs_preferences_encode(s->record,p,s->seq+1u);s->phase=STORE_ERASE;return 1;
}
static void fail(struct aprs_journal *s) { s->io->finish(s->ctx);s->phase=STORE_ERROR; }
void aprs_journal_step(struct aprs_journal *s,uint32_t now)
{
    int result;
    if(s->phase==STORE_IDLE || s->phase==STORE_DONE || s->phase==STORE_ERROR) return;
    if(s->waiting) {
        result=s->io->poll(s->ctx);
        if(result<0 || (uint32_t)(now-s->started)>2000u) { fail(s);return; }
        if(!result) return;
        s->waiting=0;
        if(s->phase==STORE_ERASE) s->phase=STORE_WRITE;
        else if(s->phase==STORE_WRITE) {
            s->offset=(uint8_t)(s->offset+8u);
            if(s->offset==APRS_RECORD_BYTES) s->phase=STORE_VERIFY;
        }
        return;
    }
    if(s->phase==STORE_ERASE) result=s->io->erase(s->ctx,s->target);
    else if(s->phase==STORE_WRITE)
        result=s->io->program8(s->ctx,s->target,s->offset,s->record+s->offset);
    else {
        uint8_t check[APRS_RECORD_BYTES]; unsigned i;
        s->io->finish(s->ctx);
        if(!s->io->read(s->ctx,s->target,check)) { fail(s);return; }
        for(i=0;i<APRS_RECORD_BYTES;++i) if(check[i]!=s->record[i]) { fail(s);return; }
        s->seq++;s->slot=s->target;s->phase=STORE_DONE;return;
    }
    if(!result) { fail(s);return; }
    s->waiting=1;s->started=now;
}
