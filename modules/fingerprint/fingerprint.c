/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Uses the mbedTLS module, whichever version is running. */
#include "firmoire_abi.h"
#include "fingerprint_module.h"
#include "mbedtls_module.h"

#ifndef MBEDTLS_VERSION_NEEDED
#define MBEDTLS_VERSION_NEEDED 1
#endif
extern const module_need_t module_needs[];
const module_need_t module_needs[] = {{MODULE_ID_MBEDTLS, MBEDTLS_VERSION_NEEDED}, {0, 0}};

static const mbedtls_api_t *tls;

static int text(const void *data, size_t len, char out[65]) {
    uint8_t hash[32];
    int r = tls->sha256(data, len, hash);
    if (r) return r;
    for (int i = 0; i < 64; i++) out[i] = "0123456789abcdef"[hash[i / 2] >> (i % 2 ? 0 : 4) & 15];
    out[64] = 0;
    return 0;
}
static int init(const core_api_t *core) {
    tls = core->find_module(MODULE_ID_MBEDTLS, MBEDTLS_VERSION_NEEDED);
    return tls ? 0 : -1;
}
static void deinit(void) {}
static const fingerprint_api_t exports = { sizeof exports, text };
extern const module_entry_t module_entry;
const module_entry_t module_entry = { init, deinit, &exports };
