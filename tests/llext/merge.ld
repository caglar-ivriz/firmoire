/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Joins the sections of all files into one each, as LLEXT needs it */
SECTIONS {
  .text 0 : { *(.text .text.*) }
  .rodata 0 : { *(.rodata .rodata.*) }
  .exported_sym 0 : { KEEP(*(.exported_sym)) }
  .data 0 : { *(.data .data.*) }
  .bss 0 (NOLOAD) : { *(.bss .bss.* COMMON) }
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.note*) *(.debug*) *(.comment) *(.ARM.attributes) *(.rel.ARM.exidx*) *(.rel.debug*) }
}
