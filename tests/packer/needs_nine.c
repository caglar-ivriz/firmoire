/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "firmoire_abi.h"
__attribute__((used)) const module_need_t module_needs[] = {{1,1},{2,1},{3,1},{4,1},{5,1},{6,1},{7,1},{8,1},{9,1},{0,0}};
static int init(const core_api_t *c) { return !c->find_module(2, 1); }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
