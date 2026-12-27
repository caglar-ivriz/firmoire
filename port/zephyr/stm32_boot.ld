/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* The chip starts in its first sector, but the image is in a later one: see stm32_boot.S */
_firmware = _vector_start;
_estack = 0x20000000 + 0x8000; /* only until the image sets its own */
.firmoire_boot DT_REG_ADDR(DT_NODELABEL(firmoire_boot)) :
{
	KEEP(*(.boot.vectors))
	KEEP(*(.boot.text))
} > FIRMOIRE_BOOT
