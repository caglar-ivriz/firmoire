/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* API of the example module. */
#ifndef COUNTER_MODULE_H
#define COUNTER_MODULE_H
#include <stdint.h>

#define MODULE_ID_COUNTER 1u
enum { COUNTER_ADD = 0, COUNTER_SUB = 1 };

typedef struct {
    uint32_t size;
    int (*apply)(unsigned op, int value);
    int (*ticks)(void);
    const char *(*name)(void);
    void (*get_tick)(void (**fn)(void *ctx), void **ctx); /* callback to run periodically */
} counter_api_t;
#endif
