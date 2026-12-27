/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* The SHA-256 of a package, for every scheme that signs it. The scheme itself is in firmoire_signature_good(). */
#include "firmoire_verify.h"
#include "mbedtls/sha256.h"

/* These SHA-256 functions only fail for invalid arguments. */
_Static_assert(sizeof(firmoire_hash_t) >= sizeof(mbedtls_sha256_context), "firmoire_hash_t");
void firmoire_hash_start(firmoire_hash_t *hash) {
    mbedtls_sha256_init((mbedtls_sha256_context *)hash);
    (void)mbedtls_sha256_starts((mbedtls_sha256_context *)hash, 0);
}
void firmoire_hash_add(firmoire_hash_t *hash, const void *data, size_t len) {
    (void)mbedtls_sha256_update((mbedtls_sha256_context *)hash, data, len);
}
bool firmoire_hash_end(firmoire_hash_t *hash, uint8_t digest[32]) {
    return mbedtls_sha256_finish((mbedtls_sha256_context *)hash, digest) == 0;
}

bool firmoire_verify_hash(firmoire_hash_t *hash, const uint8_t signature[FIRMOIRE_SIGNATURE_SIZE]) {
    uint8_t digest[32];
    return firmoire_hash_end(hash, digest) && firmoire_signature_good(digest, signature);
}
bool firmoire_verify(const void *data, size_t len, const uint8_t signature[FIRMOIRE_SIGNATURE_SIZE]) {
    firmoire_hash_t hash;
    firmoire_hash_start(&hash);
    firmoire_hash_add(&hash, data, len);
    return firmoire_verify_hash(&hash, signature);
}
