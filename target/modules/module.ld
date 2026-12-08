OUTPUT_FORMAT("elf32-rx-be-ns")
OUTPUT_ARCH(rx)
ENTRY(_page)

/* RAM modules (notes/DEBUG-CHANNEL.md): uploaded by tools/dbg.py load into
 * 0x1D000-0x1FFFF and run from RAM. Same byte order as flash: executable
 * sections word-swapped by the writer, data in normal big-endian order. */
MEMORY
{
    MOD (rwx) : ORIGIN = 0x1d000, LENGTH = 0x3000
}

SECTIONS
{
    .modhdr 0x1d000 : { KEEP(*(.modhdr)) } > MOD
    ASSERT(SIZEOF(.modhdr) == 16 || SIZEOF(.modhdr) == 20, "unknown module header size")

    .text : ALIGN(4) { *(.text .text.*) . = ALIGN(4); } > MOD
    .rodata : ALIGN(4) { *(.rodata .rodata.*) . = ALIGN(4); } > MOD
    /* LONG(0) makes this PROGBITS, so .bss is zero-filled inside the image */
    .data : ALIGN(4) { LONG(0) *(.data .data.*) *(.bss .bss.* COMMON) . = ALIGN(4); } > MOD
    __mod_end = .;

    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
