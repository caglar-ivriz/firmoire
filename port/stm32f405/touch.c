/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Touch panel (STMPE811). Pins from Zephyr's description of the board, calibration from ST's firmware. */
#include "board.h"
#include "stm32_gpio.h"
#include "lcd.h"

static void delay_us(uint32_t us) { /* at least */
    for (volatile uint32_t n = us * (CPU_HZ / 1000000) / 4; n; n--) {}
}

/* I2C1 on PB6 (clock) and PB7 (data), 400 kHz. Every wait ends, because a cable or a disturbance must not
 * stop the firmware. After an error the bus is set up again. */
#define ADDRESS 0x82u
static void i2c_init(void) {
    pin_mode(GPIOB, 7, PIN_INPUT);
    GPIOB->OTYPER |= 3u << 6;
    GPIOB->PUPDR = (GPIOB->PUPDR & ~(15u << 12)) | 5u << 12;
    pin_mode(GPIOB, 6, PIN_OUTPUT);
    for (int i = 0; i < 9; i++) { /* a reset may have left the controller in the middle of a byte */
        GPIOB->BSRR = 1u << 22;
        delay_us(5);
        GPIOB->BSRR = 1u << 6;
        delay_us(5);
    }
    pin_special(GPIOB, 6, 4, SPEED_LOW, PULL_UP);
    pin_special(GPIOB, 7, 4, SPEED_LOW, PULL_UP);
    I2C1->CR1 = I2C_CR1_SWRST;
    I2C1->CR1 = 0;
    I2C1->CR2 = 42;
    I2C1->CCR = I2C_CCR_FS | 35; /* 42 MHz / 3 / 35 */
    I2C1->TRISE = 13;            /* 300 ns */
    I2C1->CR1 = I2C_CR1_PE;
}
static bool wait_for(uint32_t flag) {
    for (uint32_t n = 0; n < 20000; n++) { /* about 1 ms; a byte takes 25 us */
        uint32_t s = I2C1->SR1;
        if (s & (I2C_SR1_AF | I2C_SR1_BERR | I2C_SR1_ARLO)) break;
        if (s & flag) return true;
    }
    return false;
}
static bool begin(uint8_t address) {
    I2C1->CR1 |= I2C_CR1_START | I2C_CR1_ACK;
    if (!wait_for(I2C_SR1_SB)) return false;
    I2C1->DR = address;
    return wait_for(I2C_SR1_ADDR);
}
static bool failed(void) {
    I2C1->CR1 |= I2C_CR1_STOP;
    delay_us(10);
    i2c_init();
    return false;
}
static bool put(uint8_t reg, uint8_t value) {
    if (!begin(ADDRESS)) return failed();
    (void)I2C1->SR2;
    I2C1->DR = reg;
    if (!wait_for(I2C_SR1_TXE)) return failed();
    I2C1->DR = value;
    if (!wait_for(I2C_SR1_BTF)) return failed();
    I2C1->CR1 |= I2C_CR1_STOP;
    while (I2C1->CR1 & I2C_CR1_STOP) {}
    return true;
}
static bool get(uint8_t reg, uint8_t *data, uint32_t n) {
    if (!begin(ADDRESS)) return failed();
    (void)I2C1->SR2;
    I2C1->DR = reg;
    if (!wait_for(I2C_SR1_BTF) || !begin(ADDRESS | 1)) return failed();
    if (n == 1) I2C1->CR1 &= ~I2C_CR1_ACK;
    __disable_irq(); /* the stop must be requested during the last byte */
    (void)I2C1->SR2;
    if (n == 1) I2C1->CR1 |= I2C_CR1_STOP;
    __enable_irq();
    for (; n; n--) {
        if (n == 3 || n == 2) {
            /* Two bytes wait in the peripheral, the clock is held: no hurry. */
            if (!wait_for(I2C_SR1_BTF)) return failed();
            if (n == 3) I2C1->CR1 &= ~I2C_CR1_ACK;
            else I2C1->CR1 |= I2C_CR1_STOP;
        } else if (!wait_for(I2C_SR1_RXNE)) return failed();
        *data++ = (uint8_t)I2C1->DR;
    }
    return true;
}
#define ON 0x03u /* register 0x40: on, x and y only */
bool touch_init(void) {
    static const uint8_t setup[][2] = {
        {0x04, 0x00},   /* all clocks on */
        {0x20, 0x49},   /* 12 bits, 80 clocks for each sample */
        {0x21, 0x01},   /* 3.25 MHz */
        {0x17, 0x00},   /* all pins belong to the touch panel */
        {0x41, 0x9A},   /* average of 4; waits 500 us for a touch, 500 us for the voltage */
        {0x4A, 0x01}, {0x4B, 0x01}, {0x4B, 0x00}, /* queue: empty it */
        {0x56, 0x01}, {0x58, 0x01},
    };
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOBEN;
    RCC->APB1ENR |= RCC_APB1ENR_I2C1EN;
    (void)RCC->APB1ENR;
    GPIOB->BSRR = 1u << 6;
    i2c_init();
    uint8_t id[4];
    if (!get(0x00, id, 1) || id[0] != 0x08 || !get(0x01, id, 1) || id[0] != 0x11) return false;
    if (!put(0x03, 0x02)) return false; /* reset, until 0 is written */
    delay_us(10000);
    if (!put(0x03, 0x00)) return false;
    delay_us(2000);
    for (uint32_t i = 0; i < sizeof setup / sizeof setup[0]; i++)
        if (!put(setup[i][0], setup[i][1])) return false;
    /* The chip ignores the first attempt after a reset, and still answers: so look whether it is on. */
    for (int i = 0; i < 20; i++) {
        uint8_t control;
        if (!put(0x40, ON)) return false;
        delay_us(1000);
        if (!get(0x40, &control, 1)) return false;
        if ((control & 0x7F) == ON) return true;
    }
    return false;
}
static int limit(int v, int size) { return v < 0 ? 0 : v < size ? v : size - 1; }
bool touch_read(int *x, int *y) {
    static bool down;
    static int last_x, last_y;
    uint8_t control, count, d[3];
    if (!get(0x40, &control, 1)) return down = false;
    if (!(control & 1)) put(0x40, ON); /* it was reset, by a disturbance for example */
    if (!(control & 0x80)) { /* drop what is left, or the next touch would begin at the old place */
        if (down && put(0x4B, 0x01)) put(0x4B, 0x00);
        return down = false;
    }
    if (!get(0x4C, &count, 1)) return down = false;
    /* A finger adds a point every few ms. The last one counts. */
    if (count > 32) { /* nobody has read for long: all are old, the next call finds new ones */
        if (!put(0x4B, 0x01) || !put(0x4B, 0x00)) return down = false;
        count = 0;
    }
    if (count) {
        while (count--)
            if (!get(0xD7, d, 3)) return down = false;
        uint32_t raw = (uint32_t)d[0] << 16 | (uint32_t)d[1] << 8 | d[2];
        last_x = limit(LCD_WIDTH - ((int)(raw & 0xFFF) - 360) / 11, LCD_WIDTH);
        last_y = limit((3870 - (int)(raw >> 12)) / 15, LCD_HEIGHT);
        down = true;
    }
    *x = last_x;
    *y = last_y;
    return down;
}
