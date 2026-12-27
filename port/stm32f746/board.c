/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Clock, pins and LED of the STM32F746G-DISCO. The rest is in port/common/stm32*.c. */
#include "board.h"
#include "stm32_console.h"
#include "stm32_gpio.h"
#include "qspi.h"

void board_early_init(void) {
#if __FPU_USED
    SCB->CPACR |= 15u << 20;
    __DSB();
    __ISB();
#endif
    SCB_EnableICache();
    SCB_EnableDCache();
}

/* 216 MHz from the internal 16 MHz oscillator: accurate enough for the UART,
 * and independent of the crystal. The PLL also provides 48 MHz (for the RNG). */
static void clock_init(void) {
    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    (void)RCC->APB1ENR;
    PWR->CR1 |= PWR_CR1_VOS; /* scale 1 */

    RCC->PLLCFGR = (RCC->PLLCFGR & ~(RCC_PLLCFGR_PLLM | RCC_PLLCFGR_PLLN | RCC_PLLCFGR_PLLP |
                                     RCC_PLLCFGR_PLLQ | RCC_PLLCFGR_PLLSRC)) |
                   16u << RCC_PLLCFGR_PLLM_Pos | 432u << RCC_PLLCFGR_PLLN_Pos |
                   9u << RCC_PLLCFGR_PLLQ_Pos; /* PLLP = 0: divide by 2 */
    RCC->CR |= RCC_CR_PLLON;

    PWR->CR1 |= PWR_CR1_ODEN;
    while (!(PWR->CSR1 & PWR_CSR1_ODRDY)) {}
    PWR->CR1 |= PWR_CR1_ODSWEN;
    while (!(PWR->CSR1 & PWR_CSR1_ODSWRDY)) {}
    while (!(RCC->CR & RCC_CR_PLLRDY)) {}

    FLASH->ACR = FLASH_ACR_LATENCY_7WS | FLASH_ACR_PRFTEN | FLASH_ACR_ARTEN;
    while ((FLASH->ACR & FLASH_ACR_LATENCY) != FLASH_ACR_LATENCY_7WS) {}
    RCC->CFGR = RCC_CFGR_PPRE1_DIV4 | RCC_CFGR_PPRE2_DIV2; /* 54 and 108 MHz */
    RCC->CFGR |= RCC_CFGR_SW_PLL;
    while ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL) {}
}

void board_init(void) {
    clock_init();
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOBEN;
    RCC->APB2ENR |= RCC_APB2ENR_USART1EN;
    (void)RCC->APB2ENR;
    pin_special(GPIOA, 9, 7, SPEED_LOW, PULL_NONE); /* TX: ST-LINK virtual COM port */
    pin_special(GPIOB, 7, 7, SPEED_LOW, PULL_NONE); /* RX */
    console_init(CPU_HZ / 2);
#ifdef SLOTS_IN_QSPI
    if (!qspi_init()) {
        kprintf("board: no external flash\n");
        board_exit(false);
    }
#endif
}

void board_led(unsigned index, bool on) { /* PI1 green */
    if (index >= BOARD_HAS_LED) return;
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOIEN;
    (void)RCC->AHB1ENR;
    pin_output(GPIOI, 1, on);
}
