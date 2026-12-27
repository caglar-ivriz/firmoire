/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "firmoire_abi.h"
__attribute__((section(".data.ram"),noinline)) int rf(int x){static int k;return x*3+k++;} int (*volatile pf)(int)=rf; int use(const void*c){return pf((int)c);}
static int init(const core_api_t *c) { return use(c) != 0; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
