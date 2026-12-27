/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Clock, pins and LEDs of the ST25DV-DISCOVERY. The rest is in port/common/stm32*.c. */
#include "board.h"
#include "stm32_console.h"
#include "stm32_gpio.h"

void board_early_init(void) {
#if __FPU_USED
    SCB->CPACR |= 15u << 20;
    __DSB();
    __ISB();
#endif
}

/* 168 MHz from the internal 16 MHz oscillator, like the other port. The PLL also provides 48 MHz (for the RNG). */
static void clock_init(void) {
    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    (void)RCC->APB1ENR;
    PWR->CR |= PWR_CR_VOS; /* scale 1 */
    RCC->PLLCFGR = 16u << RCC_PLLCFGR_PLLM_Pos | 336u << RCC_PLLCFGR_PLLN_Pos |
                   7u << RCC_PLLCFGR_PLLQ_Pos; /* PLLP = 0: divide by 2; from the internal oscillator */
    RCC->CR |= RCC_CR_PLLON;
    while (!(RCC->CR & RCC_CR_PLLRDY)) {}
    FLASH->ACR = FLASH_ACR_LATENCY_5WS | FLASH_ACR_PRFTEN | FLASH_ACR_ICEN | FLASH_ACR_DCEN;
    while ((FLASH->ACR & FLASH_ACR_LATENCY) != FLASH_ACR_LATENCY_5WS) {}
    RCC->CFGR = RCC_CFGR_PPRE1_DIV4 | RCC_CFGR_PPRE2_DIV2; /* 42 and 84 MHz */
    RCC->CFGR |= RCC_CFGR_SW_PLL;
    while ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL) {}
}

void board_init(void) {
    clock_init();
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOCEN;
    RCC->APB2ENR |= RCC_APB2ENR_USART6EN;
    (void)RCC->APB2ENR;
    pin_special(GPIOC, 6, 8, SPEED_LOW, PULL_NONE); /* TX: ST-LINK virtual COM port */
    pin_special(GPIOC, 7, 8, SPEED_LOW, PULL_NONE); /* RX */
    console_init(CPU_HZ / 2);
}

void board_led(unsigned index, bool on) { /* PC13 orange, PC4 yellow */
    static const uint8_t pins[BOARD_HAS_LED] = {13, 4};
    if (index >= BOARD_HAS_LED) return;
    pin_output(GPIOC, pins[index], on);
}
