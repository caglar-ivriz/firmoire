/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "firmoire_abi.h"
int g1(int),g2(int); __attribute__((noinline)) int sw(int x){switch(x){case 0:return g1(1);case 1:return g2(2);case 2:return g1(77);case 3:return g2(3)+1;case 4:return g1(4)*3;case 5:return g2(9);case 6:return 99*x;case 7:return g1(x)+g2(x);default:return 0;}} __attribute__((noinline))int g1(int a){static volatile int v;return v+=a;} __attribute__((noinline))int g2(int a){static volatile int w;return w-=a;} int use(const void*c){return sw((int)c);}
static int init(const core_api_t *c) { return use(c) != 0; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
