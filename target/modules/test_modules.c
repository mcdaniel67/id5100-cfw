/* Host test for RAM modules: run a module's page() for many frames under
 * ASan/UBSan with guard bytes around a version-page buffer. Built once per
 * module: cc -DMOD=<file.c> ... (see Makefile `check`). */
#include <stdio.h>
#include <string.h>
#include "../platform/plat.h"

void page(uint8_t *buf, struct overlay *o);

/* Modules that read hardware supply these on the host to vary their inputs;
 * modules that need nothing get the no-ops. A module with a tick hook
 * overrides the second one. */
__attribute__((weak)) void test_hooks(unsigned frame) { (void)frame; }
__attribute__((weak)) void tick(void) { }

struct frame { uint8_t lo[64]; uint8_t page[PAGE_BYTES]; uint8_t hi[64]; };

int main(void)
{
    static struct frame f;
    static struct overlay o;
    unsigned i, k, printable = 1;
    for (i = 0; i < 200000; i++) {
        memset(&f, 0xA5, sizeof f);
        memset(f.page, ' ', sizeof f.page);
        if (i % 1000 != 999)                         /* sometimes another page */
            memcpy(f.page + PAGE_HDR + PAGE_COLS + 7, "CPU M  NOCALL", 13);
        test_hooks(i);
        tick();
        page(f.page, &o);
        for (k = 0; k < 64; k++)
            if (f.lo[k] != 0xA5 || f.hi[k] != 0xA5) { printf("FAIL guard at frame %u\n", i); return 1; }
        for (k = 0; k < PAGE_HDR; k++)
            if (f.page[k] != ' ') { printf("FAIL header touched at frame %u\n", i); return 1; }
        for (k = PAGE_HDR; k < PAGE_BYTES; k++)
            if (f.page[k] < 32 || f.page[k] > 126) printable = 0;
    }
    if (!printable) { printf("FAIL non-printable character drawn\n"); return 1; }
    printf("module: 200000 frames clean\n");
    return 0;
}
