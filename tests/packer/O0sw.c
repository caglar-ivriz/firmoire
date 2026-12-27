/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
// flags: -O0
#include "firmoire_abi.h"
int use(const void*c){static int s; switch((int)c&7){case 0:s=1;break;case 1:s=22;break;case 2:s=5;break;case 3:s=9;break;case 4:s=17;break;case 5:s=3;break;}return s;}
static int init(const core_api_t *c) { return use(c) != 0; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
