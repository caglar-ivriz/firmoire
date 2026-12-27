/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* 320x240 screen (ILI9341, over SPI) of the ST25DV-DISCOVERY. The picture is
 * only in the display's own memory: the chip has too little RAM for a copy. */
#ifndef LCD_H
#define LCD_H
#include <stdint.h>

#define LCD_WIDTH  320
#define LCD_HEIGHT 240

void lcd_init(void); /* after board_init(); black. Takes 0.2 s */
void lcd_draw(int x, int y, int w, int h, const uint16_t *rgb565);
void lcd_read(int x, int y, int w, int h, uint16_t *rgb565); /* what the display has. Slow, for tests */
void lcd_service(void); /* call it often: answers "tools/board.py screen" */
#endif
