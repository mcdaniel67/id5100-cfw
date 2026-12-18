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
    if(aprs_journal_load(&s->journal,aprs_dataflash_io(),aprs_dataflash_context(),&s->active)) s->status=SETTINGS_SAVED;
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
void aprs_settings_step(uint32_t now,unsigned quiescent)
{
#ifdef APRS_STORAGE_ENABLE
    struct aprs_settings *s=SETTINGS;
    if(!s->save_requested) return;
    if(!quiescent && (s->journal.phase==STORE_IDLE || s->journal.phase==STORE_DONE || s->journal.phase==STORE_ERROR)) return; /* ownership needed to begin; once begun always finish/abort */
    if(s->journal.phase==STORE_IDLE || s->journal.phase==STORE_DONE || s->journal.phase==STORE_ERROR) {
        if(!aprs_journal_begin(&s->journal,&s->draft,now)) { s->save_requested=0;s->status=SETTINGS_FAILED;return; }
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
