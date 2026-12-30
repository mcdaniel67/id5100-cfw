#ifndef APRS_SETTINGS_RUNTIME_H
#define APRS_SETTINGS_RUNTIME_H
#include "journal.h"
#define APRS_SETTINGS_ADDR 0x1c800u
#define APRS_SETTINGS_MAGIC 0x53455431u
/* A 1 KiB private reservation, above the 334-byte frame scratch at 1C680. */
enum { SETTINGS_DEFAULTS,SETTINGS_SAVED,SETTINGS_RAM,SETTINGS_SAVING,SETTINGS_FAILED };
struct aprs_settings {
    uint32_t magic;
    struct aprs_preferences active,draft;
    struct aprs_journal journal;
    uint8_t status,save_requested;
    /* Remote control always on: the operator's choice, what flash holds, and a save of it that failed.
     * unsure: a failed save may still have left a whole new record (1), with another remote choice than
     * remote_saved (2). All last, so the offsets tools read stay put; the list state at 1C930 follows. */
    uint8_t remote_want,remote_saved,remote_failed,unsure;
    uint8_t home_key,home_pending; /* active and requested, in former tail padding */
};
enum { REMOTE_STORED,REMOTE_SAVING,REMOTE_WAITING,REMOTE_FAILED };
void aprs_settings_init(void);
struct aprs_settings *aprs_settings_state(void);
int aprs_settings_apply(unsigned quiescent); /* RAM apply; boots still disarmed */
int aprs_settings_save(unsigned quiescent);
/* The editor keeps its own draft key. Apply changes RAM, Save publishes only after verification. */
unsigned aprs_settings_home_key(void);
int aprs_settings_apply_with_home_key(unsigned key,unsigned quiescent);
int aprs_settings_save_with_home_key(unsigned key,unsigned quiescent);
#ifdef APRS_F_LAYOUT
/* Packed destination-to-source permutation (ui/f_codec.h). The getter
 * returns the last verified layout, even while a replacement is being saved. */
void aprs_layout_get(uint8_t packed[8]);
int aprs_layout_save(const uint8_t packed[8],unsigned quiescent);
#endif
void aprs_settings_origin(uint8_t origin[APRS_ORIGIN_BYTES]);
/* Remote control always on. The first reads what flash holds, never an unfinished save. Set notes the
 * choice and may start a save: 1 when stored or a save has begun, 0 when it has to wait or has failed.
 * Safe to call every pass: after a failure it does nothing until the choice changes, _retry() is
 * called, or another save succeeds and takes the choice with it. */
unsigned aprs_settings_remote(void);
int aprs_settings_remote_set(unsigned on,unsigned quiescent);
void aprs_settings_remote_retry(void);
unsigned aprs_settings_remote_state(void);
/* Note the APRS mode (APRS_RESUME_WORD, or 0) for the next power-up. 1: stored already, or a save has
 * begun (then aprs_settings_busy()); 0: not now. A failed save puts the stored mode back. */
unsigned aprs_settings_resume(void);
int aprs_settings_remember(unsigned resume,const uint8_t origin[APRS_ORIGIN_BYTES],unsigned quiescent);
void aprs_settings_abort(void);
void aprs_settings_step(uint32_t now,unsigned quiescent);
int aprs_settings_busy(void);
int aprs_settings_tx_ok(void);
const struct aprs_preferences *aprs_settings_active(void);
const struct aprs_store_io *aprs_dataflash_io(void);
void *aprs_dataflash_context(void);
int aprs_dataflash_safe(void);
#endif
