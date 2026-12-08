OUTPUT_FORMAT("elf32-rx-be-ns")
OUTPUT_ARCH(rx)
ENTRY(_aprs_tgi3a_entry)

MEMORY
{
    /* Cave A: 738 x 256-byte programmable blocks = 188,928 bytes,
     * 0xFFFCDD00-0xFFFFBF00 (notes/TARGET-CODE.md).  The missing integration
     * piece is a safe periodic/main-loop hook and a verified RAM contract,
     * not flash capacity. */
    CAVE (rx) : ORIGIN = 0xfffcdd00, LENGTH = 0x2e200
}

SECTIONS
{
    /* Keep .rodata out of the executable output section: the elf32-rx-be-ns
     * writer word-swaps executable bytes, and a packed u8 table must remain in
     * normal byte order in the flash image. */
    .text 0xfffcdd00 : ALIGN(4)
    {
        KEEP(*(.text.entry))
        KEEP(*(.text.scheduler))
        KEEP(*(.text.aprs_fixed_begin))
        KEEP(*(.text.aprs_fixed_abort))
        *(.text .text.*)
    } > CAVE

    .rodata : ALIGN(4)
    {
        *(.rodata .rodata.*)
    } > CAVE

    . = ALIGN(4);
    __aprs_image_end = .;

    /DISCARD/ :
    {
        *(.comment)
        *(.note*)
        *(.eh_frame*)
    }

    ASSERT(__aprs_image_end <= 0xffffbf00, "APRS module exceeds cave A")
}
