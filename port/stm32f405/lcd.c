/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Pins from Zephyr's description of the board (boards/st/st25dv_mb1283_disco). Orientation and voltages are
 * those of the firmware that ST delivers with it. */
#include "board.h"
#include "stm32_gpio.h"
#include "lcd.h"

/* Display: SPI2. PB12 select, PB13 clock, PC3 data (both directions), PC0 data/command, PC1 reset */
#define SELECT(on)  (GPIOB->BSRR = 1u << (12 + 16 * (on)))
#define CLOCK(on)   (GPIOB->BSRR = 1u << (13 + 16 * !(on)))
#define COMMAND(on) (GPIOC->BSRR = 1u << (0 + 16 * (on)))
#define RESET(on)   (GPIOC->BSRR = 1u << (1 + 16 * (on)))
static void delay_us(uint32_t us) { /* at least */
    for (volatile uint32_t n = us * (CPU_HZ / 1000000) / 4; n; n--) {}
}

static void spi_idle(void) {
    while (!(SPI2->SR & SPI_SR_TXE)) {}
    while (SPI2->SR & SPI_SR_BSY) {}
}
static void spi_width(uint32_t dff) { /* only while idle */
    SPI2->CR1 &= ~SPI_CR1_SPE;
    SPI2->CR1 = (SPI2->CR1 & ~SPI_CR1_DFF) | dff;
    SPI2->CR1 |= SPI_CR1_SPE;
}
static void command(uint8_t c, const uint8_t *data, uint32_t n) { /* stays selected */
    SELECT(0);
    COMMAND(1);
    SELECT(1);
    SPI2->DR = c;
    spi_idle();
    COMMAND(0);
    for (; n; n--) {
        SPI2->DR = *data++;
        spi_idle();
    }
}
static void window(int x, int y, int w, int h) {
    int r = x + w - 1, b = y + h - 1;
    command(0x2A, (const uint8_t[]){(uint8_t)(x >> 8), (uint8_t)x, (uint8_t)(r >> 8), (uint8_t)r}, 4);
    command(0x2B, (const uint8_t[]){(uint8_t)(y >> 8), (uint8_t)y, (uint8_t)(b >> 8), (uint8_t)b}, 4);
}
static bool inside(int x, int y, int w, int h) {
    return x >= 0 && y >= 0 && w > 0 && h > 0 && w <= LCD_WIDTH - x && h <= LCD_HEIGHT - y;
}
static void pixels(int x, int y, int w, int h, const uint16_t *p, uint32_t step) {
    window(x, y, w, h);
    command(0x2C, NULL, 0);
    spi_width(SPI_CR1_DFF);
    for (int n = w * h; n; n--, p += step) {
        while (!(SPI2->SR & SPI_SR_TXE)) {}
        SPI2->DR = *p;
    }
    spi_idle();
    SELECT(0);
    spi_width(0);
}
void lcd_draw(int x, int y, int w, int h, const uint16_t *rgb565) {
    if (inside(x, y, w, h)) pixels(x, y, w, h, rgb565, 1);
}

/* The display answers on the data line. Clocked by hand: reading is slow anyway, 150 ns for each bit. */
static uint32_t read_bits(uint32_t n) {
    uint32_t v = 0;
    while (n--) {
        CLOCK(0);
        for (int i = 0; i < 6; i++) __NOP();
        v = v << 1 | (GPIOC->IDR >> 3 & 1);
        CLOCK(1);
        for (int i = 0; i < 6; i++) __NOP();
    }
    return v;
}
void lcd_read(int x, int y, int w, int h, uint16_t *rgb565) {
    if (!inside(x, y, w, h)) return;
    window(x, y, w, h);
    command(0x2E, NULL, 0);
    pin_mode(GPIOC, 3, PIN_INPUT);
    CLOCK(0);
    pin_mode(GPIOB, 13, PIN_OUTPUT);
    read_bits(8); /* means nothing */
    for (int n = w * h; n; n--) { /* one byte for each color */
        uint32_t c = read_bits(24);
        *rgb565++ = (uint16_t)(c >> 8 & 0xF800) | (c >> 5 & 0x07E0) | (c >> 3 & 0x001F);
    }
    SELECT(0);
    pin_mode(GPIOB, 13, PIN_SPECIAL);
    pin_mode(GPIOC, 3, PIN_SPECIAL);
}

/* The debugger writes the number of a line + 1 and waits for 0. */
volatile uint32_t lcd_wanted;
uint16_t lcd_line[LCD_WIDTH];
void lcd_service(void) {
    if (!lcd_wanted) return;
    lcd_read(0, (int)lcd_wanted - 1, LCD_WIDTH, 1, lcd_line);
    __DMB();
    lcd_wanted = 0;
}

void lcd_init(void) {
    static const uint8_t setup[] = { /* command, number of bytes, bytes */
        0xCB, 5, 0x39, 0x2C, 0x00, 0x34, 0x02,  /* power control A */
        0xC0, 1, 0x18,  0xC1, 1, 0x11,          /* power */
        0xC5, 2, 0x3E, 0x15,                    /* VCOM */
        0x36, 1, 0x28,                          /* landscape, order of the colors */
        0x3A, 1, 0x55,                          /* 16 bits for each pixel */
        0xB1, 2, 0x00, 0x1B,                    /* 70 pictures/s */
        0xB6, 3, 0x0A, 0x82, 0x27,
        0x26, 1, 0x01,                          /* gamma */
        0xE0, 15, 0x0F, 0x3A, 0x36, 0x0B, 0x0D, 0x06, 0x4C, 0x91, 0x31, 0x08, 0x10, 0x04, 0x11, 0x0C, 0x00,
        0xE1, 15, 0x00, 0x06, 0x0A, 0x05, 0x12, 0x09, 0x2C, 0x92, 0x3F, 0x08, 0x0E, 0x0B, 0x2E, 0x33, 0x0F,
        0
    };
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOBEN | RCC_AHB1ENR_GPIOCEN;
    RCC->APB1ENR |= RCC_APB1ENR_SPI2EN;
    (void)RCC->APB1ENR;
    SELECT(0);
#ifdef LCD_KEEP_PICTURE /* to read what another firmware has drawn: see firmware/display */
    RESET(0);
#else
    RESET(1);
#endif
    pin_mode(GPIOB, 12, PIN_OUTPUT);
    pin_mode(GPIOC, 0, PIN_OUTPUT);
    pin_mode(GPIOC, 1, PIN_OUTPUT);
    pin_special(GPIOB, 13, 5, SPEED_HIGH, PULL_NONE);
    pin_special(GPIOC, 3, 5, SPEED_HIGH, PULL_NONE);
    SPI2->CR1 = SPI_CR1_BIDIMODE | SPI_CR1_BIDIOE | SPI_CR1_SSM | SPI_CR1_SSI | SPI_CR1_MSTR; /* 21 MHz */
    SPI2->CR1 |= SPI_CR1_SPE;
#ifdef LCD_KEEP_PICTURE
    (void)setup;
    return;
#endif
    delay_us(20);
    RESET(0);
    delay_us(120000);
    for (const uint8_t *s = setup; *s; s += 2 + s[1]) command(s[0], s + 2, s[1]);
    command(0x11, NULL, 0); /* wake up */
    SELECT(0);
    delay_us(120000);
    static const uint16_t black;
    pixels(0, 0, LCD_WIDTH, LCD_HEIGHT, &black, 0);
    command(0x29, NULL, 0); /* on */
    SELECT(0);
}
