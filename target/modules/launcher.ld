OUTPUT_FORMAT("elf32-rx-be-ns")
OUTPUT_ARCH(rx)
ENTRY(_page)

/* Keep the link4 DTC vector and transmit buffer in RAM. The RAM stubs
 * call the companion code immediately after MAIN's six four-byte API slots. */
MEMORY
{
    ROM (rx) : ORIGIN = 0xfffcdd18, LENGTH = 0x2400
    MOD (rwx) : ORIGIN = 0x1d000, LENGTH = 0x1448
}

SECTIONS
{
    .modhdr 0x1d000 : { KEEP(*(.modhdr)) } > MOD
    ASSERT(SIZEOF(.modhdr) == 16, "link4 is an RMOD (page + tick) module")
    /* Build stamps SHA-256 of the paired ROM here for loader identity. */
    .romid 0x1d010 (READONLY) : { LONG(0x4c524f4d) . += 32; } > MOD
    .dtcv231 0x1d39c : { KEEP(*(.dtcv231)) } > MOD
    ASSERT(SIZEOF(.dtcv231) == 4, "missing RXI4 DTC vector")
    .dtcv232 0x1d3a0 : { KEEP(*(.dtcv232)) } > MOD
    ASSERT(SIZEOF(.dtcv232) == 4, "missing TXI4 DTC vector")
    .data 0x1d3a4 : ALIGN(4) { LONG(0) *(.data .data.*) *(.bss .bss.* COMMON) . = ALIGN(4); } > MOD
    .text : ALIGN(4) { *(STUB) . = ALIGN(4); } > MOD
    __mod_end = .;
    ASSERT(__mod_end <= 0x1e300, "launcher overlaps its receive ring at 0x1E300")

    .panel : ALIGN(4) { *(LOWTEXT .text .text.*) . = ALIGN(4); } > ROM
    .constants : ALIGN(4) { *(C C.* .rodata .rodata.*) . = ALIGN(4); } > ROM
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
