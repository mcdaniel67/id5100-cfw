OUTPUT_FORMAT("elf32-rx-be-ns")
OUTPUT_ARCH(rx)
ENTRY(_tick)

/* link4 as companion builds ship it: state, the DTC vector and a small entry
 * stay in RAM at 0x1D000, the code runs from MAIN flash inside the integrated
 * payload (integrated.ld .linkcode). link4.ld is the all-RAM bench variant. */
MEMORY
{
    MOD (rwx) : ORIGIN = 0x1d000, LENGTH = 0x3a4
    CODE (rx) : ORIGIN = 0xfffcdd40, LENGTH = 0x4000
}

SECTIONS
{
    .modhdr 0x1d000 : { KEEP(*(.modhdr)) } > MOD
    ASSERT(SIZEOF(.modhdr) == 16, "link4 is an RMOD (page + tick) module")
    /* LONG(0) makes this PROGBITS, so .bss is zero-filled inside the image */
    .data : ALIGN(4) { LONG(0) *(.data .data.*) *(.bss .bss.* COMMON) . = ALIGN(4); } > MOD
    .ramtext : ALIGN(4) { KEEP(*(.ramtext)) . = ALIGN(4); } > MOD
    ASSERT(. <= 0x1d3a0, "link4 state overlaps the TXI4 DTC vector at 0x1D3A0")
    .dtcv232 0x1d3a0 : { KEEP(*(.dtcv232)) } > MOD
    ASSERT(SIZEOF(.dtcv232) == 4, "missing TXI4 DTC vector")

    /* Code and constants apart: this target word-swaps sections that hold code. */
    .linktag 0xfffcdd40 : { KEEP(*(.linktag)) } > CODE
    ASSERT(SIZEOF(.linktag) == 4, "missing link code tag")
    .text : ALIGN(4) { *(.text .text.* LOWTEXT) . = ALIGN(4); } > CODE
    .rodata : ALIGN(4) { *(.rodata .rodata.* C C.*) . = ALIGN(4); } > CODE

    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
