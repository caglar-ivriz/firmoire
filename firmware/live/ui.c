/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "board.h"
#include "ui.h"
#ifdef BOARD_HAS_LCD
#include <stdio.h>
#include "lcd.h"

#define CARD_W 216
#define CARD_H 104
#define BAR_Y  244

void ui_init(void) {
    lcd_init();
    lcd_text(16, 14, 3, LCD_TEXT, "Firmoire");
    lcd_text(248, 26, 1, LCD_DIM, "modules updated one by one");
    lcd_show();
}
void ui_module(unsigned index, const char *name, const char *contents, int state, uint32_t version) {
    int x = 16 + (int)index * (CARD_W + 16), y = 56;
    char text[12] = "-";
    if (state == UI_RUNNING) snprintf(text, sizeof text, "v%u", (unsigned)version);
    lcd_fill(x, y, CARD_W, CARD_H, LCD_CARD);
    lcd_text(x + 12, y + 8, 2, LCD_TEXT, name);
    lcd_text(x + 12, y + 28, 1, LCD_DIM, contents);
    lcd_text(x + 12, y + 41, 5, state == UI_RUNNING ? LCD_GREEN : LCD_DIM, text);
    lcd_text(x + 12, y + 88, 1, state == UI_STARTING ? LCD_AMBER : LCD_DIM,
             state == UI_RUNNING ? "running" : state == UI_STARTING ? "starting" : "not installed");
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
    lcd_fill(16, BAR_Y, w, 10, LCD_CARD);
    lcd_fill(16, BAR_Y, w * (int)percent / 100, 10, LCD_BLUE);
    lcd_show();
}
#else
void ui_init(void) {}
void ui_module(unsigned index, const char *name, const char *contents, int state, uint32_t version) { (void)index, (void)name, (void)contents, (void)state, (void)version; }
void ui_message(ui_tone_t tone, const char *text, const char *detail) { (void)tone, (void)text, (void)detail; }
void ui_progress(unsigned percent) { (void)percent; }
#endif
