/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* 480x272 screen of the STM32F746G-DISCO, one byte per pixel in internal RAM,
 * or two in the external RAM. */
#ifndef LCD_H
#define LCD_H
#include <stdint.h>

#define LCD_WIDTH  480
#define LCD_HEIGHT 272
enum { LCD_BACK, LCD_CARD, LCD_TEXT, LCD_DIM, LCD_GREEN, LCD_AMBER, LCD_RED, LCD_BLUE, LCD_COLORS };

void lcd_init(void); /* after board_init() */
/* Drawing is clipped to the screen and becomes visible with lcd_show(). */
void lcd_fill(int x, int y, int w, int h, uint8_t color);
void lcd_text(int x, int y, int scale, uint8_t color, const char *s); /* 8 * scale pixels per letter */
void lcd_show(void);

/* The other way to use the screen: RGB565 pixels in the external RAM. Returns the first of
 * LCD_HEIGHT lines of LCD_WIDTH pixels, not cached, or NULL if the RAM does not work. */
uint16_t *lcd_init_rgb565(void);
#endif
