/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#ifndef LWIP_ARCH_CC_H
#define LWIP_ARCH_CC_H
#include <stdint.h>
#include <stdlib.h>
/* A broken invariant: stop here, so that the firmware's fault handler restarts the device. */
_Noreturn void module_assert(const char *message);
#define LWIP_PLATFORM_ASSERT(x) module_assert(x)
#define LWIP_PLATFORM_DIAG(x)   do {} while (0)
uint32_t module_random(void);
#define LWIP_RAND() module_random()
#endif
