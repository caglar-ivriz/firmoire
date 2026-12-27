/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Messages between the modules sensor and monitor. A new meaning or size needs a new queue ID. */
#ifndef SAMPLES_QUEUE_H
#define SAMPLES_QUEUE_H
#include <stdint.h>
#define QUEUE_SAMPLES 1u
#define QUEUE_SAMPLES_LENGTH 16u
typedef struct {
    uint32_t number;       /* counts up from 1 */
    int32_t milli_celsius;
} sample_t;
#endif
