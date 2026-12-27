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
        if(s->journal.slot && !s->journal.io->read(s->journal.ctx,1,s->journal.record))
            for(i=0;i<APRS_RECORD_BYTES;++i) s->journal.record[i]=0;
    } else for(i=0;i<APRS_RECORD_BYTES;++i) s->journal.record[i]=0;
    s->remote_want=s->remote_saved=s->journal.record[APRS_RECORD_REMOTE]==1u;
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
unsigned aprs_settings_resume(void)
{
    return (aprs_settings_active()->band&APRS_PREF_RESUME_BITS) |
        (unsigned)SETTINGS->journal.record[APRS_RECORD_RESUME_HIGH]<<8;
}
#ifdef APRS_STORAGE_ENABLE
static void resume_bits(struct aprs_preferences *p,unsigned resume)
{ p->band=(uint8_t)((p->band&~APRS_PREF_RESUME_BITS)|(resume&APRS_PREF_RESUME_BITS)); }
/* The old slot still counts. Put its resume mode, origin and remote byte back in RAM, so nothing takes
 * the record that did not reach flash for the stored one. */
static void save_failed(struct aprs_settings *s,unsigned begun)
{
    struct aprs_journal *j=&s->journal;
    struct aprs_preferences old;
    uint32_t seq;
    unsigned i;
    s->save_requested=0;s->status=SETTINGS_FAILED;
    /* When even the last write was issued, the new record may be whole although its check failed, and
     * then the next boot takes it. Until a save works, flash counts as holding neither for certain. */
    if(begun && (j->offset>=APRS_RECORD_BYTES-8u || s->unsure)) {
        if(!j->io->read(j->ctx,j->target,j->record)) s->unsure=2;
        else if(!aprs_preferences_decode(j->record,&old,&seq) || (int32_t)(seq-j->seq)<=0) s->unsure=0;
        else s->unsure=(j->record[APRS_RECORD_REMOTE]==1u)==s->remote_saved ? 1u : 2u;
    }
    s->remote_failed=s->unsure>1u || s->remote_want!=s->remote_saved;
    old.band=0;
    if(!j->io || j->slot>1u || !j->io->read(j->ctx,j->slot,j->record) ||
       !aprs_preferences_decode(j->record,&old,&seq)) {
        old.band=0;
        for(i=0;i<APRS_RECORD_BYTES;++i) j->record[i]=0;
    }
    resume_bits(&s->active,old.band);resume_bits(&s->draft,old.band);
}
#endif
int aprs_settings_remember(unsigned resume,const uint8_t origin[APRS_ORIGIN_BYTES],unsigned quiescent)
{
#ifdef APRS_STORAGE_ENABLE
    struct aprs_settings *s=SETTINGS;
    uint8_t old[APRS_ORIGIN_BYTES];
    unsigned i,same=resume ? aprs_settings_resume()==resume : !(s->active.band&APRS_PREF_RESUME_BITS);
    aprs_settings_origin(old);
    if(resume) for(i=0;i<APRS_ORIGIN_BYTES;++i) if(old[i]!=origin[i]) same=0;
    if(aprs_settings_busy()) return 0;   /* the record in RAM is not in flash yet */
    if(same && !s->unsure) return 1;
    /* Settings applied but not saved stay that way: do not make them permanent here. */
    if(!quiescent || s->status==SETTINGS_RAM || !aprs_preferences_valid(&s->active)) return 0;
    resume_bits(&s->active,resume);
    s->journal.record[APRS_RECORD_RESUME_HIGH]=(uint8_t)(resume>>8);
    if(resume) aprs_origin_encode(s->journal.record,origin);
    s->draft=s->active;
    s->save_requested=1;s->status=SETTINGS_SAVING;
#else
    (void)resume;(void)origin;(void)quiescent;
#endif
    return 1;
}
unsigned aprs_settings_remote(void) { return SETTINGS->magic==APRS_SETTINGS_MAGIC && SETTINGS->remote_saved; }
unsigned aprs_settings_remote_state(void)
{
#ifdef APRS_STORAGE_ENABLE
    const struct aprs_settings *s=SETTINGS;
    if(s->magic!=APRS_SETTINGS_MAGIC) return REMOTE_STORED;
    /* A save already on its way may still carry the choice before this one. */
    if(s->remote_want==s->remote_saved && s->unsure<2u && !(s->save_requested && s->journal.phase>=STORE_ERASE &&
       s->journal.phase<=STORE_VERIFY && s->journal.record[APRS_RECORD_REMOTE]!=s->remote_want)) return REMOTE_STORED;
    return s->remote_failed ? REMOTE_FAILED : s->save_requested ? REMOTE_SAVING : REMOTE_WAITING;
#else
    return REMOTE_STORED;
#endif
}
void aprs_settings_remote_retry(void)
{
#ifdef APRS_STORAGE_ENABLE
    SETTINGS->remote_failed=0;
#endif
}
int aprs_settings_remote_set(unsigned on,unsigned quiescent)
{
#ifdef APRS_STORAGE_ENABLE
    struct aprs_settings *s=SETTINGS;
    if(s->magic!=APRS_SETTINGS_MAGIC) return 0;
    if(s->remote_want!=(on!=0)) { s->remote_want=on!=0;s->remote_failed=0; }
    if(s->remote_want==s->remote_saved && s->unsure<2u) return 1;
    if(s->remote_failed || !quiescent || aprs_settings_busy() || s->status==SETTINGS_RAM || !aprs_preferences_valid(&s->active)) return 0;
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
        const uint8_t high=s->journal.record[APRS_RECORD_RESUME_HIGH];
        aprs_settings_origin(origin);
        resume_bits(&s->draft,s->active.band);         /* never from a draft copied before the last change */
        if(!aprs_journal_begin(&s->journal,&s->draft,now)) { save_failed(s,0);return; }
        s->journal.record[APRS_RECORD_RESUME_HIGH]=s->draft.band&APRS_PREF_RESUME ? high : 0u;
        s->journal.record[APRS_RECORD_REMOTE]=s->remote_want;
        aprs_origin_encode(s->journal.record,origin);  /* and the checksum */
    }
    aprs_journal_step(&s->journal,now);
    if(s->journal.phase==STORE_DONE) {
        uint32_t seq;
        if(!aprs_preferences_decode(s->journal.record,&s->active,&seq)) { save_failed(s,0);return; }
        s->save_requested=0;s->status=SETTINGS_SAVED;
        s->remote_saved=s->journal.record[APRS_RECORD_REMOTE]==1u;s->remote_failed=s->unsure=0;
    } else if(s->journal.phase==STORE_ERROR) save_failed(s,1);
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
        const unsigned begun=s->journal.phase>=STORE_ERASE && s->journal.phase<=STORE_VERIFY;
        s->journal.io->finish(s->journal.ctx);s->journal.phase=STORE_ERROR;
        save_failed(s,begun);
    }
#endif
}
