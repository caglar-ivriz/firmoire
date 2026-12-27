/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "firmoire_abi.h"
extern const unsigned long long k; const unsigned long long k=0x1122334455667788; const struct{const void*a;void(*b)(void);}volatile v[2]={{&k,0},{(char*)&k+7,0}}; int use(const void*c){return ((char*)v[1].a)[0];}
static int init(const core_api_t *c) { return use(c) != 0; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
