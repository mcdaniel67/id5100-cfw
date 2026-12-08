OUTPUT_FORMAT("elf32-rx-be-ns")
OUTPUT_ARCH(rx)
ENTRY(_beacon_isr_entry)
SECTIONS
{
    .text 0xfffcdd00 : ALIGN(4) {
        KEEP(*(.text.api))
        KEEP(*(.text.isr))
        *(.text .text.*)
        . = ALIGN(4);
    }
    .rodata : ALIGN(4) { *(.rodata .rodata.*) . = ALIGN(4); }
    __beacon_end = .;
    .data : { *(.data .data.*) }
    .bss : { *(.bss .bss.* COMMON) }
    ASSERT(SIZEOF(.data) == 0, "beacon has writable data outside its pool")
    ASSERT(SIZEOF(.bss) == 0, "beacon has bss outside its pool")
    ASSERT(_beacon_isr_entry == 0xfffcdd00, "ISR API moved")
    ASSERT(_beacon_tick_entry == 0xfffcdd04, "tick API moved")
    ASSERT(_beacon_reset_entry == 0xfffcdd08, "reset API moved")
    ASSERT(__beacon_end <= 0xffffb000, "beacon overlaps debug platform")
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
