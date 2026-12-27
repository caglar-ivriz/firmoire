/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* API of the greeter module, an example in C++. */
#ifndef GREETER_MODULE_H
#define GREETER_MODULE_H
#include <stddef.h>
#include <stdint.h>

#define MODULE_ID_GREETER 4u

typedef struct {
    uint32_t size;
    unsigned (*languages)(void);
    /* Length of the text, or -1 if there is no such language or no memory. */
    int (*greet)(unsigned language, const char *name, char *out, size_t size);
} greeter_api_t;
#endif
