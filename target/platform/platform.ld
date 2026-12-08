OUTPUT_FORMAT("elf32-rx-be-ns")
OUTPUT_ARCH(rx)
ENTRY(_plat_entry)

/* Upper end of cave A, below the 0xFFFFBE00 unit and the signature block.
 * The APRS payload grows up from 0xFFFCDD00; the patcher refuses overlaps. */
MEMORY
{
    PLAT (rx) : ORIGIN = 0xffffb000, LENGTH = 0xe00
}

SECTIONS
{
    .text 0xffffb000 : ALIGN(4)
    {
        KEEP(*(.text.entry))
        *(.text .text.*)
        . = ALIGN(4);
    } > PLAT

    /* Executable sections are word-swapped by the elf32-rx-be-ns writer;
     * constant data must stay in normal (big-endian) byte order. */
    .rodata : ALIGN(4)
    {
        *(.rodata .rodata.*)
        . = ALIGN(4);
    } > PLAT

    __plat_end = .;

    /* No writable data: all state lives in the RAM pool at 0x1C000. */
    .data : { *(.data .data.*) } > PLAT
    .bss  : { *(.bss .bss.* COMMON) } > PLAT
    ASSERT(SIZEOF(.data) == 0, "platform code must not have .data")
    ASSERT(SIZEOF(.bss) == 0, "platform code must not have .bss")

    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
