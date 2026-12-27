/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Random generator, watchdog and temperature: the same in STM32F4 and STM32F7. */
#include "chip.h"
#include "board.h"

/* The generator needs the 48 MHz clock from the PLL. After an error flag, a timeout or a
 * repeated word it is restarted and all of buf is filled again. The flags are sticky, so they
 * may be about any moment since the last call. If restarts do not help, it is broken: fail
 * rather than return bad numbers. */
uint32_t board_entropy_restarts, board_entropy_status; /* status register at the last restart */
static bool entropy_try(uint8_t *p, size_t len) {
    static uint32_t last;
    static bool started;
    if (!started) {
        RCC->AHB2ENR |= RCC_AHB2ENR_RNGEN;
        (void)RCC->AHB2ENR;
        RNG->CR = 0;
        RNG->SR = 0;
        RNG->CR = RNG_CR_RNGEN;
    }
    while (len) {
        uint32_t timeout = CPU_HZ / 1000;
        while (!(RNG->SR & RNG_SR_DRDY) && --timeout) {}
        uint32_t status = RNG->SR, w = RNG->DR;
        if (!timeout || (started && w == last) || (status & (RNG_SR_CECS | RNG_SR_SECS | RNG_SR_CEIS | RNG_SR_SEIS))) {
            board_entropy_status = status;
            started = false;
            return false;
        }
        last = w;
        if (!started) { started = true; continue; } /* the first word is only for comparison */
        for (int i = 0; i < 4 && len; i++, len--, w >>= 8) *p++ = (uint8_t)w;
    }
    return true;
}
bool board_entropy(void *buf, size_t len) {
    for (int tries = 0; tries < 4; tries++) {
        if (entropy_try(buf, len)) return true;
        board_entropy_restarts++;
    }
    return false;
}

/* 8 s nominal. The 32 kHz oscillator may run at up to 47 kHz: at least 5.4 s. */
static bool reset_planned;
void board_watchdog_feed(void) { if (!reset_planned) IWDG->KR = 0xAAAA; }
static void watchdog(uint32_t prescaler, uint32_t reload) {
    DBGMCU->APB1FZ |= DBGMCU_APB1_FZ_DBG_IWDG_STOP; /* pause while a debugger halts the CPU */
    IWDG->KR = 0xCCCC; /* start */
    IWDG->KR = 0x5555; /* unlock */
    IWDG->PR = prescaler;
    IWDG->RLR = reload;
    while (IWDG->SR) {}
    IWDG->KR = 0xAAAA;
}
void board_watchdog_start(void) { watchdog(6, 1000); } /* 32 kHz / 256 */
void board_reset_after(uint32_t ms) {
    reset_planned = true;
    watchdog(3, ms); /* 32 kHz / 32 */
}
bool board_watchdog_fired(void) {
    static bool known, fired;
    if (!known) {
        fired = RCC->CSR & RCC_CSR_IWDGRSTF;
        RCC->CSR |= RCC_CSR_RMVF;
        known = true;
    }
    return fired;
}

/* The factory values are for a supply of 3.3 V: the reference voltage shows how much it differs. */
static uint32_t adc_read(uint32_t channel) { /* 0: failed. Sum of 16 conversions */
    uint32_t sum = 0;
    ADC1->SQR3 = channel;
    for (int i = 0; i < 16; i++) {
        ADC1->SR = 0;
        ADC1->CR2 |= ADC_CR2_SWSTART;
        uint32_t timeout = CPU_HZ / 1000;
        while (!(ADC1->SR & ADC_SR_EOC) && --timeout) {}
        if (!timeout) return 0;
        sum += ADC1->DR;
    }
    return sum;
}
bool board_temperature(int32_t *milli_celsius) {
    if (!(ADC1->CR2 & ADC_CR2_ADON)) {
        RCC->APB2ENR |= RCC_APB2ENR_ADC1EN;
        (void)RCC->APB2ENR;
        ADC123_COMMON->CCR = ADC_CCR_TSVREFE | ADC_CCR_ADCPRE_0; /* clock: 1/4 of the bus */
        ADC1->SMPR1 = 0x07FFFFFF; /* 480 clocks */
        ADC1->CR2 = ADC_CR2_ADON;
        for (volatile uint32_t n = CPU_HZ / 100000; n; n--) {} /* the sensor needs 10 us */
    }
    uint32_t reference = adc_read(17), sensor = adc_read(TEMPERATURE_CHANNEL);
    int32_t at30 = SENSOR_CAL[1], at110 = SENSOR_CAL[2];
    if (!reference || !sensor || at110 <= at30) return false;
    int32_t raw16 = (int32_t)(sensor * SENSOR_CAL[0] / (reference / 16)); /* as at 3.3 V, times 16 */
    *milli_celsius = 30000 + (raw16 - 16 * at30) * 5000 / (at110 - at30);
    return true;
}
