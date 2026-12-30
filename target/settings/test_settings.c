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
{(void)ctx;assert(slot<2);memcpy(out,flash[slot],128);if(corrupt_verify){--corrupt_verify;out[31]^=1;}return 1;}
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
static void settle(struct aprs_settings *s)
{unsigned i;for(i=0;i<200&&s->save_requested;++i)aprs_settings_step(i*10,1);assert(!s->save_requested);}
/* What a power cycle now would bring back, without disturbing the run. */
static unsigned rebooted_remote(struct aprs_settings *s)
{struct aprs_settings now=*s;unsigned on;aprs_settings_init();on=aprs_settings_remote();*s=now;return on;}
static void begin_always(struct aprs_settings *s,unsigned on)
{
    struct aprs_preferences p;
    aprs_preferences_default(&p);fresh();aprs_preferences_encode(flash[0],&p,7);aprs_settings_init();
    if(on){assert(aprs_settings_remote_set(1,1)&&aprs_settings_remote_state()==REMOTE_SAVING&&!aprs_settings_remote());settle(s);aprs_settings_init();}
    assert(aprs_settings_remote()==on&&aprs_settings_remote_state()==REMOTE_STORED);
}
static void remote_failures(void)
{
    struct aprs_settings *s=aprs_settings_state();unsigned i,before;int cut;
    /* Always is in flash. Off fails: RAM must not say Off is stored, and asking again must not erase again. */
    begin_always(s,1);failed=1;before=erases;
    assert(aprs_settings_remote_set(0,1)&&aprs_settings_remote());settle(s);
    assert(s->status==SETTINGS_FAILED&&aprs_settings_remote()&&aprs_settings_remote_state()==REMOTE_FAILED&&rebooted_remote(s));
    for(i=0;i<50;++i){assert(!aprs_settings_remote_set(0,1)&&!s->save_requested);aprs_settings_step(i,1);}
    failed=0;assert(!aprs_settings_remote_set(0,1)&&erases==before+1);
    aprs_settings_remote_retry();assert(aprs_settings_remote_state()==REMOTE_WAITING);
    assert(aprs_settings_remote_set(0,1)&&s->save_requested);settle(s);
    assert(!aprs_settings_remote()&&aprs_settings_remote_state()==REMOTE_STORED&&!rebooted_remote(s)&&erases==before+2);
    /* Changing back to what flash holds needs no save; changing again gets a new try. */
    begin_always(s,1);failed=1;assert(aprs_settings_remote_set(0,1));settle(s);before=erases;
    assert(aprs_settings_remote_set(1,1)&&!s->save_requested&&aprs_settings_remote_state()==REMOTE_STORED);
    assert(aprs_settings_remote_set(0,1)&&s->save_requested);settle(s);assert(erases==before+1&&aprs_settings_remote_state()==REMOTE_FAILED);
    /* The next save that works takes the choice with it. */
    failed=0;s->draft=s->active;s->draft.interval_s=300;assert(aprs_settings_save(1));settle(s);
    assert(!aprs_settings_remote()&&aprs_settings_remote_state()==REMOTE_STORED&&!rebooted_remote(s)&&s->active.interval_s==300);
    /* Waiting, for AUTO off or for settings that are only in RAM, is not stored. */
    begin_always(s,1);before=erases;
    assert(!aprs_settings_remote_set(0,0)&&aprs_settings_remote()&&aprs_settings_remote_state()==REMOTE_WAITING);
    s->status=SETTINGS_RAM;assert(!aprs_settings_remote_set(0,1)&&aprs_settings_remote_state()==REMOTE_WAITING&&erases==before);
    s->status=SETTINGS_SAVED;assert(aprs_settings_remote_set(0,1));settle(s);assert(!rebooted_remote(s));
    /* A change while the save before it is in flight: not stored until a save of its own. */
    begin_always(s,0);assert(aprs_settings_remote_set(1,1));aprs_settings_step(0,1);aprs_settings_step(0,1);
    assert(aprs_settings_remote_set(0,1)&&aprs_settings_remote_state()==REMOTE_SAVING);settle(s);
    assert(aprs_settings_remote()&&aprs_settings_remote_state()==REMOTE_WAITING);
    assert(aprs_settings_remote_set(0,1)&&s->save_requested);settle(s);assert(!aprs_settings_remote()&&!rebooted_remote(s));
    /* The check failed but the record is whole, so a boot would take it: Off still has to be written. */
    begin_always(s,0);assert(aprs_settings_remote_set(1,1));
    for(i=0;i<200&&s->journal.phase!=STORE_VERIFY;++i)aprs_settings_step(i,1);
    corrupt_verify=1;aprs_settings_step(i,1);
    assert(s->status==SETTINGS_FAILED&&aprs_settings_remote_state()==REMOTE_FAILED&&!aprs_settings_remote()&&rebooted_remote(s));
    assert(aprs_settings_remote_set(0,1)&&s->save_requested);settle(s);
    assert(aprs_settings_remote_state()==REMOTE_STORED&&!rebooted_remote(s));
    /* A fault that ends the save counts as a failure, once. */
    begin_always(s,1);before=erases;assert(aprs_settings_remote_set(0,1));aprs_settings_step(0,1);aprs_settings_abort();
    assert(aprs_settings_remote_state()==REMOTE_FAILED&&rebooted_remote(s)&&!aprs_settings_remote_set(0,1)&&erases==before+1);
    /* Power or flash lost at any byte: what RAM calls stored is what a boot finds. */
    for(cut=0;cut<=128;++cut){
        begin_always(s,1);remaining=cut;assert(aprs_settings_remote_set(0,1));settle(s);
        assert(aprs_settings_remote()==(cut<128)&&rebooted_remote(s)==(cut<128));
        assert(aprs_settings_remote_state()==(cut<128?REMOTE_FAILED:REMOTE_STORED));
    }
}
static void resume_channels(void)
{
    struct aprs_settings *s=aprs_settings_state();struct aprs_preferences p;unsigned c;uint8_t got[APRS_ORIGIN_BYTES];
    static const uint8_t one[APRS_ORIGIN_BYTES]={1,2,3},two[APRS_ORIGIN_BYTES]={4,5,6};
    /* A record from before large banks: byte 79 is 0, channels 0-7 as they were. */
    for(c=0;c<8;++c){
        aprs_preferences_default(&p);p.band=(uint8_t)APRS_RESUME_WORD(1,c);fresh();aprs_preferences_encode(flash[0],&p,7);
        assert(!flash[0][APRS_RECORD_RESUME_HIGH]);aprs_settings_init();
        assert(aprs_settings_resume()==APRS_RESUME_WORD(1,c)&&aprs_settings_resume()>>APRS_PREF_RESUME_CHANNEL==c);
    }
    for(c=0;c<32;++c){
        const unsigned word=APRS_RESUME_WORD(c&1,c);
        assert(aprs_settings_remember(word,c&1?one:two,1));settle(s);aprs_settings_init();
        assert(aprs_settings_resume()==word&&word>>APRS_PREF_RESUME_CHANNEL==c&&s->status==SETTINGS_SAVED);
        assert(flash[s->journal.slot][APRS_RECORD_RESUME_HIGH]==c>>3);
        assert((aprs_settings_origin(got),!memcmp(got,c&1?one:two,sizeof got)));
        assert(aprs_settings_remember(word,c&1?one:two,1)&&!s->save_requested);
    }
    /* Channel 9 stored; 20 fails: 9 and its origin stay, a menu save keeps them, and 20 works later. */
    assert(aprs_settings_remember(APRS_RESUME_WORD(0,8),one,1));settle(s);
    failed=1;assert(aprs_settings_remember(APRS_RESUME_WORD(1,19),two,1));settle(s);
    assert(s->status==SETTINGS_FAILED&&aprs_settings_resume()==APRS_RESUME_WORD(0,8)&&(aprs_settings_origin(got),!memcmp(got,one,sizeof got)));
    failed=0;s->draft=s->active;s->draft.interval_s=300;assert(aprs_settings_save(1));settle(s);aprs_settings_init();
    assert(s->active.interval_s==300&&aprs_settings_resume()==APRS_RESUME_WORD(0,8)&&(aprs_settings_origin(got),!memcmp(got,one,sizeof got)));
    assert(aprs_settings_remember(APRS_RESUME_WORD(1,19),two,1));
    assert(!aprs_settings_remember(APRS_RESUME_WORD(1,19),two,1)); /* in RAM only so far */
    settle(s);aprs_settings_init();assert(aprs_settings_resume()==APRS_RESUME_WORD(1,19));
    assert(aprs_settings_remote_set(1,1));settle(s);aprs_settings_init();assert(aprs_settings_remote()&&aprs_settings_resume()==APRS_RESUME_WORD(1,19));
    assert(aprs_settings_remember(0,one,1));settle(s);aprs_settings_init();assert(!aprs_settings_resume()&&aprs_settings_remote());
}
static void home_key(void)
{
    struct aprs_settings *s=aprs_settings_state();
    struct aprs_preferences p;
    uint8_t origin[APRS_ORIGIN_BYTES]={1,2,3},got[APRS_ORIGIN_BYTES];
    unsigned k,before;
    int cut;
    fresh();assert(!aprs_settings_home_key()&&!aprs_settings_save_with_home_key(1,1));
    aprs_preferences_default(&p);p.interval_s=420;
    aprs_preferences_encode(flash[0],&p,1); /* old records used zero */
    aprs_settings_init();assert(!aprs_settings_home_key());
    assert(!aprs_settings_save_with_home_key(1,0)&&!aprs_settings_apply_with_home_key(1,0));
    assert(!aprs_settings_save_with_home_key(15,1)&&!aprs_settings_apply_with_home_key(256,1));
    assert(aprs_settings_save_with_home_key(0,1)&&!aprs_settings_busy()&&!erases);
    for(k=1;k<=14;++k){
        assert(aprs_settings_save_with_home_key(k,1)&&aprs_settings_busy());
        assert(!aprs_settings_apply_with_home_key(0,1)&&!aprs_settings_save_with_home_key(0,1));
        aprs_settings_step(0,1);assert(aprs_settings_home_key()==k-1);
        settle(s);assert(aprs_settings_home_key()==k&&erases==k);
        aprs_settings_init();assert(aprs_settings_home_key()==k&&s->active.interval_s==420);
        assert(aprs_settings_save_with_home_key(k,1)&&!aprs_settings_busy());
    }
    assert(aprs_settings_remote_set(1,1));settle(s);
    assert(aprs_settings_remember(APRS_RESUME_WORD(1,26),origin,1));settle(s);
    s->draft.interval_s=360;assert(aprs_settings_save(1));settle(s);
    aprs_settings_init();assert(aprs_settings_home_key()==14&&s->active.interval_s==360);
    s->draft.interval_s=240;assert(aprs_settings_save_with_home_key(0,1));settle(s);
    aprs_settings_init();aprs_settings_origin(got);
    assert(!aprs_settings_home_key()&&s->active.interval_s==240&&aprs_settings_remote());
    assert(aprs_settings_resume()==APRS_RESUME_WORD(1,26)&&!memcmp(origin,got,sizeof got));
    before=erases;assert(aprs_settings_apply_with_home_key(3,1)&&aprs_settings_home_key()==3);
    assert(!aprs_settings_remember(0,origin,1)&&erases==before);
    assert(aprs_settings_save(1));failed=1;settle(s);failed=0;
    assert(aprs_settings_home_key()==3&&!aprs_settings_remote_set(0,1)&&!aprs_settings_busy());
    aprs_settings_init();assert(!aprs_settings_home_key());
    /* A future key number falls back without losing the station. */
    fresh();aprs_preferences_encode(flash[0],&p,1);flash[0][APRS_RECORD_HOME_KEY]=15;
    aprs_origin_encode(flash[0],origin);aprs_settings_init();
    assert(!aprs_settings_home_key()&&s->active.interval_s==420);
    /* Every interruption leaves the key and station from the same generation. */
    for(cut=0;cut<=128;++cut){
        fresh();aprs_preferences_encode(flash[0],&p,1);aprs_settings_init();
        remaining=cut;s->draft.interval_s=300;assert(aprs_settings_save_with_home_key(9,1));settle(s);
        assert(aprs_settings_home_key()==(cut<128?0:9));
        aprs_settings_init();assert(aprs_settings_home_key()==(cut<128?0:9));
        assert(s->active.interval_s==(cut<128?420:300));
    }
}
int main(void){codec();home_key();resume();remote_failures();resume_channels();powercuts();runtime();puts("settings: Home key, validation/codec, every-byte power cuts, sequence wrap, timeout, RX ack, commit-before-apply, failed and repeated saves, 32 resume channels and reboot passed");return 0;}
