/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#ifndef STM32_CONSOLE_H
#define STM32_CONSOLE_H
#include <stdint.h>
/* Serial port at 115200 baud with input by DMA; also provides board_putc(), board_getc(), board_reset() and
 * board_exit(). First set the clocks and the pins. clock: of the bus that the USART is on. In chip.h:
 *   CONSOLE                         the USART
 *   CONSOLE_RX_STREAM, _CHANNEL     DMA2 stream and channel that serve its receiver
 *   CONSOLE_RING_SECTION            if the buffer must not be in .bss: the DMA must reach it, and no cache cover it */
void console_init(uint32_t clock);
#endif
