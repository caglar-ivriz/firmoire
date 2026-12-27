/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* ECDSA P-256, with the keys in firmoire_trusted_keys */
#include <string.h>
#include "firmoire_verify.h"
#include "mbedtls/ecdsa.h"
#include "mbedtls/platform.h"

/* Private heap, so that checking a package cannot disturb or be starved by the
 * firmware's allocator. First fit over a list of blocks that covers the arena. */
#define ARENA_SIZE 6144u
typedef struct { uint32_t size, used; } block_t; /* size includes this header */
static block_t arena[ARENA_SIZE / sizeof(block_t)] __attribute__((aligned(8)));
static uint32_t arena_peak;
_Static_assert(FIRMOIRE_SIGNATURE_SIZE == 64, "r and s of P-256");

static block_t *next(block_t *b) { return (block_t *)((uint8_t *)b + b->size); }
static block_t *const arena_end = arena + ARENA_SIZE / sizeof(block_t);

static void *arena_calloc(size_t n, size_t size) {
    if (!n || !size || n > ARENA_SIZE / size) return NULL;
    uint32_t need = ((uint32_t)(n * size) + 7) / 8 * 8 + sizeof(block_t);
    for (block_t *b = arena; b < arena_end; b = next(b)) {
        if (b->used) continue;
        while (next(b) < arena_end && !next(b)->used) b->size += next(b)->size;
        if (b->size < need) continue;
        if (b->size > need) {
            block_t *rest = (block_t *)((uint8_t *)b + need);
            *rest = (block_t){ .size = b->size - need };
            b->size = need;
        }
        b->used = 1;
        uint32_t end = (uint32_t)((uint8_t *)next(b) - (uint8_t *)arena);
        if (end > arena_peak) arena_peak = end;
        return memset(b + 1, 0, need - sizeof(block_t));
    }
    return NULL;
}
static void arena_free(void *p) {
    if (p) ((block_t *)p - 1)->used = 0;
}
uint32_t firmoire_verify_arena_peak(void);
uint32_t firmoire_verify_arena_peak(void) { return arena_peak; }

static bool check(const firmoire_public_key_t *keys, unsigned count, const uint8_t hash[32],
                  const uint8_t signature[FIRMOIRE_SIGNATURE_SIZE]) {
    mbedtls_ecp_group group;
    mbedtls_ecp_point key;
    mbedtls_mpi r, s;

    arena[0] = (block_t){ .size = ARENA_SIZE };
    mbedtls_platform_set_calloc_free(arena_calloc, arena_free);
    mbedtls_ecp_group_init(&group);
    mbedtls_ecp_point_init(&key);
    mbedtls_mpi_init(&r);
    mbedtls_mpi_init(&s);

    bool ready = mbedtls_ecp_group_load(&group, MBEDTLS_ECP_DP_SECP256R1) == 0 &&
              mbedtls_mpi_read_binary(&r, signature, 32) == 0 &&
              mbedtls_mpi_read_binary(&s, signature + 32, 32) == 0;
    bool ok = false;
    for (unsigned i = 0; ready && !ok && i < count; i++)
        ok = mbedtls_ecp_point_read_binary(&group, &key, keys[i], sizeof keys[i]) == 0 &&
             mbedtls_ecp_check_pubkey(&group, &key) == 0 &&
             mbedtls_ecdsa_verify(&group, hash, 32, &key, &r, &s) == 0;

    mbedtls_mpi_free(&s);
    mbedtls_mpi_free(&r);
    mbedtls_ecp_point_free(&key);
    mbedtls_ecp_group_free(&group);
    return ok;
}

bool firmoire_signature_good(const uint8_t digest[32], const uint8_t signature[FIRMOIRE_SIGNATURE_SIZE]) {
    return check(firmoire_trusted_keys, firmoire_trusted_key_count, digest, signature);
}
bool firmoire_verify_with(const firmoire_public_key_t *keys, unsigned count, const void *data, size_t len,
                       const uint8_t signature[FIRMOIRE_SIGNATURE_SIZE]) {
    uint8_t digest[32];
    firmoire_hash_t hash;
    firmoire_hash_start(&hash);
    firmoire_hash_add(&hash, data, len);
    return firmoire_hash_end(&hash, digest) && check(keys, count, digest, signature);
}
