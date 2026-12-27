/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Prepares Mbed TLS before its functions can be called */
#include "platform.h" /* modules/mbedtls */
#include "crypto_random.h"

int module_setup(const core_api_t *services);
void module_cleanup(void);

int crypto_random(void *ctx, unsigned char *out, size_t len) {
    (void)ctx;
    return mbedtls_ctr_drbg_random(&drbg, out, len); /* at most 1024 bytes at a time */
}
int module_setup(const core_api_t *services) {
    core = services;
    mbedtls_platform_set_calloc_free(core->calloc, core->free);
    mbedtls_platform_set_time(get_time);
    mbedtls_threading_set_alt(mutex_init, mutex_free, mutex_lock, mutex_unlock);
    mbedtls_ctr_drbg_init(&drbg);
    return mbedtls_ctr_drbg_seed(&drbg, entropy, NULL, NULL, 0);
}
void module_cleanup(void) {
    mbedtls_ctr_drbg_free(&drbg);
    mbedtls_threading_free_alt();
}
