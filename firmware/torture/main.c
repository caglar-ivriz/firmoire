/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Updates the mbedTLS module forever, while the watchdog resets the chip at random moments,
 * whatever the flash controller does then. A confirmed version must always be available.
 * tools/board.py counts the resets. */
#include <stdlib.h>
#include <string.h>
#include "board.h"
#include "firmoire_loader.h"
#include "firmoire_verify.h"
#include "mbedtls_module.h"
#include "mbedtls/ecdsa.h"
#include "mbedtls/platform.h"
#include "mbedtls/sha256.h"

#define MAGIC 0x70B7BEEFu
__attribute__((section(".noinit"))) static struct { uint32_t magic, confirmed, boots, updates, installing; } state;

static void log_msg(const char *m) { kprintf("module: %s\n", m); }
static void *mutex_create(void) { return (void *)1; }
static void mutex_noop(void *m) { (void)m; }
static uint32_t uptime_ms(void) { return 0; }
static int64_t unix_time(void) { return 0; }
static int entropy(void *buf, size_t len) { return board_entropy(buf, len) ? 0 : -1; }
static const core_api_t api = {
    .size = sizeof api, .log = log_msg, .calloc = calloc, .free = free,
    .mutex_create = mutex_create, .mutex_destroy = mutex_noop,
    .mutex_lock = mutex_noop, .mutex_unlock = mutex_noop,
    .uptime_ms = uptime_ms, .unix_time = unix_time, .entropy = entropy,
    .find_module = module_find,
};

static uint32_t crc32(const void *p, uint32_t n) {
    const uint8_t *b = p;
    uint32_t crc = UINT32_MAX;
    while (n--) {
        crc ^= *b++;
        for (int i = 0; i < 8; i++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
    }
    return ~crc;
}
static int rng(void *ctx, unsigned char *buf, size_t len) { (void)ctx; return entropy(buf, len); }
/* What the build machine does with a real key. */
static bool sign(module_header_t *h) {
    extern const uint8_t test_key[32];
    size_t len = sizeof *h + h->image_size + 4 * h->reloc_count;
    uint8_t hash[32], *signature = (uint8_t *)h + len;
    mbedtls_ecp_group group;
    mbedtls_mpi d, r, s;
    mbedtls_platform_set_calloc_free(calloc, free); /* firmoire_verify() installs its own */
    mbedtls_ecp_group_init(&group);
    mbedtls_mpi_init(&d);
    mbedtls_mpi_init(&r);
    mbedtls_mpi_init(&s);
    bool ok = mbedtls_sha256((const uint8_t *)h, len, hash, 0) == 0 &&
              mbedtls_ecp_group_load(&group, MBEDTLS_ECP_DP_SECP256R1) == 0 &&
              mbedtls_mpi_read_binary(&d, test_key, 32) == 0 &&
              mbedtls_ecdsa_sign(&group, &r, &s, &d, hash, sizeof hash, rng, NULL) == 0 &&
              mbedtls_mpi_write_binary(&r, signature, 32) == 0 &&
              mbedtls_mpi_write_binary(&s, signature + 32, 32) == 0;
    mbedtls_mpi_free(&s);
    mbedtls_mpi_free(&r);
    mbedtls_mpi_free(&d);
    mbedtls_ecp_group_free(&group);
    return ok;
}
/* Appends unused bytes to most versions, so that they need two slots of 64 KB.
 * Only with room for that in RAM. */
static void resize(module_header_t *h, uint32_t base_size) {
    uint32_t *image = (uint32_t *)(h + 1) + h->reloc_count, x = h->version;
    h->image_size = base_size;
    if (STAGING_SIZE > 0x10000 && h->version % 4) h->image_size += 4096 + h->version * 7919 % 52000 / 4 * 4;
    for (uint32_t i = base_size / 4; i < h->image_size / 4; i++) image[i] = x = x * 1664525 + 1013904223;
    h->payload_crc = crc32(h + 1, 4 * h->reloc_count + h->image_size);
}
static _Noreturn void violation(const char *what) {
    kprintf("torture: VIOLATION: %s (confirmed v%u, boot %u)\n", what, state.confirmed, state.boots);
    board_exit(false);
}

/* Returns the running version, or 0. */
static uint32_t start_and_check(void) {
    uint32_t version = 0;
    const module_entry_t *m = module_start(MODULE_ID_MBEDTLS, &api);
    if (m) {
        const mbedtls_api_t *tls = m->exports;
        uint8_t h[32];
        if (!module_running_version(MODULE_ID_MBEDTLS, &version)) violation("running version unknown");
        if (tls->sha256("abc", 3, h) || h[0] != 0xba || h[31] != 0xad) violation("module computes wrong results");
        if (version < state.confirmed) violation("older version than confirmed");
        module_confirm(MODULE_ID_MBEDTLS);
        state.confirmed = version;
    } else if (state.confirmed) {
        violation("no usable version");
    }
    return version;
}

int main(void) {
    static uint32_t package[STAGING_SIZE / 4];
    board_init();
    if (state.magic != MAGIC) {
        memset(&state, 0, sizeof state);
        state.magic = MAGIC;
    }
    state.boots++;
    if (board_watchdog_fired()) kprintf("torture: reset by the watchdog, %s\n", state.installing ? "inside an update" : "between updates");
    state.installing = 0;
    uint32_t r0;
    if (!board_entropy(&r0, sizeof r0)) violation("no random numbers");
    if (r0 % 8) board_reset_after(50 + (r0 >> 3) % 2500);
    else board_watchdog_start(); /* some starts are left alone */
    registry_load(1);
    uint32_t version = start_and_check();
    kprintf("torture: boot %u runs v%u, %u updates finished\n", state.boots, version, state.updates);

    memcpy(package, (const void *)STAGING_ADDR, sizeof package);
    module_header_t *h = (module_header_t *)package;
    const uint32_t base_size = h->image_size;
    for (h->version = version;;) {
        uint32_t dice;
        if (!board_entropy(&dice, sizeof dice)) violation("no random numbers");
        if (dice & 1) module_prepare();
        install_result_t r;
        do { /* skips versions rejected because resets hit both of their trial starts */
            h->version++;
            resize(h, base_size);
            h->header_crc = crc32(h, offsetof(module_header_t, header_crc));
            if (!sign(h)) violation("signing failed");
            state.installing = 1;
            r = module_install((uint32_t)package);
            state.installing = 0;
        } while (r == INSTALL_NONE);
        if (r != INSTALL_OK) violation("install refused");
        state.updates++;
        if (dice & 2 || !version) board_reset();
        if (!module_stop(MODULE_ID_MBEDTLS)) violation("cannot stop the module");
        version = start_and_check();
        if (version != h->version) violation("the new version does not run");
        kprintf("torture: boot %u runs v%u, %u updates finished, no restart\n", state.boots, version, state.updates);
    }
}
