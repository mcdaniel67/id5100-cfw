#include "aprs_view.h"
#include "../service/runner.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>

/* Row map of the layout under test:
 *   0 state/title      1 GPS+locator+RX state
 *   2 local TX         3 next / pending wait
 *   4 RX counters + newest source callsign
 * Page rows 1 and 6 belong to the permanent binding, not this model. */
static int row_is(const struct aprs_view *v, unsigned r, const char *s)
{
    size_t n = strlen(s);
    return n <= APRS_VIEW_COLS && !memcmp(v->rows[r], s, n);
}
static int row_has(const struct aprs_view *v, unsigned r, unsigned col, const char *s)
{
    size_t n = strlen(s);
    return col + n <= APRS_VIEW_COLS && !memcmp(v->rows[r] + col, s, n);
}
int main(void)
{
    struct aprs_view_input in = {0};
    struct { uint32_t before; struct aprs_view view; uint32_t after; } guarded = {0x12345678, {0}, 0xabcdef01};
    struct aprs_view *v = &guarded.view;
    unsigned r, c, phase;
    aprs_view_build(&in, v);
    assert(v->state == VIEW_UNKNOWN && !v->countdown_valid);
    assert(row_is(v, 0, "APRS SERVICE OFFLINE"));
    in.runner_valid = in.gps_valid = in.rx_valid = 1; in.rx_state = 1;
    aprs_view_build(&in, v); assert(v->state == VIEW_OFF && !v->countdown_valid);
    assert(row_is(v, 0, "APRS DISARMED"));
    assert(row_is(v, 1, "GPS FIX"));
    assert(row_has(v, 1, 20, "RX RUN"));    /* receiver state stays right-aligned */
    /* Locator appears only with a validated fix, and stays on the left. */
    strcpy(in.grid, "EN52ab");
    aprs_view_build(&in, v);
    assert(row_is(v, 1, "GPS FIX EN52ab") && row_has(v, 1, 20, "RX RUN"));
    in.gps_valid = 0;
    aprs_view_build(&in, v);
    assert(row_is(v, 1, "GPS WAIT") && v->rows[1][8] == ' '); /* no stale locator */
    assert(row_has(v, 1, 20, "RX RUN"));
    in.grid[0] = 0;
    in.armed = 1;
    aprs_view_build(&in, v); assert(v->state == VIEW_GPS && !v->countdown_valid);
    assert(row_is(v, 0, "APRS ARMED / NO GPS") && row_is(v, 3, "NEXT --"));
    in.gps_valid = 1; in.now_ms = 1000; in.next_ms = 2001;
    aprs_view_build(&in, v); assert(v->state == VIEW_ARMED && v->next_seconds == 2);
    assert(row_is(v, 3, "NEXT 2s"));
    in.now_ms = 2001; aprs_view_build(&in, v); assert(v->next_seconds == 0);
    in.now_ms = 3000; aprs_view_build(&in, v); assert(v->next_seconds == 0);
    in.now_ms = UINT32_MAX - 499; in.next_ms = 500;
    aprs_view_build(&in, v); assert(v->next_seconds == 1);
    /* Pending reasons replace the countdown and carry the pending age. */
    in.now_ms = 6000; in.pending_since_ms = 1000; in.pending = 1;
    in.wait_reason = WAIT_CHANNEL;
    aprs_view_build(&in, v);
    assert(row_is(v, 3, "PEND CHANNEL 5s") && !v->countdown_valid);
    in.wait_reason = WAIT_GPS; in.gps_valid = 0;
    aprs_view_build(&in, v); assert(row_is(v, 3, "PEND GPS 5s"));
    in.wait_reason = WAIT_FREQUENCY;
    aprs_view_build(&in, v); assert(row_is(v, 3, "PEND WRONG CHANNEL 5s"));
    in.wait_reason = WAIT_VOICE;
    aprs_view_build(&in, v); assert(row_is(v, 3, "PEND VOICE BUSY 5s"));
    in.wait_reason = WAIT_CLEAR;
    aprs_view_build(&in, v); assert(row_is(v, 3, "PEND CLEAR 5s"));
    in.wait_reason = WAIT_RESOURCE;
    aprs_view_build(&in, v); assert(row_is(v, 3, "PEND RESOURCE 5s"));
    in.wait_reason = WAIT_NONE;
    aprs_view_build(&in, v); assert(row_is(v, 3, "PEND 5s"));
    /* A pending beacon is a wait, not a transmitted frame. */
    assert(row_is(v, 2, "TX 0"));
    in.pending = 0; in.tx_frames = 1; in.last_tx_ms = 4000;
    aprs_view_build(&in, v); assert(row_is(v, 2, "TX 1  LAST 2s"));
    in.skipped = 2; in.tx_frames = 0; in.last_tx_ms = 0;
    aprs_view_build(&in, v); assert(row_is(v, 2, "TX 0  SKIP 2"));
    in.armed = 0; in.gps_valid = 0; in.phase = BEACON_PHASE_RELEASE;
    aprs_view_build(&in, v); assert(v->state == VIEW_TX && !v->countdown_valid);
    assert(row_is(v, 0, "APRS TX RELEASE") && row_is(v, 3, "NEXT --"));
    in.phase = BEACON_PHASE_STREAM;
    aprs_view_build(&in, v); assert(row_is(v, 0, "APRS TX SENDING"));
    in.fault = BEACON_FAULT_CLOCK;
    aprs_view_build(&in, v); assert(v->state == VIEW_FAULT);
    assert(row_is(v, 0, "APRS FAULT CLOCK"));
    in.fault = 0; in.phase = 0; in.rx_fault = 3;
    aprs_view_build(&in, v); assert(v->state == VIEW_FAULT);
    assert(row_is(v, 0, "APRS FAULT ?"));
    in.rx_fault = 0; in.runner_valid = 0;
    aprs_view_build(&in, v); assert(row_is(v, 2, "TX --") && row_is(v, 3, "NEXT --"));
    in.runner_valid = 1; in.rx_valid = 0;
    aprs_view_build(&in, v); assert(row_has(v, 1, 22, "RX ?"));  /* right-aligned 4 */
    in.rx_valid = 1; in.rx_state = 1;
    /* Receiver row: counters left, newest source callsign right-aligned. */
    in.rx_frames = 21; in.rx_overruns = 0;
    strcpy(in.station, "JUPITR-9");
    aprs_view_build(&in, v);
    assert(row_is(v, 4, "RX 21 OV 0"));
    assert(row_has(v, 4, APRS_VIEW_COLS - 13, "LAST JUPITR-9"));
    /* Growable counters must never overwrite the callsign: the label degrades
     * to the bare string, then the string is dropped. */
    in.rx_frames = 1234; in.rx_overruns = 12;
    aprs_view_build(&in, v);
    assert(row_is(v, 4, "RX 1234 OV 12"));
    assert(row_has(v, 4, APRS_VIEW_COLS - 8, "JUPITR-9"));
    in.rx_frames = 4294967295u; in.rx_overruns = 4294967295u;
    aprs_view_build(&in, v);
    assert(row_is(v, 4, "RX 4294M+ OV 4294M+"));
    assert(v->rows[4][18] == '+');   /* callsign dropped, counters intact */
    in.rx_frames = 0; in.rx_overruns = 0; in.station[0] = 0;
    aprs_view_build(&in, v); assert(row_is(v, 4, "RX 0 OV 0"));
    /* Skipped counter is dropped instead of clipping when the row is full. */
    in.tx_frames = UINT16_MAX; in.last_tx_ms = 1; in.now_ms = 4294967295u; in.skipped = UINT16_MAX;
    aprs_view_build(&in, v);
    assert(row_is(v, 2, "TX 65535  LAST 4M+s"));
    assert(!memcmp(v->rows[2] + 19, "       ", 7));   /* SKIP dropped, not clipped */
    /* Unknown enums and extreme counters stay printable and inside the rows. */
    in.station[0] = 'X'; in.station[1] = 0;
    strcpy(in.grid, "EN52ab");
    for (phase = 0; phase < 256; ++phase) {
        in.phase = (uint8_t)phase; in.rx_state = (uint8_t)phase; in.wait_reason = (uint8_t)phase;
        in.fault = (uint8_t)phase; in.pending = (uint8_t)(phase & 1u);
        in.tx_frames = in.skipped = UINT16_MAX;
        in.rx_frames = in.rx_overruns = UINT32_MAX;
        in.now_ms = UINT32_MAX; in.next_ms = 0; in.pending_since_ms = 1; in.last_tx_ms = 1;
        aprs_view_build(&in, v);
        for (r = 0; r < APRS_VIEW_ROWS; ++r)
            for (c = 0; c < APRS_VIEW_COLS; ++c)
                assert(v->rows[r][c] >= 32 && v->rows[r][c] <= 126);
        assert(guarded.before == 0x12345678 && guarded.after == 0xabcdef01);
    }
    puts("APRS view: state/TX/fault titles, GPS+locator+RX row, TX age, wait reasons, "
         "countdown wrap, right-aligned callsign and bounds passed");
    return 0;
}
