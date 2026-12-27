/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Placeholder addresses, unmapped on the target so that a missed relocation
 * faults instead of silently working. The loader checks whether a module fits into the slots. */
MEMORY {
  FLASH (rx)  : ORIGIN = 0x10000000, LENGTH = 16M
  RAM   (rwx) : ORIGIN = 0x60000000, LENGTH = 256K
}
ENTRY(module_entry)
SECTIONS {
  .text : { KEEP(*(.rodata.module_entry .srodata.module_entry)) KEEP(*(.rodata.module_contains)) . = ALIGN(4); KEEP(*(.rodata.module_needs .srodata.module_needs)) *(.text .text.*) *(.rodata .rodata.* .srodata .srodata.*) . = ALIGN(4);
    module_constructors = .; KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*))) KEEP(*(.init_array)) module_constructors_end = .;
  } > FLASH
  .data : ALIGN(4) { KEEP(*(.data.module_needs .sdata.module_needs)) /* so that the packer can refuse it */ *(.data .data.* .sdata .sdata.*) . = ALIGN(4); } > RAM AT > FLASH
  .bss (NOLOAD) : { *(.sbss .sbss.* .bss .bss.* COMMON) . = ALIGN(4); } > RAM
  /* Not supported: kept so that the packer sees and refuses them. */
  .ctors : { KEEP(*(.preinit_array* .ctors*)) } > FLASH
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.note*) }
}
