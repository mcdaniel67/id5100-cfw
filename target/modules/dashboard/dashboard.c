/* Read-only RAM dashboard; uses only the proven version-page callback.
 *
 * It renders the five content rows (page rows 0,2,3,4,5) and blanks page row 6,
 * which the permanent binding reserves for its QUICK command row. Page row 1
 * stays the stock "CPU M" identity/signature row.
 * Interpreter boundaries: this file is the only place that turns radio RAM into
 * view text. It never writes radio RAM, stock EEPROM, DTMUTE or the command byte.
 * Interface evidence: notes/APRS-RX.md (control block), notes/GPS-LIVE.md,
 * notes/APRS-UI.md. */
#include "../../platform/plat.h"
#include "../../ui/aprs_view.h"
#include "../../service/runner.h"
#include "../../aprs_gps.h"
#include "../../modules/aprsrx/afsk.h"
#include <stddef.h>

void page(uint8_t *, struct overlay *);
void aprs_dashboard_input(struct aprs_view_input *);
MODULE_HEADER(1, page);
#ifdef MODULE_HOST_TEST
extern uint8_t dashboard_test_ram[0x20000];
static uint8_t rd8(uint32_t a) { return dashboard_test_ram[a]; }
#else
static uint8_t rd8(uint32_t a) __attribute__((noipa));
static uint8_t rd8(uint32_t a) { return *(volatile uint8_t *)a; }
#endif
static uint16_t rd16(uint32_t a) { return (uint16_t)((unsigned)rd8(a) << 8 | rd8(a + 1)); }
static uint32_t rd32(uint32_t a)
{
    return (uint32_t)rd16(a) << 16 | rd16(a + 2);
}
#define RUN_FIELD(f) (BEACON_STATUS_ADDR + offsetof(struct beacon_status, f))

/* Receiver control block 0x1B700 (notes/APRS-RX.md §2). Only the fields this
 * page needs are named; the block is published whole by the receiver. */
#define RXB_ADDR        0x0001b700u
#define RXB_MAGIC       0x41525831u             /* "ARX1" */
#define RXB_STATE       0x05u
#define RXB_FAULT       0x07u
#define RXB_OVERRUNS    0x10u
#define RXB_FRAMES_ADDR 0x24u                   /* &slot[0], struct afsk_frame[8] */
#define RXB_WR          0x28u                   /* frames written */
#define RXB_FRAMES      0x2cu
#define FRAME_DATA      4u                      /* len + seq precede the AX.25 bytes */
#define FRAME_CALL      7u                      /* source field: dest is 0..6 */
#define FRAME_CALL_LEN  7u                      /* six characters + the SSID byte */

static char digits(uint8_t n) { return (char)('0' + n); }

/* Maidenhead locator from the validated live fix, same math as the proven
 * status page. lat/lon are thousandths of a minute, sign from the hemisphere. */
static void locator(char out[APRS_VIEW_GRID], const struct aprs_input *fix)
{
    const uint32_t deg = 60000u;
    int32_t lat = (int32_t)fix->record[0] * (int32_t)deg + (((unsigned)fix->record[1] << 8) | fix->record[2]);
    int32_t lon = (int32_t)fix->record[4] * (int32_t)deg + (((unsigned)fix->record[5] << 8) | fix->record[6]);
    uint32_t x, y;
    if (fix->record[3] == 'S') lat = -lat;
    if (fix->record[7] == 'W') lon = -lon;
    x = (uint32_t)(lon + 180 * (int32_t)deg);
    y = (uint32_t)(lat + 90 * (int32_t)deg);
    out[0] = (char)('A' + x / (20 * deg));
    out[1] = (char)('A' + y / (10 * deg));
    out[2] = (char)('0' + (x % (20 * deg)) / (2 * deg));
    out[3] = (char)('0' + (y % (10 * deg)) / deg);
    out[4] = (char)('a' + (x % (2 * deg)) / (5 * 1000u));
    out[5] = (char)('a' + (y % deg) / (25 * 100u));
    out[6] = 0;
}

/* Newest CRC-good source callsign from the receiver's frame ring.
 *
 * The receiver clears `len` before writing a slot and publishes it last, so a
 * zero/torn record is skipped rather than printed. `frames_addr` is a run-time
 * pointer, so it is bounds-checked against RAM and the whole ring, not trusted
 * past that. No timestamp exists in the record: the caller must not claim age. */
static void last_heard(char out[APRS_VIEW_CALL], uint32_t base, uint32_t wr)
{
    const uint32_t frame = (uint32_t)sizeof(struct afsk_frame);
    uint32_t at, i, n = 0;
    uint8_t ssid;
    out[0] = 0;
    if (!wr || base < 0x400u || base > 0x1ffffu) return;
    if (frame * AFSK_SLOTS > 0x20000u - base) return;
    at = base + ((wr - 1u) % AFSK_SLOTS) * frame;
    if (rd16(at) < FRAME_CALL + FRAME_CALL_LEN) return;   /* len 0 while filling */
    for (i = 0; i < 6u; ++i) {
        uint8_t c = (uint8_t)(rd8(at + FRAME_DATA + FRAME_CALL + i) >> 1);
        if (c == ' ') break;
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return;
        out[n++] = (char)c;
    }
    if (!n) return;
    ssid = (uint8_t)((rd8(at + FRAME_DATA + FRAME_CALL + 6u) >> 1) & 0x0fu);
    if (ssid) {
        out[n++] = '-';
        if (ssid > 9u) out[n++] = digits((uint8_t)(ssid / 10u));
        out[n++] = digits((uint8_t)(ssid % 10u));
    }
    out[n] = 0;
}
/* The single RAM interpreter for view input; the permanent UI's Monitor
 * layout reuses it instead of reading the same blocks a second way. */
void aprs_dashboard_input(struct aprs_view_input *out)
{
    struct aprs_view_input in = {0};
    struct aprs_input gps;
    in.runner_valid = rd32(RUN_FIELD(magic)) == BEACON_STATUS_MAGIC &&
        rd16(RUN_FIELD(rev)) == BEACON_STATUS_TIMED_REV && rd32(0x1c3f0u) == 0x53564331u;
    in.armed = rd32(RUN_FIELD(armed)) != 0;
    in.phase = rd8(RUN_FIELD(phase)); in.fault = rd8(RUN_FIELD(fault));
    in.now_ms = rd32(BEACON_STATUS_ADDR + offsetof(struct beacon_status_timed, now_ms));
    in.manual_pending = !!(rd16(RUN_FIELD(flags)) & BEACON_MANUAL);
    in.pending = !!(rd16(RUN_FIELD(flags)) & BEACON_PENDING);
    in.wait_reason = (uint8_t)rd16(RUN_FIELD(reserved));
    in.pending_since_ms = rd32(BEACON_STATUS_ADDR + offsetof(struct beacon_status_timed, pending_since_ms));
    in.last_tx_ms = rd32(BEACON_STATUS_ADDR + offsetof(struct beacon_status_timed, last_tx_ms));
    in.next_ms = rd32(RUN_FIELD(next_slot));
    in.tx_frames = rd16(RUN_FIELD(frames)); in.skipped = rd16(RUN_FIELD(skipped));
    in.gps_valid = (uint8_t)aprs_gps_snapshot(&gps, rd8);
    if (in.gps_valid) locator(in.grid, &gps);
    in.rx_valid = rd32(RXB_ADDR) == RXB_MAGIC;
    if (in.rx_valid) {
        in.rx_state = rd8(RXB_ADDR + RXB_STATE); in.rx_fault = rd8(RXB_ADDR + RXB_FAULT);
        in.rx_frames = rd32(RXB_ADDR + RXB_FRAMES);
        in.rx_overruns = rd32(RXB_ADDR + RXB_OVERRUNS);
        last_heard(in.station, rd32(RXB_ADDR + RXB_FRAMES_ADDR), rd32(RXB_ADDR + RXB_WR));
    }
    *out = in;
}
void page(uint8_t *buf, struct overlay *o)
{
    struct aprs_view_input in;
    struct aprs_view view;
    static const unsigned rows[APRS_VIEW_ROWS] = {0, 2, 3, 4, 5};
    static const char signature[] = "CPU M";
    unsigned r, c;
    (void)o;
    for (c = 0; c < 5; ++c)
        if (buf[PAGE_HDR + PAGE_COLS + 7 + c] != (uint8_t)signature[c]) return;
    aprs_dashboard_input(&in);
    aprs_view_build(&in, &view);
    for (r = 0; r < APRS_VIEW_ROWS; ++r)
        for (c = 0; c < APRS_VIEW_COLS; ++c)
            buf[PAGE_HDR + rows[r] * PAGE_COLS + c] = (uint8_t)view.rows[r][c];
    /* Row 6 is the permanent binding's command row; a stand-alone RAM copy has
     * no command to publish, so it clears it instead of leaving stock text. */
    for (c = 0; c < PAGE_COLS; ++c) buf[PAGE_HDR + PAGE_COLS * 6u + c] = ' ';
}
