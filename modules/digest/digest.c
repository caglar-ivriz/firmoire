/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* A task that uses mbedTLS, the library module 2: hashes, encryption, random numbers, certificates, and the start of a TLS connection. */
#include <stddef.h>
#include <string.h>
#include "firmoire_abi.h"
#include "task_module.h"
#include "mbedtls_module.h"
#include "certs.h" /* only for tests */

extern const module_need_t module_needs[];
const module_need_t module_needs[] = {{MODULE_ID_MBEDTLS, 1}, {0, 0}};
static const core_api_t *core;
static const mbedtls_api_t *tls;
static uint32_t sent;
static uint8_t first;

static int to_peer(void *ctx, const unsigned char *data, size_t size) { /* mbedTLS calls this */
    (void)ctx;
    if (!sent) first = data[0];
    sent += size;
    return (int)size;
}
static int from_peer(void *ctx, unsigned char *data, size_t size) {
    (void)ctx, (void)data, (void)size;
    return TLS_WANT_READ; /* there is no peer */
}
static const char *check(void) {
    static const uint8_t abc[4] = {0xBA, 0x78, 0x16, 0xBF}, key[16] = {1, 2, 3}, iv[12] = {4, 5};
    uint8_t hash[32], a[16], b[16], tag[16], text[20] = "nobody may read it";
#ifdef FAILS
    return "fails on purpose";
#endif
    if (tls->sha256("abc", 3, hash) || memcmp(hash, abc, 4)) return "SHA-256 fails";
    if (tls->gcm_encrypt(key, 128, iv, 12, NULL, 0, text, 20, text, tag) || !memcmp(text, "nobody", 6)) return "encryption fails";
    if (tls->gcm_decrypt(key, 128, iv, 12, NULL, 0, text, 20, text, tag) || memcmp(text, "nobody", 6)) return "decryption fails";
    tag[3] ^= 1;
    if (tls->gcm_decrypt(key, 128, iv, 12, NULL, 0, text, 20, text, tag) != TLS_AUTH_FAILED) return "a wrong tag is accepted";
    if (tls->random(a, 16) || tls->random(b, 16) || !memcmp(a, b, 16)) return "no random numbers";
    tls_config_params_t server = {.size = sizeof server, .role = TLS_SERVER, .cert = server_der, .cert_len = sizeof server_der,
                                  .key = server_key_der, .key_len = sizeof server_key_der};
    tls_config_t *c = tls->config_new(&server, NULL); /* checks that key and certificate belong together */
    if (!c) return "no TLS server";
    tls->config_free(c);
    tls_config_params_t client = {.size = sizeof client, .role = TLS_CLIENT, .ca = ca_der, .ca_len = sizeof ca_der};
    c = tls->config_new(&client, NULL);
    tls_session_t *s = c ? tls->session_new(c, "localhost", to_peer, from_peer, NULL, NULL) : NULL;
    bool good = s && tls->handshake(s) == TLS_WANT_READ && first == 0x16 && sent > 50; /* a handshake record */
    tls->session_free(s);
    tls->config_free(c);
    return good ? NULL : "no TLS client";
}
static void run(const task_services_t *os) {
    const char *wrong = check();
    core->log(wrong ? wrong : "hashes, encryption, random numbers and TLS work");
    if (wrong) return; /* without works(), so it is not confirmed */
    os->works();
    uint8_t hash[32] = {0};
    while (os->sleep(1000)) {
        char s[] = "hash ........";
        tls->sha256(hash, sizeof hash, hash);
        for (int i = 0; i < 8; i++) s[5 + i] = "0123456789abcdef"[hash[i / 2] >> (i % 2 ? 0 : 4) & 15];
        core->log(s);
    }
}
static int init(const core_api_t *api) {
    core = api;
    tls = core->find_module(MODULE_ID_MBEDTLS, 1);
    return tls ? 0 : -1;
}
static void deinit(void) {}
static const task_module_t exports = {
    .size = sizeof exports, .services = offsetof(task_services_t, mutex_open), .name = "digest", .stack = 4096, .priority = 1, .busy_ms = 10000,
    .run = run, .heap = 32768, /* a TLS session takes 22 KB */ .proof_ms = 20000,
};
const module_entry_t module_entry = { init, deinit, &exports };
