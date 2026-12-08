/* No RAM-status image is needed for runner/RF-core regression checks. These
 * adjacent empty labels retain the exact linker contract of the real blob. */
__asm__(".pushsection .rodata\n"
        ".global status_blob_start, status_blob_end\n"
        "status_blob_start:\nstatus_blob_end:\n.popsection\n");
#include "../beacon/test_beacon.c"
