/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* What config.h leaves to us: heap, mutexes, clock and entropy, from the services of the firmware. Included once in a module: by module.c here, and by
 * modules/crypto/setup.c. */
#include <string.h>
#include "firmoire_abi.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/platform.h"
#include "mbedtls/platform_time.h"
#include "mbedtls/threading.h"

static const core_api_t *core;
static mbedtls_ctr_drbg_context drbg; /* locks itself: MBEDTLS_THREADING_C */

/* --- core services --- */
static void mutex_init(mbedtls_threading_mutex_t *m) { m->handle = core->mutex_create(); }
static void mutex_free(mbedtls_threading_mutex_t *m) {
    if (m->handle) core->mutex_destroy(m->handle);
    m->handle = NULL;
}
static int mutex_lock(mbedtls_threading_mutex_t *m) {
    if (!m->handle) return MBEDTLS_ERR_THREADING_MUTEX_ERROR;
    core->mutex_lock(m->handle);
    return 0;
}
static int mutex_unlock(mbedtls_threading_mutex_t *m) {
    if (!m->handle) return MBEDTLS_ERR_THREADING_MUTEX_ERROR;
    core->mutex_unlock(m->handle);
    return 0;
}
static mbedtls_time_t get_time(mbedtls_time_t *out) {
    mbedtls_time_t t = (mbedtls_time_t)core->unix_time();
    if (out) *out = t;
    return t;
}
/* Proleptic Gregorian calendar with years starting in March, so that the leap
 * day comes last. Only the fields used for certificate dates are set. */
struct tm *mbedtls_platform_gmtime_r(const mbedtls_time_t *t, struct tm *out) {
    if (*t < 0 || *t > 253402300799) return NULL; /* 1970 .. 9999 */
    uint32_t days = (uint32_t)(*t / 86400), secs = (uint32_t)(*t % 86400);
    uint32_t z = days + 719468, era = z / 146097, doe = z % 146097;
    uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    uint32_t mon = mp < 10 ? mp + 2 : mp - 10; /* 0 = January */
    memset(out, 0, sizeof *out);
    out->tm_mday = (int)(doy - (153 * mp + 2) / 5 + 1);
    out->tm_mon = (int)mon;
    out->tm_year = (int)(yoe + era * 400 + (mon <= 1)) - 1900;
    out->tm_hour = (int)(secs / 3600);
    out->tm_min = (int)(secs / 60 % 60);
    out->tm_sec = (int)(secs % 60);
    return out;
}
mbedtls_ms_time_t mbedtls_ms_time(void) { return core->uptime_ms(); }
static int entropy(void *ctx, unsigned char *out, size_t len) {
    (void)ctx;
    return core->entropy(out, len) ? MBEDTLS_ERR_CTR_DRBG_ENTROPY_SOURCE_FAILED : 0;
}
