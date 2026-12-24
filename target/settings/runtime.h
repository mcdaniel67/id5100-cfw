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
};
void aprs_settings_init(void);
struct aprs_settings *aprs_settings_state(void);
int aprs_settings_apply(unsigned quiescent); /* RAM apply; boots still disarmed */
int aprs_settings_save(unsigned quiescent);
/* Note the APRS mode for the next power-up. 1: nothing to do or a save has begun; 0: not now. */
void aprs_settings_origin(uint8_t origin[APRS_ORIGIN_BYTES]);
/* Remote control always on. Set: 1 once it is stored or being stored, else ask again. */
unsigned aprs_settings_remote(void);
int aprs_settings_remote_set(unsigned on,unsigned quiescent);
int aprs_settings_remember(uint8_t resume,const uint8_t origin[APRS_ORIGIN_BYTES],unsigned quiescent);
void aprs_settings_abort(void);
void aprs_settings_step(uint32_t now,unsigned quiescent);
int aprs_settings_busy(void);
int aprs_settings_tx_ok(void);
const struct aprs_preferences *aprs_settings_active(void);
const struct aprs_store_io *aprs_dataflash_io(void);
void *aprs_dataflash_context(void);
int aprs_dataflash_safe(void);
#endif
