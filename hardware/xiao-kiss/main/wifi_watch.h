#pragma once
/* The station can stall while still reporting a connection and an address (seen live). So ask the router: one ping
 * every WATCH_EVERY_S. Silence reconnects, longer silence restarts the chip. Nothing is done unless the
 * router has answered since this start: some never answer, and then this must not restart us again and again. */
enum { WATCH_EVERY_S = 15, WATCH_RECONNECT = 4, WATCH_RESTART = 12 };   /* misses in a row: 1 and 3 minutes */
enum { WATCH_FINE, WATCH_DO_RECONNECT, WATCH_DO_RESTART };
struct wifi_watch { unsigned misses, reconnects; unsigned char answered; };
static inline void wifi_watch_alive(struct wifi_watch *w) { w->misses = 0; }
static inline void wifi_watch_answer(struct wifi_watch *w) { w->answered = 1; w->misses = 0; }
static inline int wifi_watch_miss(struct wifi_watch *w) {
    if (!w->answered) return WATCH_FINE;
    w->misses++;
    if (w->misses >= WATCH_RESTART) return WATCH_DO_RESTART;
    if (w->misses % WATCH_RECONNECT) return WATCH_FINE;
    w->reconnects++;
    return WATCH_DO_RECONNECT;
}
