/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "firmoire_abi.h"
static int init(const core_api_t *c) { (void)c; return 0; }
static void deinit(void) {}
module_entry_t module_entry = { init, deinit, 0 };
