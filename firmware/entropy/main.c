/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* The random generator of the chip: how often it reports an error, stops or repeats a word, and
 * whether board_entropy() recovers. Hardware only, about 35 s. */
#include <string.h>
#include "chip.h"
#include "board.h"

#define ERRORS (RNG_SR_CECS | RNG_SR_SECS | RNG_SR_CEIS | RNG_SR_SEIS)
static volatile uint32_t sink;
void SysTick_Handler(void);
void SysTick_Handler(void) { /* holds up the reader at random places */
    for (uint32_t n = DWT->CYCCNT * 1664525u >> 24; n; n--) sink = n;
}

static bool ok = true;
static void check(bool good, const char *what) {
    if (good) return;
    ok = false;
    kprintf("FAIL: %s\n", what);
}

static void run(const char *what, bool pauses) {
    uint32_t words = 0, flags = 0, stops = 0, repeats = 0, last = 0, first = 0, x = 1, t = DWT->CYCCNT;
    RNG->CR = 0;
    RNG->SR = 0;
    RNG->CR = RNG_CR_RNGEN;
    for (uint32_t ms = 0; ms < 8000; words++) {
        while (DWT->CYCCNT - t >= CPU_HZ / 1000) t += CPU_HZ / 1000, ms++;
        uint32_t timeout = CPU_HZ / 1000;
        while (!(RNG->SR & RNG_SR_DRDY) && --timeout) {}
        if (pauses) for (uint32_t n = (x = x * 1664525u + 1013904223u) >> 25; n; n--) sink = n;
        uint32_t status = RNG->SR, w = RNG->DR;
        repeats += words && w == last;
        last = w;
        if (timeout && !(status & ERRORS)) continue;
        if (timeout) flags++; else stops++;
        if (flags + stops == 1) first = status;
        RNG->CR = 0;
        RNG->SR = 0;
        RNG->CR = RNG_CR_RNGEN;
    }
    kprintf("%s: %u words, %u error flags (first %x), %u timeouts, %u repeated\n",
            what, words, flags, first, stops, repeats);
}

int main(void) {
    board_init();
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    *(volatile uint32_t *)0xE0001FB0u = 0xC5ACCE55u; /* unlock, on Cortex-M7 */
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    uint8_t a[48] = {0}, b[48] = {0};
    check(board_entropy(a, sizeof a) && board_entropy_restarts == 0, "first numbers");
    RNG->CR = 0; /* stops, as after a fault */
    check(board_entropy(b, sizeof b) && board_entropy_restarts == 1, "recovers with one restart");
    check(memcmp(a, b, sizeof a) != 0, "different numbers");
    RCC->AHB2RSTR |= RCC_AHB2RSTR_RNGRST; /* broken for good */
    check(!board_entropy(b, sizeof b), "a broken generator is reported");
    RCC->AHB2RSTR &= ~RCC_AHB2RSTR_RNGRST;
    check(board_entropy(b, sizeof b), "works again");

    run("back to back", false);
    run("with pauses", true);
    SysTick_Config(CPU_HZ / 1000000 * 37);
    run("with interrupts", false);
    run("with both", true);
    kprintf("entropy: %s\n", ok ? "done" : "failed");
    board_exit(ok);
}
