/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "firmoire_abi.h"
MODULE_CONTAINS("12345678901234567890123456789012")
static int init(const core_api_t *c) { return !c; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
