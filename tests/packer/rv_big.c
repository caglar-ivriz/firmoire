/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
// flags: -O1 -fno-toplevel-reorder
#include "firmoire_abi.h"
__attribute__((aligned(4),section(".text.a"))) const int pad[300000]={1}; static int n;
__attribute__((section(".text.zz"),noinline)) int far(int x){return n+=pad[x&7];}
int use(const void*c){return far((int)c);}
static int init(const core_api_t *c) { return use(c) != 0; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
