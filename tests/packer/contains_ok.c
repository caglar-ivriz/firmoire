/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "firmoire_abi.h"
MODULE_CONTAINS("1234567890123456789012345678901")
__attribute__((used)) const module_need_t module_needs[] = {{2,1},{0,0}};
static int init(const core_api_t *c) { return !c; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
