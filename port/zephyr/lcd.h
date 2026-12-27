/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* The display that the devicetree names as zephyr,display */
#ifndef LCD_H
#define LCD_H
#include <stdint.h>
#include <zephyr/devicetree.h>

#define LCD_ROTATED (DT_NODE_HAS_PROP(DT_CHOSEN(zephyr_display), rotation) && \
                     DT_PROP_OR(DT_CHOSEN(zephyr_display), rotation, 0) % 180 != 0)
#define LCD_WIDTH  (LCD_ROTATED ? DT_PROP(DT_CHOSEN(zephyr_display), height) : DT_PROP(DT_CHOSEN(zephyr_display), width))
#define LCD_HEIGHT (LCD_ROTATED ? DT_PROP(DT_CHOSEN(zephyr_display), width) : DT_PROP(DT_CHOSEN(zephyr_display), height))

void lcd_init(void); /* black */
void lcd_draw(int x, int y, int w, int h, const uint16_t *rgb565);
void lcd_service(void);
#endif
