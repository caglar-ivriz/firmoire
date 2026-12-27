/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* API of the fingerprint module, an example of a module that uses another one. */
#ifndef FINGERPRINT_MODULE_H
#define FINGERPRINT_MODULE_H
#include <stddef.h>
#include <stdint.h>

#define MODULE_ID_FINGERPRINT 3u

typedef struct {
    uint32_t size;
    /* SHA-256 as text; 0 = success */
    int (*text)(const void *data, size_t len, char out[65]);
} fingerprint_api_t;
#endif
