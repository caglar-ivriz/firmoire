/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "firmoire_abi.h"
int use(const void*c){static const void*const l[]={&&a,&&b,&&d}; volatile int i=((char*)c)[0]&1; goto *l[i]; a: i=5; return i; b: i+=2; return i; d: return 0;}
static int init(const core_api_t *c) { return use(c) != 0; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
