/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "firmoire_abi.h"
__attribute__((noinline,section(".text.a")))int fa(int x){return x+((volatile int*)x)[1];} __attribute__((used,aligned(4),section(".text.b"))) const int pad[50000]={1}; __attribute__((noinline,section(".text.c")))int fc(int x){return fa(x)+pad[x&7]+1;} int use(const void*c){return fc((int)c);}
static int init(const core_api_t *c) { return use(c) != 0; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
