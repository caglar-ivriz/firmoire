/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* An example of a signature scheme of your own: HMAC-SHA256 with a key that the device shares with you. It needs far less flash than ECDSA. But the
 * same key signs and checks, so whoever reads it out of one device can sign packages for all that have it. GUIDE.md, "Signatures" */
#include <string.h>
#include "firmoire_verify.h"

static const char shared_key[] = "an example key that all can read"; /* yours: 32 random bytes, for each device others if possible */
_Static_assert(sizeof shared_key == 32 + 1, "the key");

static void hash(uint8_t out[32], uint8_t mask, const uint8_t message[32]) {
    uint8_t block[64];
    firmoire_hash_t h;
    memset(block, mask, sizeof block);
    for (int i = 0; i < 32; i++) block[i] ^= (uint8_t)shared_key[i];
    firmoire_hash_start(&h);
    firmoire_hash_add(&h, block, sizeof block);
    firmoire_hash_add(&h, message, 32);
    (void)firmoire_hash_end(&h, out);
}
bool firmoire_signature_good(const uint8_t digest[32], const uint8_t signature[FIRMOIRE_SIGNATURE_SIZE]) {
    uint8_t mac[32], different = 0;
    _Static_assert(FIRMOIRE_SIGNATURE_SIZE == 32, "build with SIGNATURE_SIZE=32");
    hash(mac, 0x36, digest);
    hash(mac, 0x5C, mac);
    for (int i = 0; i < 32; i++) different |= mac[i] ^ signature[i]; /* always all bytes: the time must not tell how many are right */
    return !different;
}
