/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Pins, timing and clock as in ST's BSP (stm32746g_discovery_lcd.c, rk043fn48h.h). */
#include <string.h>
#include "stm32_gpio.h"
#include "font8x8_basic.h"
#include "lcd.h"
#include "sdram.h"

#define HSYNC 41u
#define HBP   13u
#define HFP   32u
#define VSYNC 10u
#define VBP   2u
#define VFP   2u
enum { FORMAT_RGB565 = 2, FORMAT_L8 = 5 }; /* LTDC_LxPFCR */

static uint8_t frame[LCD_HEIGHT][LCD_WIDTH] __attribute__((aligned(32)));
static const uint32_t palette[LCD_COLORS] = {
    [LCD_BACK] = 0x10141C, [LCD_CARD] = 0x222C3C, [LCD_TEXT] = 0xF0F3F8, [LCD_DIM] = 0x98A2B4,
    [LCD_GREEN] = 0x46C35A, [LCD_AMBER] = 0xE8A838, [LCD_RED] = 0xF4695A, [LCD_BLUE] = 0x5A9BFF,
};

static void start(uint32_t address, uint32_t format, uint32_t bytes_per_line) {
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOEEN | RCC_AHB1ENR_GPIOGEN | RCC_AHB1ENR_GPIOIEN |
                    RCC_AHB1ENR_GPIOJEN | RCC_AHB1ENR_GPIOKEN;
    RCC->APB2ENR |= RCC_APB2ENR_LTDCEN;
    (void)RCC->APB2ENR;
    pins_special(GPIOE, 1u << 4, 14, SPEED_HIGH, PULL_NONE);
    pins_special(GPIOG, 1u << 12, 9, SPEED_HIGH, PULL_NONE);
    pins_special(GPIOI, 0xC600, 14, SPEED_HIGH, PULL_NONE); /* 9 10 14 15 */
    pins_special(GPIOJ, 0xEFFF, 14, SPEED_HIGH, PULL_NONE); /* all but 12 */
    pins_special(GPIOK, 0x00F7, 14, SPEED_HIGH, PULL_NONE); /* 0-2 4-7 */

    /* 1 MHz * 192 / 5 / 4 = 9.6 MHz pixel clock */
    RCC->PLLSAICFGR = 192u << RCC_PLLSAICFGR_PLLSAIN_Pos | 4u << RCC_PLLSAICFGR_PLLSAIQ_Pos |
                      5u << RCC_PLLSAICFGR_PLLSAIR_Pos;
    RCC->DCKCFGR1 = (RCC->DCKCFGR1 & ~RCC_DCKCFGR1_PLLSAIDIVR) | RCC_DCKCFGR1_PLLSAIDIVR_0;
    RCC->CR |= RCC_CR_PLLSAION;
    while (!(RCC->CR & RCC_CR_PLLSAIRDY)) {}

    const uint32_t left = HSYNC + HBP, top = VSYNC + VBP;
    LTDC->SSCR = (HSYNC - 1) << 16 | (VSYNC - 1);
    LTDC->BPCR = (left - 1) << 16 | (top - 1);
    LTDC->AWCR = (left + LCD_WIDTH - 1) << 16 | (top + LCD_HEIGHT - 1);
    LTDC->TWCR = (left + LCD_WIDTH + HFP - 1) << 16 | (top + LCD_HEIGHT + VFP - 1);
    LTDC->BCCR = palette[LCD_BACK];
    LTDC_Layer1->WHPCR = (left + LCD_WIDTH - 1) << 16 | left;
    LTDC_Layer1->WVPCR = (top + LCD_HEIGHT - 1) << 16 | top;
    LTDC_Layer1->PFCR = format;
    LTDC_Layer1->CACR = 255;
    LTDC_Layer1->BFCR = 4u << 8 | 5u; /* constant alpha */
    LTDC_Layer1->CFBAR = address;
    LTDC_Layer1->CFBLR = bytes_per_line << 16 | (bytes_per_line + 3);
    LTDC_Layer1->CFBLNR = LCD_HEIGHT;
    for (uint32_t i = 0; i < LCD_COLORS; i++) LTDC_Layer1->CLUTWR = i << 24 | palette[i];
    /* The table is also applied to true color, to each component, if it is on: only for L8. */
    LTDC_Layer1->CR = LTDC_LxCR_LEN | (format == FORMAT_L8 ? LTDC_LxCR_CLUTEN : 0);
    LTDC->SRCR = LTDC_SRCR_IMR;
    LTDC->GCR |= LTDC_GCR_LTDCEN;
    pin_output(GPIOI, 12, 1); /* display on */
    pin_output(GPIOK, 3, 1);  /* backlight */
}
void lcd_init(void) {
    lcd_fill(0, 0, LCD_WIDTH, LCD_HEIGHT, LCD_BACK);
    lcd_show();
    start((uint32_t)frame, FORMAT_L8, LCD_WIDTH);
}
uint16_t *lcd_init_rgb565(void) {
    if (!sdram_init()) return NULL;
    memset((void *)SDRAM_ADDR, 0, LCD_WIDTH * LCD_HEIGHT * 2);
    start(SDRAM_ADDR, FORMAT_RGB565, LCD_WIDTH * 2);
    return (uint16_t *)SDRAM_ADDR;
}

void lcd_fill(int x, int y, int w, int h, uint8_t color) {
    if (x < 0) w += x, x = 0;
    if (y < 0) h += y, y = 0;
    if (w > LCD_WIDTH - x) w = LCD_WIDTH - x;
    if (h > LCD_HEIGHT - y) h = LCD_HEIGHT - y;
    if (w <= 0) return;
    for (; h > 0; h--, y++) memset(&frame[y][x], color, (size_t)w);
}
void lcd_text(int x, int y, int scale, uint8_t color, const char *s) {
    for (; *s; s++, x += 8 * scale) {
        const unsigned char *glyph = font8x8_basic[*s & 0x7F];
        for (int row = 0; row < 8; row++)
            for (int col = 0; col < 8; col++)
                if (glyph[row] >> col & 1) lcd_fill(x + col * scale, y + row * scale, scale, scale, color);
    }
}
/* The display reads RAM, not the data cache. */
void lcd_show(void) { SCB_CleanDCache_by_Addr(frame, sizeof frame); }
