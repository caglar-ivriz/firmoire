/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
// flags: -mcpu=cortex-m4
#include "firmoire_abi.h"
extern const module_need_t module_needs[]; const module_need_t module_needs[] = {{FIRMOIRE_CPU_DSP, 1}, {0, 0}};
int use(const void *c) { int r; __asm("qadd16 %0, %1, %1" : "=r"(r) : "r"(c)); return r; }
static int init(const core_api_t *c) { return use(c) != 0; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
