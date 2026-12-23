/* Elapsed-time runner for the integrated firmware. */
#ifndef ID5100_SERVICE_RUNNER_H
#define ID5100_SERVICE_RUNNER_H
#include "../beacon_status.h"
#include "service.h"

#define BEACON_STATUS_TIMED_REV 4u
#define BEACON_PENDING 0x10u
#define BEACON_CLEAR 0x20u
#define BEACON_READY 0x40u
#define BEACON_MANUAL 0x80u
#define BEACON_INTERRUPTED 0x100u /* RELEASE without a completed packet */
#define BEACON_MESSAGE 0x200u /* one phone message owns the opportunity (COMPANION builds) */
enum beacon_wait { WAIT_NONE, WAIT_CHANNEL, WAIT_GPS, WAIT_FREQUENCY, WAIT_VOICE, WAIT_CLEAR, WAIT_RESOURCE, WAIT_BAND };
#define BEACON_FAULT_CLOCK 7u
#define BEACON_FAULT_RX 8u

/* The original prefix is retained, but next_slot/started/interval/held use
 * milliseconds in rev 3 and 4. Revision 4 adds pending deadlines and wait status. passes remains a diagnostic loop count. Readers
 * must check rev rather than guessing units from magic alone. */
struct beacon_status_timed {
    struct beacon_status base;
    uint32_t now_ms;
    uint32_t key_started_ms;
    uint32_t progress_ms;
    uint32_t pending_since_ms, clear_deadline_ms, last_tx_ms;
};
typedef char timed_status_fits[
    sizeof(struct beacon_status_timed) <= 0xF0 ? 1 : -1];

/* clock_ok means a qualified monotonic source, not RX sample or pass counts.
 * tx_permitted is enum aprs_tx_permission. BLOCKED prevents new requests;
 * RESOURCE_FAULT aborts ownership after a failed receiver pause/start. */
void aprs_run_step_at(uint32_t now_ms, unsigned clock_ok, unsigned tx_permitted);
#endif
