#include <assert.h>
#include <stdio.h>
#include "link_watch.h"
int main(void)
{
    struct dbg_link_watch w;
    dbg_watch_reset(&w, 0);
    ++w.rx_bytes;
    assert(!dbg_watch_step(&w, 1, 1, 1, 1));
    assert(!dbg_watch_step(&w, DBG_LINK_TIMEOUT, 1, 1, 1));
    assert(dbg_watch_step(&w, DBG_LINK_TIMEOUT+1, 1, 1, 1) == 3);
    assert(w.rx_resets == 1 && w.tx_resets == 1);
    /* Stock serial ownership is never aborted, even when it stalls. */
    dbg_watch_reset(&w, 0);
    assert(!dbg_watch_step(&w, 1, 0, 0, 99));
    assert(!dbg_watch_step(&w, 100000, 0, 0, 99));
    /* Real progress refreshes each deadline; a slow transfer is not stale. */
    dbg_watch_reset(&w, 0);
    for (unsigned n = 0; n < 10000; ++n) {
        ++w.rx_bytes;
        assert(!dbg_watch_step(&w, n, 1, 1, (uint16_t)(n+1)));
    }
    /* Timers work across uint32 wrap. */
    dbg_watch_reset(&w, UINT32_MAX-1000u);
    assert(!dbg_watch_step(&w, UINT32_MAX-1000u, 0, 1, 3));
    assert(dbg_watch_step(&w, 1047u, 0, 1, 3) == DBG_LINK_RESET_TX);
    puts("link watchdog: partial frame, owned TX stall, stock ownership, progress and wrap passed");
    return 0;
}
