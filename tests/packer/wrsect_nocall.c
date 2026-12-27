/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "firmoire_abi.h"
__attribute__((section(".rodata.tbl"))) int cfg=3; int*volatile q=&cfg; static inline __attribute__((always_inline)) int use(const void*c){return *q;}
static int init(const core_api_t *c) { return use(c) != 0; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
