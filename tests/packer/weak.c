/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "firmoire_abi.h"
extern int w(void) __attribute__((weak)); extern int wd __attribute__((weak)); int (*volatile p)(void)=w; int*volatile q=&wd+1; int use(const void*c){return p?p():(q!=0);}
static int init(const core_api_t *c) { return use(c) != 0; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
