/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "firmoire_abi.h"
static int d=5; __attribute__((aligned(1024))) static char b[2048]; char*volatile p=b+2048; int use(const void*c){return p-b+ ++d;}
static int init(const core_api_t *c) { return use(c) != 0; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
