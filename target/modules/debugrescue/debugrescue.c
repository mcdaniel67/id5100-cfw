/* RAM-first transport watchdog for older platform builds. No RF operations. */
#include "../../platform/plat_target.c"
#include "../../platform/link_watch.c"
static uint8_t started;
static uint8_t previous_len, previous_frame;
void page(uint8_t *buf, struct overlay *o) { (void)buf; (void)o; }
void rescue_tick(void)
{
    if (!started) {
        dbg_watch_reset(LINK, ((struct plat_tick *)TICK_ADDR)->passes);
        started = 1;
    }
    /* Old ROM doesn't count input bytes for the new watchdog. Changes in
     * its existing framer state still provide progress while this runs in RAM. */
    if (POOL->rx_len != previous_len || POOL->in_frame != previous_frame) {
        ++LINK->rx_bytes;
        previous_len = POOL->rx_len; previous_frame = POOL->in_frame;
    }
    dbg_link_poll();
}
MODULE_HEADER_HOOKS(1, 0, rescue_tick);
