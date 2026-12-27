/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "firmoire_abi.h"
static int a[4]; static const char s[]="abc"; int*volatile e=a+4; const char*volatile f=s+4; int*volatile neg=a-1; static int b[1]={1}; int*volatile g=b+1; int use(const void*c){return e-a+(f-s)+*g+(neg!=0);}
static int init(const core_api_t *c) { return use(c) != 0; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
