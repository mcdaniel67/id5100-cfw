OUTPUT_FORMAT("elf32-rx-be-ns")
OUTPUT_ARCH(rx)
ENTRY(_beacon_isr_entry)
_f_home_back = 0xfff39bc9;
_f_list_back = 0xfff41e8a;
SECTIONS {
 .api 0xfffcdd00 : { KEEP(*(.text.api)) . = ALIGN(4); }
 .build_id 0xfffcdd18 : { KEEP(*(.build_id)) }   /* data only: a mixed section would be word-swapped as code */
 ASSERT(SIZEOF(.api) == 0x18 && SIZEOF(.build_id) == 32, "API or build record moved")
 .linkcode 0xfffcdd40 : { KEEP(*(.linkcode)) }   /* link4flash.ld is linked for this address; empty without COMPANION */
 .text : ALIGN(4) {
  KEEP(*(.text.isr)) KEEP(*(.text.fswap)) *(.text .text.*) . = ALIGN(4);
 }
 .rodata : ALIGN(4) { *(.rodata .rodata.* C C_*) . = ALIGN(4); }
 __rx_data_load = .;
 .data 0x1e800 : AT(__rx_data_load) { __rx_data_start = .; *(.data .data.*) . = ALIGN(4); __rx_data_end = .; }
 .bss (NOLOAD) : ALIGN(4) { __rx_bss_start = .; *(.bss .bss.* COMMON) . = ALIGN(4); __rx_bss_end = .; }
 __integrated_end = __rx_data_load + SIZEOF(.data);
 ASSERT(__rx_bss_end <= 0x1f800, "RX state exceeds 4 KiB reservation")
 ASSERT(__integrated_end <= 0xffffb000, "integrated payload overlaps platform")
 ASSERT(_beacon_isr_entry == 0xfffcdd00, "ISR API moved")
 ASSERT(_beacon_tick_entry == 0xfffcdd04, "tick API moved")
 ASSERT(_beacon_reset_entry == 0xfffcdd08, "reset API moved")
 ASSERT(_integrated_page_entry == 0xfffcdd0c, "page API moved")
 ASSERT(_integrated_ui_action_entry == 0xfffcdd10, "UI action API moved")
 ASSERT(_integrated_menu_entry == 0xfffcdd14, "menu API moved")
 ASSERT(__integrated_end <= 0xffffaf00, "payload reaches the APRS menu list")
 /DISCARD/ : { *(.modhdr) *(.comment) *(.note*) *(.eh_frame*) }
}
