/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Pins and commands as in ST's BSP (stm32746g_discovery_sdram.c). The clock is 72 MHz, because
 * 108 MHz would be above the 100 MHz that the FMC allows. */
#include "stm32_gpio.h"
#include "sdram.h"

static void command(uint32_t mode, uint32_t refreshes, uint32_t value) {
    while (FMC_Bank5_6->SDSR & FMC_SDSR_BUSY) {}
    FMC_Bank5_6->SDCMR = mode | FMC_SDCMR_CTB1 | (refreshes - 1) << FMC_SDCMR_NRFS_Pos | value << FMC_SDCMR_MRD_Pos;
    while (FMC_Bank5_6->SDSR & FMC_SDSR_BUSY) {}
}
/* Normal memory instead of the default, device memory, which allows no unaligned access. */
static void allow_unaligned(void) {
    uint32_t masked = __get_PRIMASK();
    __disable_irq();
    __DMB();
    MPU->RNR = 2; /* 0 and 1: qspi.c */
    MPU->RBAR = SDRAM_ADDR;
    MPU->RASR = MPU_RASR_XN_Msk | 1u << MPU_RASR_AP_Pos | 1u << MPU_RASR_TEX_Pos | 22u << MPU_RASR_SIZE_Pos | MPU_RASR_ENABLE_Msk;
    MPU->CTRL = MPU_CTRL_PRIVDEFENA_Msk | MPU_CTRL_ENABLE_Msk;
    __DSB();
    __ISB();
    __set_PRIMASK(masked);
}

bool sdram_init(void) {
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOCEN | RCC_AHB1ENR_GPIODEN | RCC_AHB1ENR_GPIOEEN | RCC_AHB1ENR_GPIOFEN |
                    RCC_AHB1ENR_GPIOGEN | RCC_AHB1ENR_GPIOHEN;
    RCC->AHB3ENR |= RCC_AHB3ENR_FMCEN;
    (void)RCC->AHB3ENR;
    pins_special(GPIOC, 1u << 3, 12, SPEED_VERY_HIGH, PULL_UP);
    pins_special(GPIOD, 0xC703, 12, SPEED_VERY_HIGH, PULL_UP); /* 0 1 8-10 14 15 */
    pins_special(GPIOE, 0xFF83, 12, SPEED_VERY_HIGH, PULL_UP); /* 0 1 7-15 */
    pins_special(GPIOF, 0xF83F, 12, SPEED_VERY_HIGH, PULL_UP); /* 0-5 11-15 */
    pins_special(GPIOG, 0x8133, 12, SPEED_VERY_HIGH, PULL_UP); /* 0 1 4 5 8 15 */
    pins_special(GPIOH, 0x0028, 12, SPEED_VERY_HIGH, PULL_UP); /* 3 5 */

    /* 12 row and 8 column bits, 16 data bits, 4 banks, CAS latency 2, clock HCLK / 3 */
    FMC_Bank5_6->SDCR[0] = FMC_SDCR1_NR_0 | FMC_SDCR1_MWID_0 | FMC_SDCR1_NB | FMC_SDCR1_CAS_1 |
                           FMC_SDCR1_SDCLK_0 | FMC_SDCR1_SDCLK_1 | FMC_SDCR1_RBURST;
    /* Clock cycles - 1: TMRD, TXSR, TRAS, TRC, TWR, TRP, TRCD; ST's values for 100 MHz */
    FMC_Bank5_6->SDTR[0] = 1u | 6u << 4 | 3u << 8 | 6u << 12 | 1u << 16 | 1u << 20 | 1u << 24;
    command(1, 1, 0); /* clock on */
    for (volatile int i = 0; i < 40000; i++) {} /* over 100 us */
    command(2, 1, 0);      /* precharge all */
    command(3, 8, 0);      /* refresh */
    command(4, 1, 0x0220); /* mode: CAS latency 2, single accesses */
    FMC_Bank5_6->SDRTR = 1105u << FMC_SDRTR_COUNT_Pos; /* 64 ms / 4096 rows * 72 MHz - 20 */
    allow_unaligned();

    /* Every address line and data bit once */
    volatile uint32_t *ram = (volatile uint32_t *)SDRAM_ADDR;
    for (int pass = 0; pass < 2; pass++) {
        uint32_t flip = pass ? 0xFFFFFFFF : 0;
        ram[0] = 0x5AA5C33C ^ flip;
        for (uint32_t i = 1; i < SDRAM_SIZE / 4; i <<= 1) ram[i] = (i * 0x9E3779B1u) ^ flip;
        for (uint32_t i = 1; i < SDRAM_SIZE / 4; i <<= 1)
            if (ram[i] != ((i * 0x9E3779B1u) ^ flip)) return false;
        if (ram[0] != (0x5AA5C33C ^ flip)) return false;
    }
    return true;
}
