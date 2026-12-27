/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* After flash was changed: neither data reads nor instruction fetches may see old contents. */
#ifndef CACHE_H
#define CACHE_H
#include "stm32f746xx.h"

static inline void forget_cached(uint32_t addr, uint32_t size) {
    SCB_InvalidateDCache_by_Addr((volatile void *)addr, (int32_t)size);
#ifndef NEGATIVE_CONTROL_STALE_CODE /* defined: hwbench is expected to fail */
    __DSB();
    for (uint32_t a = addr & ~31u; a < addr + size; a += 32) SCB->ICIMVAU = a;
#endif
    __DSB();
    __ISB(); /* also drops what was fetched already */
}
#endif
