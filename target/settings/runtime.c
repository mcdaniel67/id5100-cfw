#include "runtime.h"
#if defined(BEACON_HOST_TEST)
extern uint8_t beacon_test_ram[];
#define SETTINGS ((struct aprs_settings *)(void *)(beacon_test_ram+APRS_SETTINGS_ADDR))
#elif defined(APRS_UI_HOST_TEST)
extern uint8_t aprs_ui_test_ram[];
#define SETTINGS ((struct aprs_settings *)(void *)(aprs_ui_test_ram+APRS_SETTINGS_ADDR))
#else
#define SETTINGS ((struct aprs_settings *)APRS_SETTINGS_ADDR)
#endif
struct aprs_settings *aprs_settings_state(void) { return SETTINGS; }
void aprs_settings_init(void)
{
    struct aprs_settings *s=SETTINGS;unsigned i;
    for(i=0;i<sizeof *s;++i) ((uint8_t *)s)[i]=0;
    aprs_preferences_default(&s->active);s->status=SETTINGS_DEFAULTS;
#ifdef APRS_STORAGE_ENABLE
    if(aprs_journal_load(&s->journal,aprs_dataflash_io(),aprs_dataflash_context(),&s->active)) {
        s->status=SETTINGS_SAVED;
        /* The record stays in RAM as the home of the origin; loading left slot 0 there. */
        if(s->journal.slot) (void)s->journal.io->read(s->journal.ctx,1,s->journal.record);
    } else for(i=0;i<APRS_RECORD_BYTES;++i) s->journal.record[i]=0;
#endif
    s->draft=s->active;s->magic=APRS_SETTINGS_MAGIC;
}
const struct aprs_preferences *aprs_settings_active(void)
{
    if(SETTINGS->magic!=APRS_SETTINGS_MAGIC) aprs_settings_init();
    return &SETTINGS->active;
}
int aprs_settings_busy(void) { return SETTINGS->magic==APRS_SETTINGS_MAGIC && SETTINGS->save_requested; }
int aprs_settings_tx_ok(void)
{
    const struct aprs_preferences *p = aprs_settings_active();
#ifdef APRS_STORAGE_ENABLE
    if(!aprs_dataflash_safe())return 0;
#endif
    return !aprs_settings_busy() && aprs_preferences_valid(p) &&
           aprs_config_configured(&p->packet);
}
int aprs_settings_apply(unsigned quiescent)
{
    struct aprs_settings *s=SETTINGS;
    if(!quiescent || aprs_settings_busy() || !aprs_preferences_valid(&s->draft)) return 0;
    s->active=s->draft;s->status=SETTINGS_RAM;return 1;
}
int aprs_settings_save(unsigned quiescent)
{
#ifdef APRS_STORAGE_ENABLE
    struct aprs_settings *s=SETTINGS;
    if(!quiescent || aprs_settings_busy() || !aprs_preferences_valid(&s->draft)) return 0;
    if(s->status==SETTINGS_SAVED && aprs_preferences_equal(&s->draft,&s->active)) return 1;
    s->save_requested=1;s->status=SETTINGS_SAVING;return 1;
#else
    return aprs_settings_apply(quiescent);
#endif
}
void aprs_settings_origin(uint8_t origin[APRS_ORIGIN_BYTES]) { aprs_origin_decode(SETTINGS->journal.record,origin); }
int aprs_settings_remember(uint8_t resume,const uint8_t origin[APRS_ORIGIN_BYTES],unsigned quiescent)
{
#ifdef APRS_STORAGE_ENABLE
    struct aprs_settings *s=SETTINGS;
    uint8_t old[APRS_ORIGIN_BYTES];
    unsigned i,same=(s->active.band&APRS_PREF_RESUME_BITS)==resume;
    aprs_settings_origin(old);
    if(resume) for(i=0;i<APRS_ORIGIN_BYTES;++i) if(old[i]!=origin[i]) same=0;
    if(same) return 1;
    /* Settings applied but not saved stay that way: do not make them permanent here. */
    if(!quiescent || aprs_settings_busy() || s->status==SETTINGS_RAM || !aprs_preferences_valid(&s->active)) return 0;
    s->active.band=(uint8_t)((s->active.band&~APRS_PREF_RESUME_BITS)|resume);
    if(resume) aprs_origin_encode(s->journal.record,origin);
    s->draft=s->active;
    s->save_requested=1;s->status=SETTINGS_SAVING;
#else
    (void)resume;(void)origin;(void)quiescent;
#endif
    return 1;
}
unsigned aprs_settings_remote(void) { return SETTINGS->magic==APRS_SETTINGS_MAGIC && SETTINGS->journal.record[APRS_RECORD_REMOTE]==1u; }
int aprs_settings_remote_set(unsigned on,unsigned quiescent)
{
#ifdef APRS_STORAGE_ENABLE
    struct aprs_settings *s=SETTINGS;
    if(aprs_settings_remote()==(on!=0)) return 1;
    if(!quiescent || aprs_settings_busy() || s->status==SETTINGS_RAM || !aprs_preferences_valid(&s->active)) return 0;
    s->journal.record[APRS_RECORD_REMOTE]=on!=0;
    s->draft=s->active;
    s->save_requested=1;s->status=SETTINGS_SAVING;
#else
    (void)on;(void)quiescent;
#endif
    return 1;
}
void aprs_settings_step(uint32_t now,unsigned quiescent)
{
#ifdef APRS_STORAGE_ENABLE
    struct aprs_settings *s=SETTINGS;
    if(!s->save_requested) return;
    if(!quiescent && (s->journal.phase==STORE_IDLE || s->journal.phase==STORE_DONE || s->journal.phase==STORE_ERROR)) return; /* ownership needed to begin; once begun always finish/abort */
    if(s->journal.phase==STORE_IDLE || s->journal.phase==STORE_DONE || s->journal.phase==STORE_ERROR) {
        uint8_t origin[APRS_ORIGIN_BYTES];
        const uint8_t remote=(uint8_t)aprs_settings_remote();
        aprs_settings_origin(origin);
        if(!aprs_journal_begin(&s->journal,&s->draft,now)) { s->save_requested=0;s->status=SETTINGS_FAILED;return; }
        s->journal.record[APRS_RECORD_REMOTE]=remote;
        aprs_origin_encode(s->journal.record,origin);  /* and the checksum */
    }
    aprs_journal_step(&s->journal,now);
    if(s->journal.phase==STORE_DONE) {
        uint32_t seq;
        if(!aprs_preferences_decode(s->journal.record,&s->active,&seq)) {
            s->save_requested=0;s->status=SETTINGS_FAILED;return;
        }
        s->save_requested=0;s->status=SETTINGS_SAVED;
    } else if(s->journal.phase==STORE_ERROR) {
        s->save_requested=0;s->status=SETTINGS_FAILED;
    }
#else
    (void)now;(void)quiescent;
#endif
}
typedef char settings_fit[(sizeof(struct aprs_settings)<=0x140u)?1:-1];
typedef char settings_after_scratch[(0x1c680u+sizeof(struct aprs_packet)<=APRS_SETTINGS_ADDR)?1:-1];

void aprs_settings_abort(void)
{
#ifdef APRS_STORAGE_ENABLE
    struct aprs_settings *s=SETTINGS;
    if(s->save_requested) {
        s->journal.io->finish(s->journal.ctx);s->journal.phase=STORE_ERROR;
        s->save_requested=0;s->status=SETTINGS_FAILED;
    }
#endif
}
