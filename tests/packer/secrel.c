/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "firmoire_abi.h"
__asm__(".section .data.zz,\"aw\"\n.align 2\nzz: .word zz+8, .text.use_x\n.word .data.zz\n.section .text.use_x,\"ax\"\n.align 2\n.thumb_func\nuse_x: bx lr\nnop\n.word .bss.q\n.section .bss.q,\"aw\",%nobits\nq:.space 8\n.global zz\n.text\n"); extern int zz[]; int use(const void*c){return zz[1];}
static int init(const core_api_t *c) { return use(c) != 0; }
static void deinit(void) {}
const module_entry_t module_entry = { init, deinit, 0 };
