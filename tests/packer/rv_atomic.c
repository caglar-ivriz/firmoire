/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
// flags: -march=rv32imac_zicsr_zifencei
#include "firmoire_abi.h"
int use(const void*c){static int n; return __atomic_fetch_add(&n,1,0);}
static int init(const core_api_t *c) { return use(c) != 0; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
