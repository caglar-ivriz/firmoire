/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* External 16 MB QSPI flash, memory-mapped at 0x90000000. */
#ifndef QSPI_H
#define QSPI_H
#include <stdbool.h>
#include <stdint.h>

#define QSPI_ADDR 0x90000000u
#define QSPI_SIZE 0x01000000u

/* Identifies the chip and maps it for reading and execution. Returns its JEDEC ID, or 0
 * if it is not one of the two types used on this board. */
uint32_t qspi_init(void);

/* Return false on error. The caller checks the range. addr is the mapped address.
 * While they work, nothing in the external flash can run or be read, so interrupts are
 * off: about 0.7 s (at most 3 s) for each 64 KB sector, 0.5 ms (at most 5 ms) for each
 * page of 256 bytes. */
bool qspi_erase(uint32_t addr, uint32_t size); /* whole 64 KB sectors */
bool qspi_program(uint32_t addr, const void *src, uint32_t size); /* src: not in the external flash */
#endif
