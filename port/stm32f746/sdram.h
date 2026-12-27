/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* External RAM of the STM32F746G-DISCO: 8 MB, 16 bits wide, not cached. */
#ifndef SDRAM_H
#define SDRAM_H
#include <stdbool.h>
#define SDRAM_ADDR 0xC0000000u
#define SDRAM_SIZE 0x00800000u
bool sdram_init(void); /* after board_init(); false: it does not work */
#endif
