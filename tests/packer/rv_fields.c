/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "firmoire_abi.h"
/* One auipc serves several fields, loads and stores of all sizes, 64 bits, and addresses near the end of 4 KB */
static struct { char pad[2030]; volatile short s; volatile char c[3]; volatile long long l; volatile int i[600]; } v; static struct { int a; char b; } w[3] = {{1,2},{3,4},{5,6}};
int use(const void*c){v.s=v.c[1]; v.c[2]=(char)v.s; v.l+=v.i[599]; v.i[511]=(int)v.l; w[1].a+=w[2].b; return w[1].a+v.i[(int)c&7];}
static int init(const core_api_t *c) { return use(c) != 0; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
