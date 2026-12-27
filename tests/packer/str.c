/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "firmoire_abi.h"
const char*const n[]={"foo bar","bar","ar","foo bar"}; int use(const void*c){return n[((char*)c)[0]&3][1];}
static int init(const core_api_t *c) { return use(c) != 0; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
