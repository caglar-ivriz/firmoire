/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "firmoire_constructors.h"
#include "firmoire_abi.h"
static volatile int k; __attribute__((constructor)) static void f(void){k=1;} int use(const void*c){return k;}
static int init(const core_api_t *c) { module_run_constructors(); return use(c) != 1; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
