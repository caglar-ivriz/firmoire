/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "firmoire_abi.h"
__attribute__((aligned(256))) const int tbl[64]={7}; const int*const volatile p=tbl; int use(const void*c){return ((unsigned)p&255)!=0;}
static int init(const core_api_t *c) { return use(c) != 0; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
