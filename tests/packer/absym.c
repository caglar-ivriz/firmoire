/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "firmoire_abi.h"
__asm__(".global K\n.set K,0x1234\n"); extern char K; char*volatile p=&K; int use(const void*c){return p!=0;}
static int init(const core_api_t *c) { return use(c) != 0; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
