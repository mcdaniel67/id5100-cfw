#ifndef APRS_JOURNAL_H
#define APRS_JOURNAL_H
#include "preferences.h"
/* Each slot is a DISTINCT 8 KiB erase block. A backend must reject any other
 * address and must preserve the old slot while an inactive slot is rewritten. */
struct aprs_store_io {
    int (*read)(void *,unsigned,uint8_t *); /* synchronous exact 128 bytes */
    int (*erase)(void *,unsigned);         /* starts bounded async operation */
    int (*program8)(void *,unsigned,unsigned,const uint8_t *);
    int (*poll)(void *);                   /* -1 failure, 0 busy, 1 complete */
    void (*finish)(void *);                /* leave data-flash P/E mode */
};
enum { STORE_IDLE,STORE_ERASE,STORE_WRITE,STORE_VERIFY,STORE_DONE,STORE_ERROR };
struct aprs_journal {
    const struct aprs_store_io *io; void *ctx;
    uint32_t seq,started;
    uint8_t record[APRS_RECORD_BYTES];
    uint8_t slot,target,phase,offset,waiting;
};
int aprs_journal_load(struct aprs_journal *, const struct aprs_store_io *,void *,struct aprs_preferences *);
int aprs_journal_begin(struct aprs_journal *,const struct aprs_preferences *,uint32_t now);
void aprs_journal_step(struct aprs_journal *,uint32_t now);
#endif
