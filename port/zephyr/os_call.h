/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* The system call behind os_call(), include/osal.h. Zephyr's build finds it here. */
#ifndef OS_CALL_H
#define OS_CALL_H
#include <zephyr/kernel.h>
__syscall uintptr_t os_zephyr_call(uint32_t what, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uintptr_t e);
bool os_zephyr_fault(unsigned int reason, const struct arch_esf *esf); /* osal/zephyr.c, for board.c */
#include <zephyr/syscalls/os_call.h>
#endif
