/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* The display and the touch controller of the ST25DV-DISCOVERY: writes pictures and reads them back
 * from the display's own memory. */
#include "board.h"
#include "chip.h"
#include "lcd.h"

static uint16_t line[LCD_WIDTH], back[LCD_WIDTH];
static uint32_t seed;
static uint16_t next(void) {
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return (uint16_t)seed;
}
static uint32_t picture(uint32_t start, uint32_t *cycles) { /* number of wrong pixels */
    uint32_t wrong = 0;
    seed = start;
    *cycles = 0;
    for (int y = 0; y < LCD_HEIGHT; y++) {
        for (int x = 0; x < LCD_WIDTH; x++) line[x] = next();
        uint32_t t = DWT->CYCCNT;
        lcd_draw(0, y, LCD_WIDTH, 1, line);
        *cycles += DWT->CYCCNT - t;
    }
    seed = start;
    for (int y = 0; y < LCD_HEIGHT; y++) {
        lcd_read(0, y, LCD_WIDTH, 1, back);
        for (int x = 0; x < LCD_WIDTH; x++) {
            uint16_t want = next();
            if (back[x] != want && wrong++ < 4) kprintf("display: %d,%d is %x, not %x\n", x, y, back[x], want);
        }
    }
    return wrong;
}
int main(void) {
    board_init();
#ifdef LCD_KEEP_PICTURE /* only answers "tools/board.py screen", about the picture that is there already */
    lcd_init();
    for (;;) {
        lcd_service();
        board_watchdog_feed(); /* the other firmware may have started it */
    }
#endif
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    lcd_init();
    uint32_t wrong = 0, cycles = 0;
    lcd_read(0, 0, LCD_WIDTH, 1, back);
    for (int x = 0; x < LCD_WIDTH; x++) wrong += back[x] != 0;
    for (uint32_t i = 1; i <= 5; i++) wrong += picture(i * 0x9E3779B9u, &cycles);
    kprintf("display: %u wrong pixels, one picture takes %u us\n", wrong, cycles / (CPU_HZ / 1000000));

    /* Color bars, white frame, and a mark in the upper left corner */
    static const uint16_t bars[] = {0xF800, 0x07E0, 0x001F, 0xFFFF, 0x0000};
    for (int y = 0; y < LCD_HEIGHT; y++) {
        for (int x = 0; x < LCD_WIDTH; x++)
            line[x] = !x || !y || x == LCD_WIDTH - 1 || y == LCD_HEIGHT - 1 || (x < 40 && y < 20) ? 0xFFFF : bars[x / 64];
        lcd_draw(0, y, LCD_WIDTH, 1, line);
    }
    bool touch = touch_init();
    int x = 0, y = 0;
    uint32_t t = DWT->CYCCNT;
    bool down = touch_read(&x, &y);
    t = DWT->CYCCNT - t;
    kprintf("touch: %s, %s, one reading takes %u us\n", touch ? "answers" : "NO ANSWER", down ? "touched" : "not touched",
            t / (CPU_HZ / 1000000));
    board_exit(!wrong && touch);
}
