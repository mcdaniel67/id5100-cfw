/* The status page module, embedded so the radio can show armed state without
 * a laptop. Copied into the RAM module region at boot and published through
 * the pool's spare[1] pointer (see beacon_run.c: publish_status_module).
 * .rodata is not word-swapped, and the blob is position-independent because it
 * is linked for the same address it is copied to (0x1D000). */
.section .rodata.status_blob,"a"
.global _status_blob_start, _status_blob_end
.balign 4
_status_blob_start:
    .incbin "../modules/build/status.bin"
_status_blob_end:
