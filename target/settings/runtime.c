#include "runtime.h"
/* Blank-only pins never imply consent to displace a stock function. */
#ifdef APRS_F_SWAP
#define HOME_RECORD 93u
/* Unset records use the F-1/3 preset. 15 explicitly restores F-3/5. */
static unsigned decode_key(unsigned raw) { return !raw ? 3u : raw <= 14u ? raw : 0; }
static unsigned encode_key(unsigned key) { return key ? key : 15u; }
#else
#define HOME_RECORD APRS_RECORD_HOME_KEY
#define decode_key(k) (k)
#define encode_key(k) (k)
#endif
#if defined(BEACON_HOST_TEST)
extern uint8_t beacon_test_ram[];
#define SETTINGS ((struct aprs_settings *)(void *)(beacon_test_ram+APRS_SETTINGS_ADDR))
#elif defined(APRS_UI_HOST_TEST)
extern uint8_t aprs_ui_test_ram[];
#define SETTINGS ((struct aprs_settings *)(void *)(aprs_ui_test_ram+APRS_SETTINGS_ADDR))
#else
#define SETTINGS ((struct aprs_settings *)APRS_SETTINGS_ADDR)
#endif
#ifdef APRS_F_LAYOUT
#if !defined(APRS_F_SWAP) || !defined(APRS_STORAGE_ENABLE) || !defined(APRS_HOME_KEY_TRIAL)
#error F layout requires the persistent swap profile
#endif
#include "../ui/f_codec.h"
#define LAYOUT_RECORD 94u
/* Reserve the final 16 bytes after the boot row cache. The journal record
 * becomes a write buffer before verification, so keep both copies here. */
#define LAYOUT_ADDR 0x1c7f0u
struct layout_cache { uint8_t pending[F_CODEC_BYTES],saved[F_CODEC_BYTES]; };
typedef char layout_cache_fits[LAYOUT_ADDR+sizeof(struct layout_cache)<=APRS_SETTINGS_ADDR?1:-1];
#if defined(BEACON_HOST_TEST)
#define LAYOUT ((struct layout_cache *)(void *)(beacon_test_ram+LAYOUT_ADDR))
#elif defined(APRS_UI_HOST_TEST)
#define LAYOUT ((struct layout_cache *)(void *)(aprs_ui_test_ram+LAYOUT_ADDR))
#else
#define LAYOUT ((struct layout_cache *)LAYOUT_ADDR)
#endif
static void copy_layout(uint8_t *to,const uint8_t *from)
{
    for(unsigned i=0;i<F_CODEC_BYTES;++i) to[i]=from[i];
}
static unsigned layout_key(const uint8_t *map)
{
    unsigned dest=f_layout_dest(map,14u);
    return dest==14u ? 0u : dest+1u;
}
static void load_layout(const struct aprs_settings *s)
{
    uint8_t map[F_LAYOUT_SLOTS];
    /* Keep the separate APRS position usable by earlier swap firmware.
     * Missing, invalid or contradictory permutations fall back to that pin. */
    if(!f_unpack(map,s->journal.record+LAYOUT_RECORD) || layout_key(map)!=s->home_key) {
        f_layout_reset(map);
        if(s->home_key) f_layout_swap(map,14u,s->home_key-1u);
    }
    f_pack(LAYOUT->saved,map);
    copy_layout(LAYOUT->pending,LAYOUT->saved);
}
void aprs_layout_get(uint8_t packed[8])
{
    copy_layout(packed,LAYOUT->saved);
}
#endif
struct aprs_settings *aprs_settings_state(void) { return SETTINGS; }
void aprs_settings_init(void)
{
    struct aprs_settings *s=SETTINGS;unsigned i;
    for(i=0;i<sizeof *s;++i) ((uint8_t *)s)[i]=0;
    aprs_preferences_default(&s->active);s->status=SETTINGS_DEFAULTS;
#ifdef APRS_STORAGE_ENABLE
    s->home_key=s->home_pending=decode_key(0);
    if(aprs_journal_load(&s->journal,aprs_dataflash_io(),aprs_dataflash_context(),&s->active)) {
        s->status=SETTINGS_SAVED;
        unsigned key=decode_key(s->journal.record[HOME_RECORD]);
        if(key<=APRS_HOME_KEY_MAX) s->home_key=s->home_pending=(uint8_t)key;
    } else for(i=0;i<APRS_RECORD_BYTES;++i) s->journal.record[i]=0;
    s->remote_want=s->remote_saved=s->journal.record[APRS_RECORD_REMOTE]==1u;
#ifdef APRS_F_LAYOUT
    load_layout(s);
#endif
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
unsigned aprs_settings_home_key(void)
{
    const struct aprs_settings *s=SETTINGS;
    return s->magic==APRS_SETTINGS_MAGIC && s->home_key<=APRS_HOME_KEY_MAX ? s->home_key : 0;
}
static int can_apply(const struct aprs_settings *s,unsigned key,unsigned quiescent)
{
    return quiescent && key<=APRS_HOME_KEY_MAX && s->magic==APRS_SETTINGS_MAGIC &&
        !s->save_requested && aprs_preferences_valid(&s->draft);
}
int aprs_settings_apply_with_home_key(unsigned key,unsigned quiescent)
{
    struct aprs_settings *s=SETTINGS;
    if(!can_apply(s,key,quiescent)) return 0;
    if(key==s->home_key && aprs_preferences_equal(&s->draft,&s->active)) return 1;
    s->home_key=(uint8_t)key;
    s->active=s->draft;s->status=SETTINGS_RAM;return 1;
}
int aprs_settings_apply(unsigned quiescent)
{ return aprs_settings_apply_with_home_key(SETTINGS->home_key,quiescent); }
#ifdef APRS_F_LAYOUT
int aprs_layout_save(const uint8_t packed[8],unsigned quiescent)
{
    struct aprs_settings *s=SETTINGS;
    uint8_t map[F_LAYOUT_SLOTS];
    if(!f_unpack(map,packed)) return 0;
    unsigned key=layout_key(map);
    if(!can_apply(s,key,quiescent)) return 0;
    if(s->status==SETTINGS_SAVED && key==s->home_key && aprs_preferences_equal(&s->draft,&s->active)) {
        unsigned i=0;
        while(i<F_CODEC_BYTES && packed[i]==LAYOUT->saved[i]) ++i;
        if(i==F_CODEC_BYTES) return 1;
    }
    copy_layout(LAYOUT->pending,packed);
    s->home_pending=(uint8_t)key;
    s->save_requested=1;s->status=SETTINGS_SAVING;return 1;
}
#endif
int aprs_settings_save_with_home_key(unsigned key,unsigned quiescent)
{
#ifdef APRS_F_LAYOUT
    uint8_t map[F_LAYOUT_SLOTS],packed[F_CODEC_BYTES];
    if(key>APRS_HOME_KEY_MAX || !f_unpack(map,LAYOUT->saved)) return 0;
    /* A station-only save must carry forward all prior exchanges. */
    if(!f_layout_swap(map,f_layout_dest(map,14u),key ? key-1u : 14u) ||
       !f_pack(packed,map)) return 0;
    return aprs_layout_save(packed,quiescent);
#elif defined(APRS_STORAGE_ENABLE)
    struct aprs_settings *s=SETTINGS;
    if(!can_apply(s,key,quiescent)) return 0;
    if(s->status==SETTINGS_SAVED && key==s->home_key && aprs_preferences_equal(&s->draft,&s->active)) return 1;
    s->home_pending=(uint8_t)key;
    s->save_requested=1;s->status=SETTINGS_SAVING;return 1;
#else
    return aprs_settings_apply_with_home_key(key,quiescent);
#endif
}
int aprs_settings_save(unsigned quiescent)
{ return aprs_settings_save_with_home_key(SETTINGS->home_key,quiescent); }
void aprs_settings_origin(uint8_t origin[APRS_ORIGIN_BYTES]) { aprs_origin_decode(SETTINGS->journal.record,origin); }
unsigned aprs_settings_resume(void)
{
    return (aprs_settings_active()->band&APRS_PREF_RESUME_BITS) |
        (unsigned)SETTINGS->journal.record[APRS_RECORD_RESUME_HIGH]<<8;
}
#ifdef APRS_STORAGE_ENABLE
/* A failed editor save changes SETTINGS_RAM to SETTINGS_FAILED. Keep a RAM-only
 * key out of subsequent remote or resume saves even after that transition. */
static int ram_only(const struct aprs_settings *s)
{
    return s->status==SETTINGS_RAM || (s->status==SETTINGS_FAILED &&
        s->home_key!=decode_key(s->journal.record[HOME_RECORD]));
}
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
    s->home_pending=s->home_key;
#ifdef APRS_F_LAYOUT
    copy_layout(LAYOUT->pending,LAYOUT->saved);
#endif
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
    if(!quiescent || ram_only(s) || !aprs_preferences_valid(&s->active)) return 0;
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
    if(s->remote_failed || !quiescent || aprs_settings_busy() || ram_only(s) || !aprs_preferences_valid(&s->active)) return 0;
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
#ifdef APRS_F_SWAP
        const uint8_t legacy=s->journal.record[APRS_RECORD_HOME_KEY];
#endif
        aprs_settings_origin(origin);
        resume_bits(&s->draft,s->active.band);         /* never from a draft copied before the last change */
        if(!aprs_journal_begin(&s->journal,&s->draft,now)) { save_failed(s,0);return; }
        s->journal.record[APRS_RECORD_RESUME_HIGH]=s->draft.band&APRS_PREF_RESUME ? high : 0u;
        s->journal.record[APRS_RECORD_REMOTE]=s->remote_want;
#ifdef APRS_F_SWAP
        s->journal.record[APRS_RECORD_HOME_KEY]=legacy;
#endif
        s->journal.record[HOME_RECORD]=encode_key(s->home_pending);
#ifdef APRS_F_LAYOUT
        copy_layout(s->journal.record+LAYOUT_RECORD,LAYOUT->pending);
#endif
        aprs_origin_encode(s->journal.record,origin);  /* and the checksum */
    }
    aprs_journal_step(&s->journal,now);
    if(s->journal.phase==STORE_DONE) {
        uint32_t seq;
        if(!aprs_preferences_decode(s->journal.record,&s->active,&seq)) { save_failed(s,0);return; }
        s->home_key=decode_key(s->journal.record[HOME_RECORD]);
#ifdef APRS_F_LAYOUT
        copy_layout(LAYOUT->saved,s->journal.record+LAYOUT_RECORD);
#endif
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
