#include <assert.h>
#include <stdio.h>
#include "../modules/uiprobe/uiprobe.c"
uint8_t uiprobe_test_ram[0x20000];
int main(void)
{
    tick(); assert(ui_trace.magic == TRACE_MAGIC && ui_trace.count == 1);
    tick(); assert(ui_trace.count == 1);
    uiprobe_test_ram[0x12046] = 5; uiprobe_test_ram[0x12047] = 1;
    tick();
    assert(ui_trace.count == 2 && ui_trace.records[1].data[0] == 5 && ui_trace.records[1].data[1] == 1);
    uiprobe_test_ram[0x12046] = uiprobe_test_ram[0x12047] = 0;
    tick(); assert(ui_trace.count == 3); /* release is a separate event */
    for (unsigned i = 0; i < 100; ++i) { uiprobe_test_ram[0x12047] = (uint8_t)i; tick(); }
    assert(ui_trace.count == TRACE_CAPACITY && ui_trace.dropped > 0);
    assert(ui_trace.records[0].sequence == 1 && ui_trace.records[1].data[0] == 5);
    assert(!uiprobe_test_ram[0x1c3f8] && !uiprobe_test_ram[0x1c440]);
    puts("UI probe: baseline, changes, release, freeze-on-full and private writes passed");
    return 0;
}
