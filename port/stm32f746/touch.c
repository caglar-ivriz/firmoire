/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Touch panel (FT5336, on I2C3: PH7 clock, PH8 data). Pins and swapped axes as in ST's BSP (stm32746g_discovery_ts.c). */
#include "stm32_gpio.h"
#include "board.h"

#define ADDRESS 0x70u

/* Every wait ends, because a disturbance must not stop the firmware. Switching the peripheral off
 * and on frees it after an error. */
static bool wait_for(uint32_t flag) {
    for (uint32_t n = 0; n < 40000; n++) { /* over 1 ms; a byte takes 25 us */
        uint32_t s = I2C3->ISR;
        if (s & (I2C_ISR_NACKF | I2C_ISR_BERR | I2C_ISR_ARLO)) break;
        if (s & flag) return true;
    }
    I2C3->CR1 = 0;
    for (int i = 0; i < 3; i++) (void)I2C3->CR1;
    I2C3->CR1 = I2C_CR1_PE;
    return false;
}
static bool get(uint8_t reg, uint8_t *data, uint32_t n) {
    I2C3->CR2 = ADDRESS | 1u << I2C_CR2_NBYTES_Pos | I2C_CR2_START;
    if (!wait_for(I2C_ISR_TXIS)) return false;
    I2C3->TXDR = reg;
    if (!wait_for(I2C_ISR_TC)) return false;
    I2C3->CR2 = ADDRESS | n << I2C_CR2_NBYTES_Pos | I2C_CR2_RD_WRN | I2C_CR2_AUTOEND | I2C_CR2_START;
    for (; n; n--) {
        if (!wait_for(I2C_ISR_RXNE)) return false;
        *data++ = (uint8_t)I2C3->RXDR;
    }
    if (!wait_for(I2C_ISR_STOPF)) return false;
    I2C3->ICR = I2C_ICR_STOPCF;
    return true;
}
bool touch_init(void) {
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOHEN;
    RCC->APB1ENR |= RCC_APB1ENR_I2C3EN;
    (void)RCC->APB1ENR;
    GPIOH->OTYPER |= 3u << 7;
    pins_special(GPIOH, 1u << 7 | 1u << 8, 4, SPEED_LOW, PULL_UP);
    I2C3->CR1 = 0;
    I2C3->TIMINGR = 0x5033040B; /* about 400 kHz from 54 MHz */
    I2C3->CR1 = I2C_CR1_PE;
    uint8_t id = 0;
    for (int i = 0; i < 300 && !(get(0xA8, &id, 1) && id == 0x51); i++) /* it needs up to 300 ms after power-on */
        for (volatile uint32_t n = CPU_HZ / 1000 / 4; n; n--) {}
    return id == 0x51;
}
bool touch_read(int *x, int *y) {
    uint8_t d[5]; /* number of fingers; first finger: event and x, y */
    if (!get(0x02, d, sizeof d) || !(d[0] & 15) || (d[0] & 15) > 5) return false;
    int across = (d[3] & 15) << 8 | d[4], down = (d[1] & 15) << 8 | d[2];
    *x = across < 480 ? across : 479;
    *y = down < 272 ? down : 271;
    return true;
}
