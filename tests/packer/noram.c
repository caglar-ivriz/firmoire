/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "firmoire_abi.h"
static const int t[]={1,2,3}; static const int*const tp[]={t,t+1,t+3}; int use(const void*c){return *tp[((volatile char*)c)[0]&1];}
static int init(const core_api_t *c) { return use(c) != 0; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
