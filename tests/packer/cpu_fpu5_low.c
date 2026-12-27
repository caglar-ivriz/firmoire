/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
// flags: -mcpu=cortex-m7 -mfpu=fpv5-sp-d16 -mfloat-abi=softfp
#include "firmoire_abi.h"
extern const module_need_t module_needs[]; const module_need_t module_needs[] = {{FIRMOIRE_CPU_FPU, 1}, {0, 0}};
float v = 1.5f; int use(const void *c) { v = v * (float)(int)c; return (int)v; }
static int init(const core_api_t *c) { return use(c) != 0; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
