/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Instead of digest.c and verify.c, for firmware that accepts packages from anyone: a module has all privileges, so whoever can send a package controls the
 * device. The loader still refuses damaged packages, with the checksums (CRC-32) in their headers. Signed packages are accepted, too. */
#include "firmoire_verify.h"
void firmoire_hash_start(firmoire_hash_t *hash) { (void)hash; }
void firmoire_hash_add(firmoire_hash_t *hash, const void *data, size_t len) { (void)hash, (void)data, (void)len; }
bool firmoire_verify_hash(firmoire_hash_t *hash, const uint8_t signature[FIRMOIRE_SIGNATURE_SIZE]) {
    (void)hash, (void)signature;
    return true;
}
bool firmoire_verify(const void *data, size_t len, const uint8_t signature[FIRMOIRE_SIGNATURE_SIZE]) {
    (void)data, (void)len, (void)signature;
    return true;
}
