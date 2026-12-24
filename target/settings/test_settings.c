#include "runtime.h"
#include "../ui/aprs_editor.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
uint8_t aprs_ui_test_ram[0x20000] __attribute__((aligned(4)));
static uint8_t flash[2][8192];
static int remaining=-1,failed,never_ready,corrupt_verify,healthy=1;
static unsigned erases,programs;
static int read_slot(void *ctx,unsigned slot,uint8_t *out)
{(void)ctx;assert(slot<2);memcpy(out,flash[slot],128);if(corrupt_verify)out[31]^=1;return 1;}
static int erase_slot(void *ctx,unsigned slot)
{(void)ctx;assert(slot<2);memset(flash[slot],255,8192);++erases;return 1;}
static int program(void *ctx,unsigned slot,unsigned offset,const uint8_t *bytes)
{
    unsigned i;(void)ctx;assert(slot<2&&offset<=120&&offset%8==0);++programs;
    for(i=0;i<8;++i){if(remaining==0){failed=1;break;}if(remaining>0)--remaining;flash[slot][offset+i]&=bytes[i];}
    return 1;
}
static int poll(void *ctx){(void)ctx;return failed?-1:never_ready?0:1;}
static void finish(void *ctx){(void)ctx;}
static const struct aprs_store_io io={read_slot,erase_slot,program,poll,finish};
const struct aprs_store_io *aprs_dataflash_io(void){return &io;}
void *aprs_dataflash_context(void){return 0;}
int aprs_dataflash_safe(void){return healthy;}
static void fresh(void)
{memset(flash,255,sizeof flash);memset(aprs_ui_test_ram,0,sizeof aprs_ui_test_ram);remaining=-1;failed=never_ready=corrupt_verify=0;healthy=1;erases=programs=0;}
static void run(struct aprs_journal *s)
{unsigned i;for(i=0;i<100&&s->phase!=STORE_DONE&&s->phase!=STORE_ERROR;++i)aprs_journal_step(s,i*10);assert(i<100);}
static void codec(void)
{
    struct aprs_preferences a,b;uint8_t data[128];uint32_t seq;unsigned i;
    aprs_preferences_default(&a);assert(aprs_preferences_valid(&a));
    assert(!strcmp(a.packet.source.call,"NOCALL")&&!a.packet.source.ssid&&!a.packet.comment[0]);
    assert(!aprs_config_configured(&a.packet)&&!aprs_call_configured(&a.packet.source));
    a.interval_s=3600;a.band=1;aprs_preferences_encode(data,&a,0xffffffffu);
    assert(aprs_preferences_decode(data,&b,&seq)&&seq==0xffffffffu&&aprs_preferences_equal(&a,&b));
    for(i=0;i<128;++i){data[i]^=1;assert(!aprs_preferences_decode(data,&b,&seq));data[i]^=1;}
    b=a;b.interval_s=59;assert(!aprs_preferences_valid(&b));b=a;b.packet.destination.ssid=1;assert(!aprs_preferences_valid(&b));
    /* km rides in record byte 76; byte 73 keeps only the TX band older builds expect. */
    b=a;b.band=APRS_PREF_TX_B|APRS_PREF_KM;assert(aprs_preferences_valid(&b));aprs_preferences_encode(data,&b,7);
    assert(data[73]==1&&data[76]==1&&aprs_preferences_decode(data,&b,&seq)&&aprs_pref_km(&b)&&aprs_pref_band(&b));
    a.band=1;aprs_preferences_encode(data,&a,7);assert(data[76]==0&&aprs_preferences_decode(data,&b,&seq)&&!aprs_pref_km(&b));
    b=a;b.band=APRS_PREF_SMART;aprs_preferences_encode(data,&b,7);assert(data[77]==1&&!data[73]&&!data[76]);
    assert(aprs_preferences_decode(data,&b,&seq)&&aprs_pref_smart(&b)&&!aprs_pref_km(&b)&&!aprs_pref_band(&b));
    b=a;b.packet.source.ssid=16;assert(!aprs_preferences_valid(&b));b=a;b.packet.path_count=3;assert(!aprs_preferences_valid(&b));
    b=a;memcpy(b.packet.source.call,"N7TST",5);b.packet.source.call[5]=0;assert(aprs_preferences_valid(&b)&&aprs_config_configured(&b.packet));
    b=a;b.packet.no_fix_manual=1;assert(!aprs_preferences_valid(&b));b=a;b.packet.comment[24]='X';assert(!aprs_preferences_valid(&b));
}
static void powercuts(void)
{
    struct aprs_preferences old,new,out;struct aprs_journal store,reboot;int cut;
    aprs_preferences_default(&old);new=old;new.packet.source.ssid=12;new.interval_s=420;
    for(cut=0;cut<=128;++cut){
        fresh();aprs_preferences_encode(flash[0],&old,42);
        assert(aprs_journal_load(&store,&io,0,&out));remaining=cut;
        assert(aprs_journal_begin(&store,&new,0));run(&store);failed=0;
        assert(aprs_journal_load(&reboot,&io,0,&out));
        assert(aprs_preferences_equal(&out,cut<128?&old:&new));
        assert(!memcmp(flash[0]+120,"DONE",4)); /* last valid slot never erased */
    }
    fresh();aprs_preferences_encode(flash[0],&old,0xffffffffu);
    assert(aprs_journal_load(&store,&io,0,&out));assert(aprs_journal_begin(&store,&new,0));run(&store);
    assert(store.seq==0&&aprs_journal_load(&reboot,&io,0,&out)&&aprs_preferences_equal(&new,&out));
    fresh();assert(!aprs_journal_load(&store,&io,0,&out));assert(aprs_journal_begin(&store,&new,0xfffffff0u));
    never_ready=1;aprs_journal_step(&store,0xfffffff0u);aprs_journal_step(&store,0xfffffff0u+2001u);
    assert(store.phase==STORE_ERROR);
}
static void runtime(void)
{
    struct aprs_settings *s;unsigned i;
    fresh();aprs_settings_init();s=aprs_settings_state();assert(s->status==SETTINGS_DEFAULTS);
    assert(!aprs_settings_tx_ok()); /* NOCALL-0 is structurally valid but unconfigured */
    s->draft.interval_s=300;s->draft.packet.source.ssid=11;
    memcpy(s->draft.packet.source.call,"N7TST",5);s->draft.packet.source.call[5]=0;
    assert(!aprs_settings_save(0)&&!aprs_settings_apply(0)&&!erases);
    assert(aprs_settings_save(1)&&aprs_settings_busy()&&!aprs_settings_tx_ok());
    aprs_settings_step(0,0);assert(!erases); /* RX ack required */
    for(i=0;i<100&&aprs_settings_busy();++i){assert(s->active.interval_s==180);aprs_settings_step(i*10,1);}
    assert(i<100&&s->status==SETTINGS_SAVED&&s->active.interval_s==300&&s->active.packet.source.ssid==11);
    assert(!strcmp(s->active.packet.source.call,"N7TST")&&aprs_settings_tx_ok());
    assert(programs==16&&erases==1);aprs_settings_init();assert(s->status==SETTINGS_SAVED&&s->active.interval_s==300);
    s->draft.interval_s=600;assert(aprs_settings_save(1));failed=1;
    for(i=0;i<100&&aprs_settings_busy();++i)aprs_settings_step(i*10,1);
    assert(s->status==SETTINGS_FAILED&&s->active.interval_s==300);
    failed=0;aprs_settings_init();assert(s->active.interval_s==300);
    healthy=0;assert(!aprs_settings_tx_ok());
}
static void resume(void)
{
    struct aprs_settings *s=aprs_settings_state(); struct aprs_preferences p,q; uint8_t data[128],got[APRS_ORIGIN_BYTES]; uint32_t seq; unsigned i;
    static const uint8_t one[APRS_ORIGIN_BYTES]={8,0xbb,0x41,0xe0,0,9,0x27,0xc0,0x10,8,0x81},two[APRS_ORIGIN_BYTES]={9};
    const uint8_t on=APRS_PREF_RESUME|APRS_PREF_RESUME_B|4u<<APRS_PREF_RESUME_CHANNEL;
    aprs_preferences_default(&p);p.band=APRS_PREF_KM;fresh();aprs_preferences_encode(flash[0],&p,7);
    aprs_settings_init();assert(s->status==SETTINGS_SAVED);
    for(i=0;i<3;++i){                                   /* both slots in turn */
        const uint8_t *o=i&1?two:one;
        assert(!aprs_settings_remember(on,o,0)&&!s->save_requested);        /* not while AUTO is armed */
        assert(aprs_settings_remember(on,o,1)&&s->save_requested);
        for(unsigned t=0;t<200&&s->save_requested;++t) aprs_settings_step(t,1);
        assert(s->status==SETTINGS_SAVED&&s->active.band==(APRS_PREF_KM|on));
        assert(aprs_settings_remember(on,o,1)&&!s->save_requested);         /* the same again writes nothing */
        aprs_settings_init();                                               /* power-up */
        assert(s->active.band==(APRS_PREF_KM|on)&&(aprs_settings_origin(got),!memcmp(got,o,sizeof got)));
    }
    s->draft.interval_s=300;assert(aprs_settings_save(1));for(i=0;i<200&&s->save_requested;++i) aprs_settings_step(i,1);
    aprs_settings_init();assert(s->active.interval_s==300&&s->active.band==(APRS_PREF_KM|on)&&(aprs_settings_origin(got),!memcmp(got,one,sizeof one))); /* a menu save keeps it */
    s->status=SETTINGS_RAM;assert(!aprs_settings_remember(0,one,1));s->status=SETTINGS_SAVED;
    assert(aprs_settings_remember(0,two,1)&&s->save_requested);for(i=0;i<200&&s->save_requested;++i) aprs_settings_step(i,1);
    aprs_settings_init();assert(s->active.band==APRS_PREF_KM);
    /* Remote control always on: kept apart from APRS mode, across power-up, a menu save and mode changes. */
    assert(!aprs_settings_remote()&&aprs_settings_remote_set(0,1)&&!s->save_requested);
    assert(!aprs_settings_remote_set(1,0)&&!aprs_settings_remote());
    s->status=SETTINGS_RAM;assert(!aprs_settings_remote_set(1,1)&&!aprs_settings_remote());s->status=SETTINGS_SAVED;
    #define SETTLE() for(i=0;i<200&&s->save_requested;++i) aprs_settings_step(i,1);aprs_settings_init();assert(s->status==SETTINGS_SAVED)
    assert(aprs_settings_remote_set(1,1)&&s->save_requested);SETTLE();assert(aprs_settings_remote()&&s->active.band==APRS_PREF_KM);
    assert(aprs_settings_remote_set(1,1)&&!s->save_requested);
    assert(aprs_settings_remember(on,one,1));SETTLE();assert(aprs_settings_remote()&&s->active.band==(APRS_PREF_KM|on));
    s->draft.interval_s=240;assert(aprs_settings_save(1));SETTLE();assert(aprs_settings_remote()&&s->active.interval_s==240&&(aprs_settings_origin(got),!memcmp(got,one,sizeof one)));
    assert(aprs_settings_remote_set(0,1));SETTLE();assert(!aprs_settings_remote()&&s->active.band==(APRS_PREF_KM|on)&&(aprs_settings_origin(got),!memcmp(got,one,sizeof one)));
    #undef SETTLE
    /* An older build reads only bytes 73-77 and the packet. */
    p.band=on;aprs_preferences_encode(data,&p,9);assert(!data[73]&&!data[76]&&!data[77]&&data[78]==on&&aprs_preferences_decode(data,&q,&seq)&&q.band==on);
}
int main(void){codec();resume();powercuts();runtime();puts("settings: validation/codec, every-byte power cuts, sequence wrap, timeout, RX ack, commit-before-apply and reboot passed");return 0;}
