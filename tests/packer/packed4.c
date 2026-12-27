/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "firmoire_abi.h"
struct __attribute__((packed)) P{int c; const void*p;}; __attribute__((aligned(4))) struct P x={1,"hi"}; int use(const void*c){return ((volatile struct P*)&x)->p!=0;}
static int init(const core_api_t *c) { return use(c) != 0; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
