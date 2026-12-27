/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "board.h"
#include "ui.h"
#ifdef BOARD_HAS_LCD
#include <stdio.h>
#include "lcd.h"

#define CARD_W 140
#define CARD_H 96

void ui_init(void) {
    lcd_init();
    lcd_text(16, 12, 3, LCD_TEXT, "Firmoire");
    lcd_show();
}
void ui_network(const char *text) {
    lcd_fill(0, 42, LCD_WIDTH, 12, LCD_BACK);
    lcd_text(16, 44, 1, LCD_DIM, text);
    lcd_show();
}
void ui_module(unsigned index, const char *name, const char *contents, uint32_t version, const char *state) {
    int x = 16 + (int)index * (CARD_W + 14), y = 64;
    char text[12] = "-";
    if (version) snprintf(text, sizeof text, "v%u", (unsigned)version);
    lcd_fill(x, y, CARD_W, CARD_H, LCD_CARD);
    lcd_text(x + 10, y + 6, 2, LCD_TEXT, name);
    lcd_text(x + 10, y + 25, 1, LCD_DIM, contents);
    lcd_text(x + 10, y + 37, 5, version ? LCD_GREEN : LCD_DIM, text);
    lcd_text(x + 10, y + 83, 1, LCD_DIM, state);
    lcd_show();
}
void ui_message(ui_tone_t tone, const char *text, const char *detail) {
    static const uint8_t color[] = {LCD_TEXT, LCD_BLUE, LCD_GREEN, LCD_AMBER};
    lcd_fill(0, 176, LCD_WIDTH, LCD_HEIGHT - 176, LCD_BACK);
    lcd_text(16, 184, 2, color[tone], text);
    lcd_text(16, 212, 1, LCD_DIM, detail);
    lcd_show();
}
void ui_progress(unsigned percent) {
    const int w = LCD_WIDTH - 32;
    lcd_fill(16, 244, w, 10, LCD_CARD);
    lcd_fill(16, 244, w * (int)percent / 100, 10, LCD_BLUE);
    lcd_show();
}
#else
void ui_init(void) {}
void ui_network(const char *text) { (void)text; }
void ui_module(unsigned index, const char *name, const char *contents, uint32_t version, const char *state) { (void)index, (void)name, (void)contents, (void)version, (void)state; }
void ui_message(ui_tone_t tone, const char *text, const char *detail) { (void)tone, (void)text, (void)detail; }
void ui_progress(unsigned percent) { (void)percent; }
#endif
