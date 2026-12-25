#include <assert.h>
#include <stdio.h>
#include "main/wifi_watch.h"
int main(void) {
    struct wifi_watch w = {0};
    for (int i = 0; i < 1000; i++) assert(wifi_watch_miss(&w) == WATCH_FINE);      /* a router that never answers pings */
    wifi_watch_answer(&w);
    for (int i = 1; i < 4; i++) assert(wifi_watch_miss(&w) == WATCH_FINE);
    assert(wifi_watch_miss(&w) == WATCH_DO_RECONNECT && w.reconnects == 1);
    wifi_watch_answer(&w);                                                         /* it helped */
    for (int i = 1; i < 12; i++) assert(wifi_watch_miss(&w) == (i % 4 ? WATCH_FINE : WATCH_DO_RECONNECT));
    assert(wifi_watch_miss(&w) == WATCH_DO_RESTART);
    wifi_watch_alive(&w); assert(wifi_watch_miss(&w) == WATCH_FINE);               /* an update under way */
    puts("Wi-Fi watch: silent router, reconnect, restart and updates passed");
    return 0;
}
