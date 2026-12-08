OUTPUT_FORMAT("elf32-rx-be-ns")
OUTPUT_ARCH(rx)
ENTRY(_recovery_guard)

/* The last 256-byte programming unit of cave A (notes/TARGET-CODE.md):
 * 0xFFFFBE00-0xFFFFBF00. It sits directly below the signature block
 * 0xFFFFBF00 and leaves the rest of cave A to the APRS payload. */
MEMORY
{
    GUARD (rx) : ORIGIN = 0xffffbe00, LENGTH = 0x100
}

SECTIONS
{
    .text 0xffffbe00 : ALIGN(4)
    {
        KEEP(*(.text.guard))
        . = ALIGN(4);
    } > GUARD

    __guard_end = .;

    /DISCARD/ : { *(*) }
}
