/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* API of the example module that calculates with floating point numbers. */
#ifndef FILTER_MODULE_H
#define FILTER_MODULE_H
#include <stdint.h>

#define MODULE_ID_FILTER 6u
typedef struct {
    uint32_t size;
    const char *(*kind)(void);
    void (*low_pass)(const float *in, float *out, uint32_t count); /* starts from silence */
} filter_api_t;
#endif
