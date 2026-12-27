/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "firmoire_abi.h"
__attribute__((noinline)) int ff(int x){return x+((volatile int*)x)[0];} __attribute__((section(".data.ram"),noinline)) int rf(int x){return ff(x)+1;} int (*volatile pf)(int)=rf; int use(const void*c){return pf((int)c);}
static int init(const core_api_t *c) { return use(c) != 0; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
