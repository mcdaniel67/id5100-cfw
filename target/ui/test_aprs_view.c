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
/* Monitor rows: 0 title, 1 GPS/last TX or RX problem, 2..4 stations. */
static void test_monitor(void)
{
    struct aprs_view_input in = {0};
    struct aprs_view_station st[APRS_VIEW_STATIONS] = {{{0}, 0, 0, 0, 0, 0}};
    struct { uint32_t before; struct aprs_view view; uint32_t after; } g = {0x12345678, {0}, 0xabcdef01};
    struct aprs_view *v = &g.view;
    unsigned r, c, k;
    aprs_view_monitor(&in, st, 0, v);
    assert(row_is(v, 0, "APRS SERVICE OFFLINE") && row_is(v, 1, "GPS WAIT"));
    assert(row_has(v, 1, 22, "RX ?") && row_is(v, 2, "No stations heard yet"));
    in.runner_valid = in.rx_valid = in.gps_valid = 1; in.rx_state = 1; in.tx_band = 'A';
    strcpy(in.grid, "JK02qn");
    aprs_view_monitor(&in, st, 0, v);
    assert(row_is(v, 0, "APRS OFF A ") && row_is(v, 1, "GPS JK02qn "));
    assert(!memcmp(v->rows[1] + 10, "                ", 16)); /* no TX yet */
    in.armed = 1; in.now_ms = 1000000; in.next_ms = 1000000 + 134001; /* rounds up */
    aprs_view_monitor(&in, st, 0, v);
    assert(v->state == VIEW_ARMED && v->countdown_valid && v->next_seconds == 135);
    assert(row_is(v, 0, "ARMED A  NEXT 2:15 "));
    in.next_ms = 1000000 + 61000; aprs_view_monitor(&in, st, 0, v);
    assert(row_is(v, 0, "ARMED A  NEXT 1:01 "));
    in.next_ms = 1000000 + 9000; aprs_view_monitor(&in, st, 0, v);
    assert(row_is(v, 0, "ARMED A  NEXT 9s "));
    in.tx_frames = 3; in.last_tx_ms = 1000000 - 245000;
    aprs_view_monitor(&in, st, 0, v);
    assert(row_has(v, 1, 17, "TX 4m ago"));
    /* The case from the drive: due beacon held while the other VFO has focus. */
    in.pending = 1; in.wait_reason = 7; in.pending_since_ms = 1000000 - 720000;
    aprs_view_monitor(&in, st, 0, v);
    assert(row_is(v, 0, "ARMED A  WAIT TX BAND 12m "));
    in.wait_reason = 3; aprs_view_monitor(&in, st, 0, v);
    assert(row_is(v, 0, "ARMED A  WAIT FREQ 12m "));
    in.wait_reason = 99; aprs_view_monitor(&in, st, 0, v);
    assert(row_is(v, 0, "ARMED A  WAIT 12m "));
    in.pending = 0; in.gps_valid = 0; aprs_view_monitor(&in, st, 0, v);
    assert(row_is(v, 0, "ARMED A  NO GPS ") && row_is(v, 1, "GPS WAIT "));
    in.gps_valid = 1;
    in.rx_state = 0; aprs_view_monitor(&in, st, 0, v);
    assert(row_has(v, 1, 20, "RX OFF")); /* RX problem outranks last TX */
    in.rx_fault = 1; aprs_view_monitor(&in, st, 0, v);
    assert(v->state == VIEW_FAULT && row_is(v, 0, "FAULT RX ") && row_has(v, 1, 18, "RX FAULT"));
    in.rx_fault = 0; in.rx_state = 1;
    in.phase = BEACON_PHASE_STREAM; aprs_view_monitor(&in, st, 0, v);
    assert(row_is(v, 0, "TX SENDING "));
    in.phase = 0; in.armed = 0; in.manual_pending = 1; in.tx_band = 'B';
    aprs_view_monitor(&in, st, 0, v);
    assert(row_is(v, 0, "BEACON NOW B "));
    in.manual_pending = 0; in.armed = 1; in.tx_band = 'A';
    strcpy(st[0].call, "K7ABC-12"); st[0].age_s = 59; st[0].has_range = 1;
    st[0].range_tenths = 123; st[0].bearing_deg = 44; st[0].km = 1;
    strcpy(st[1].call, "N7TST-9"); st[1].age_s = 7200; st[1].has_range = 1;
    st[1].range_tenths = 12345; st[1].bearing_deg = 359; st[1].km = 1;
    strcpy(st[2].call, "W7ACC-10"); st[2].age_s = 172800;
    aprs_view_monitor(&in, st, 3, v);
    assert(row_is(v, 2, "K7ABC-12  59s  12.3km NE "));
    assert(row_is(v, 3, "N7TST-9   2h   1234km N "));
    assert(row_is(v, 4, "W7ACC-10  2d "));
    st[0].bearing_deg = 360; aprs_view_monitor(&in, st, 1, v); /* unknown bearing */
    assert(row_is(v, 2, "K7ABC-12  59s  12.3km ") && row_is(v, 3, "          "));
    /* Miles: the model converts, the row only labels. 19.8 km is 12.3 mi. */
    st[0].km = 0; st[0].range_tenths = aprs_view_distance(198, 0); aprs_view_monitor(&in, st, 1, v);
    assert(row_is(v, 2, "K7ABC-12  59s  12.3mi ") && aprs_view_distance(16093, 0) == 10000 &&
           aprs_view_distance(65535, 1) == 65535 && aprs_view_distance(200000, 0) == 65535);
    /* Extremes stay printable and inside the guarded rows. */
    for (k = 0; k < 256; ++k) {
        in.phase = (uint8_t)k; in.rx_state = (uint8_t)k; in.wait_reason = (uint8_t)k;
        in.fault = (uint8_t)(k >> 3); in.pending = (uint8_t)(k & 1u); in.manual_pending = (uint8_t)(k & 2u);
        in.tx_band = (char)k; in.tx_frames = UINT16_MAX;
        in.now_ms = UINT32_MAX; in.next_ms = 0; in.pending_since_ms = 1; in.last_tx_ms = 1;
        for (r = 0; r < APRS_VIEW_STATIONS; ++r) {
            memset(st[r].call, 'W', APRS_VIEW_CALL - 1u); st[r].call[APRS_VIEW_CALL - 1u] = 0;
            st[r].age_s = UINT32_MAX; st[r].has_range = 1;
            st[r].range_tenths = UINT16_MAX; st[r].bearing_deg = (uint16_t)(k * 7u);
        }
        aprs_view_monitor(&in, st, k % 5u, v);
        for (r = 0; r < APRS_VIEW_ROWS; ++r)
            for (c = 0; c < APRS_VIEW_COLS; ++c)
                assert(v->rows[r][c] >= 32 && v->rows[r][c] <= 126);
        assert(g.before == 0x12345678 && g.after == 0xabcdef01);
    }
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
    test_monitor();
    puts("APRS view: state/TX/fault titles, GPS+locator+RX row, TX age, wait reasons, "
         "countdown wrap, right-aligned callsign and bounds passed");
    return 0;
}
