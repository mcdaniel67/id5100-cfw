OUTPUT_FORMAT("elf32-rx-be-ns")
OUTPUT_ARCH(rx)
ENTRY(_util_entry)

/* Headerless utilities. The historical baud utility links at 0x1F800.
 * On integrated builds update-entry links inside the callable module area;
 * its host requires that no RAM module is loaded. */
MEMORY { UTIL (rwx) : ORIGIN = DEFINED(UTIL_ORIGIN) ? UTIL_ORIGIN : 0x1f800, LENGTH = 0x800 }

SECTIONS
{
    .text ORIGIN(UTIL) : { KEEP(*(.text.entry)) *(.text .text.*) . = ALIGN(4); } > UTIL
    .rodata : ALIGN(4) { *(.rodata .rodata.*) . = ALIGN(4); } > UTIL
    .data : ALIGN(4) { LONG(0) *(.data .data.*) *(.bss .bss.* COMMON) . = ALIGN(4); } > UTIL
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
