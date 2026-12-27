/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
MEMORY {
  BOOT  (rx)  : ORIGIN = 0x08000000, LENGTH = 16K
  FLASH (rx)  : ORIGIN = 0x08010000, LENGTH = 192K
  CCM   (rw)  : ORIGIN = 0x10008000, LENGTH = 32K
  RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 128K
}
_firmware = ORIGIN(FLASH); /* for stm32_boot.S */
_ram_start = ORIGIN(RAM);
_estack = ORIGIN(RAM) + LENGTH(RAM);
_heap_end = _estack - 16K; /* main stack */
ENTRY(boot_entry)
SECTIONS {
  .boot : { KEEP(*(.boot.vectors)) KEEP(*(.boot.text)) } > BOOT
  .text : { KEEP(*(.vectors)) *(.text .text.*) *(.rodata .rodata.*) . = ALIGN(8); KEEP(*(.packages)) . = ALIGN(4); } > FLASH
  .aligned (NOLOAD) : { *(.aligned) } > RAM /* first, because RAM begins at a multiple of 32 KB: osal/confined.c */
  .data : { _sdata = .; *(.data .data.*) . = ALIGN(4); _edata = .; } > RAM AT > FLASH
  _sidata = LOADADDR(.data);
  .bss (NOLOAD) : { _sbss = .; *(.bss .bss.* COMMON) . = ALIGN(8); _ebss = .; _heap_start = .; } > RAM
  .noinit (NOLOAD) : { *(.noinit) } > CCM
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) }
}
