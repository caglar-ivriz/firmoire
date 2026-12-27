/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
MEMORY {
  FLASH (rx)  : ORIGIN = 0x80000000, LENGTH = 512K
  RAM   (rwx) : ORIGIN = 0x80400000, LENGTH = 1M
}
_firmware = ORIGIN(FLASH);
_ram_start = ORIGIN(RAM);
_estack = ORIGIN(RAM) + LENGTH(RAM);
_heap_end = _estack - 64K; /* main stack */
ENTRY(_start)
SECTIONS {
  .text : { KEEP(*(.vectors)) *(.text .text.*) *(.rodata .rodata.* .srodata .srodata.*) . = ALIGN(4); } > FLASH
  .aligned (NOLOAD) : { *(.aligned) } > RAM /* first, because RAM begins at a multiple of 32 KB: osal/confined.c */
  .data : { _sdata = .; *(.data .data.*) . = ALIGN(8); __global_pointer$ = . + 0x800; *(.sdata .sdata.*) . = ALIGN(4); _edata = .; } > RAM AT > FLASH
  _sidata = LOADADDR(.data);
  .bss (NOLOAD) : { _sbss = .; *(.sbss .sbss.* .bss .bss.* COMMON) . = ALIGN(4); _ebss = .; } > RAM
  .noinit (NOLOAD) : { *(.noinit) . = ALIGN(16); _heap_start = .; } > RAM
  /DISCARD/ : { *(.eh_frame*) }
}
