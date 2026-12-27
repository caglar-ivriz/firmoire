/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* A function that is not from Mbed TLS: random numbers from a generator that the module has seeded. For parameters named f_rng; ctx is not used. */
#ifndef CRYPTO_RANDOM_H
#define CRYPTO_RANDOM_H
#include <stddef.h>
int crypto_random(void *ctx, unsigned char *out, size_t len);
#endif
