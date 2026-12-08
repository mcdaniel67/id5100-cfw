/* RAM-only event recorder. Never writes stock state or emits TX commands. */
#include "../../platform/plat.h"
#include <stdint.h>
#define TRACE_MAGIC 0x55495431u /* UIT1 */
#define TRACE_CAPACITY 64u
#define TRACE_BYTES 12u
struct trace_record { uint32_t sequence, ms; uint8_t data[TRACE_BYTES]; };
struct ui_trace {
    uint32_t magic, count, dropped, capacity;
    struct trace_record records[TRACE_CAPACITY];
};
struct ui_trace ui_trace;
static uint8_t previous[TRACE_BYTES];
void page(uint8_t *buf, struct overlay *o) { (void)buf; (void)o; }
void tick(void);
MODULE_HEADER_HOOKS(1, 0, tick);
#ifdef MODULE_HOST_TEST
extern uint8_t uiprobe_test_ram[0x20000];
static uint8_t rd8(uint32_t a) { return uiprobe_test_ram[a]; }
#else
static uint8_t rd8(uint32_t a) __attribute__((noipa));
static uint8_t rd8(uint32_t a) { return *(volatile uint8_t *)a; }
#endif
static void snapshot(uint8_t *out)
{
    unsigned i;
    for (i = 0; i < 3; ++i) { out[i] = rd8(0x12046u+i); out[i+3] = rd8(0x12002u+i); }
    out[6] = rd8(0x11d3au); out[7] = rd8(0xce9u);
    out[8] = rd8(0xe46u); out[9] = rd8(0xacfcu);
    out[10] = rd8(0x13983u); out[11] = rd8(0x13984u);
}
void tick(void)
{
    uint8_t a[TRACE_BYTES], b[TRACE_BYTES];
    unsigned i, changed = !ui_trace.magic;
    snapshot(a); snapshot(b);
    for (i = 0; i < TRACE_BYTES; ++i) if (a[i] != b[i]) return;
    if (!ui_trace.magic) { ui_trace.capacity = TRACE_CAPACITY; ui_trace.magic = TRACE_MAGIC; }
    for (i = 0; i < TRACE_BYTES; ++i) {
        if (previous[i] != a[i]) changed = 1;
        previous[i] = a[i];
    }
    if (!changed) return;
    if (ui_trace.count == TRACE_CAPACITY) { ++ui_trace.dropped; return; }
    {
        struct trace_record *r = &ui_trace.records[ui_trace.count];
        uint32_t now = 0;
        for (i = 0; i < 4; ++i) now = (now << 8) | rd8(0x1c348u+i);
        r->ms = now;
        for (i = 0; i < TRACE_BYTES; ++i) r->data[i] = a[i];
        r->sequence = ui_trace.count+1;
        __asm__ volatile("" ::: "memory");
        ++ui_trace.count; /* publish completed record last; old records immutable */
    }
}
