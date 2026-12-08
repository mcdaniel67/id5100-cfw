OUTPUT_FORMAT("elf32-rx-be-ns")
OUTPUT_ARCH(rx)
ENTRY(_page)

/* acarsrx: like module.ld, but the DTC vector table base (DTCVBR, 4 KB
 * aligned) is the module base 0x1D000, so the two vectors it uses sit at
 * fixed offsets: CMI3 (31) at +7Ch and ADI2 (100) at +190h. Code starts at
 * +200h. Integrated builds end the module region at 0x1E800. */
MEMORY
{
    MOD (rwx) : ORIGIN = 0x1d000, LENGTH = 0x1800
}

SECTIONS
{
    .modhdr 0x1d000 : { KEEP(*(.modhdr)) } > MOD
    ASSERT(SIZEOF(.modhdr) == 16, "acarsrx is an RMOD (page + tick) module")
    .dtcv31 0x1d07c : { KEEP(*(.dtcv31)) } > MOD
    .dtcv100 0x1d190 : { KEEP(*(.dtcv100)) } > MOD
    .text 0x1d200 : ALIGN(4) { *(.text .text.*) . = ALIGN(4); } > MOD
    .rodata : ALIGN(4) { *(.rodata .rodata.*) . = ALIGN(4); } > MOD
    .data : ALIGN(4) { LONG(0) *(.data .data.*) *(.bss .bss.* COMMON) . = ALIGN(4); } > MOD
    __mod_end = .;
    ASSERT(__mod_end <= 0x1e800, "acarsrx must end before the RX state at 0x1E800")

    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
