/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Ordinary code for Mbed TLS, but all of its functions are in a module: modules/crypto, made by tools/library_module.py. */
#include <stdlib.h>
#include <string.h>
#include "board.h"
#include "firmoire_loader.h"
#define CRYPTO_ORIGINAL_NAMES
#include "crypto_module.h"

const crypto_api_t *crypto; /* through this, mbedtls_...() reach the module */

static uint32_t blocks;
static void log_msg(const char *m) { kprintf("module: %s\n", m); }
static void *get(size_t n, size_t size) {
    void *p = calloc(n, size);
    blocks += p != NULL;
    return p;
}
static void give_back(void *p) {
    blocks -= p != NULL;
    free(p);
}
static void *mutex_create(void) { return (void *)1; }
static void mutex_noop(void *m) { (void)m; }
static uint32_t uptime_ms(void) { return 0; }
static int64_t unix_time(void) { return 0; }
static int test_entropy(void *buf, size_t len) { /* TEST ONLY: predictable */
    memset(buf, 0x5A, len);
    return 0;
}
static const core_api_t api = {
    .size = sizeof api, .log = log_msg, .calloc = get, .free = give_back,
    .mutex_create = mutex_create, .mutex_destroy = mutex_noop, .mutex_lock = mutex_noop, .mutex_unlock = mutex_noop,
    .uptime_ms = uptime_ms, .unix_time = unix_time, .entropy = test_entropy, .find_module = module_find,
};

static bool all_good = true;
static void check(bool good, const char *what) {
    kprintf("%s: %s\n", good ? "ok" : "FAIL", what);
    all_good &= good;
}

static void hashes(uint8_t digest[32]) {
    static const uint8_t mac_start[4] = {0x5b, 0xdc, 0xc1, 0x46}; /* RFC 4231, test case 2 */
    mbedtls_sha256_context sha; /* the firmware creates it, the module fills it */
    uint8_t mac[32];
    mbedtls_sha256_init(&sha);
    int r = mbedtls_sha256_starts(&sha, 0);
    r |= mbedtls_sha256_update(&sha, (const uint8_t *)"a", 1);
    r |= mbedtls_sha256_update(&sha, (const uint8_t *)"bc", 2);
    r |= mbedtls_sha256_finish(&sha, digest);
    mbedtls_sha256_free(&sha);
    check(!r && digest[0] == 0xba && digest[31] == 0xad, "SHA-256 in pieces");
    r = mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), (const uint8_t *)"Jefe", 4, (const uint8_t *)"what do ya want for nothing?", 28, mac);
    check(!r && !memcmp(mac, mac_start, 4), "HMAC");
}
static void encryption(void) {
    static const uint8_t key[16], iv[12], tag_expected[4] = {0xab, 0x6e, 0x47, 0xd4}; /* AES-GCM, test case 2: all zero */
    static mbedtls_gcm_context gcm;
    uint8_t text[16] = {0}, secret[16], tag[16];
    mbedtls_gcm_init(&gcm);
    int r = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, 128);
    r |= mbedtls_gcm_crypt_and_tag(&gcm, MBEDTLS_GCM_ENCRYPT, 16, iv, 12, NULL, 0, text, secret, 16, tag);
    check(!r && secret[0] == 0x03 && secret[15] == 0x78 && !memcmp(tag, tag_expected, 4), "AES-GCM");
    check(mbedtls_gcm_auth_decrypt(&gcm, 16, iv, 12, NULL, 0, tag, 16, secret, text) == 0 && !text[0], "decrypted again");
    tag[0] ^= 1;
    check(mbedtls_gcm_auth_decrypt(&gcm, 16, iv, 12, NULL, 0, tag, 16, secret, text) == MBEDTLS_ERR_GCM_AUTH_FAILED, "a wrong tag is noticed");
    mbedtls_gcm_free(&gcm);
}
static void signature(const uint8_t digest[32]) {
    mbedtls_ecdsa_context key;
    uint8_t sig[MBEDTLS_ECDSA_MAX_LEN], other[32];
    size_t len = 0;
    mbedtls_ecdsa_init(&key);
    int r = mbedtls_ecdsa_genkey(&key, MBEDTLS_ECP_DP_SECP256R1, crypto_random, NULL); /* the module calls its own function through our pointer */
    if (!r) r = mbedtls_ecdsa_write_signature(&key, MBEDTLS_MD_SHA256, digest, 32, sig, sizeof sig, &len, crypto_random, NULL);
    check(!r && len > 60, "ECDSA signature");
    check(mbedtls_ecdsa_read_signature(&key, digest, 32, sig, len) == 0, "and it is good");
    memcpy(other, digest, 32);
    other[5] ^= 1;
    check(mbedtls_ecdsa_read_signature(&key, other, 32, sig, len) != 0, "but not for something else");
    mbedtls_ecdsa_free(&key);
}

int main(void) {
    uint8_t digest[32], text[48];
    size_t n = 0;
    board_init();
    kprintf("--- boot ---\n");
    registry_load(1);
    if (module_install(STAGING_ADDR) == INSTALL_OK) board_reset();
    crypto = crypto_api(module_start(MODULE_ID_CRYPTO, &api));
    if (!crypto) board_exit(false);
    uint32_t before = blocks;

    hashes(digest);
    encryption();
    signature(digest);
    check(mbedtls_base64_encode(text, sizeof text, &n, digest, 32) == 0 && n == 44 && !memcmp(text, "ungW", 4), "Base64");
    check(blocks == before, "all memory given back");
    check(CRYPTO_HAS(crypto, crypto_random) && module_find(MODULE_ID_CRYPTO, 1) == NULL, "not confirmed before all this works");
    if (all_good) module_confirm(MODULE_ID_CRYPTO);
    board_exit(all_good);
}
