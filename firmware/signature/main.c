/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Checks the signature verification itself. Packages: a good one, the same signed
 * by another key, and the same without a signature. */
#include <string.h>
#include "board.h"
#include "firmoire_abi.h"
#include "firmoire_loader.h"
#include "firmoire_verify.h"

uint32_t firmoire_verify_arena_peak(void);
static unsigned checks, failures;
static void check(bool good, const char *what) {
    checks++;
    if (good) return;
    failures++;
    kprintf("FAIL: %s\n", what);
}

extern uint32_t _heap_end[], _estack[];
#define PAINT 0xC5C5C5C5u
static __attribute__((noinline)) void stack_paint(void) {
    for (volatile uint32_t *p = _heap_end; p < (uint32_t *)__builtin_frame_address(0) - 16; p++) *p = PAINT;
}
static unsigned stack_peak(void) {
    const uint32_t *p = _heap_end;
    while (p < _estack && *p == PAINT) p++;
    return (unsigned)((uintptr_t)_estack - (uintptr_t)p);
}

static uint8_t pkg[2048] __attribute__((aligned(8)));
static uint32_t size; /* without signature */
static bool verify(void) { return firmoire_verify(pkg, size, pkg + size); }
static void load(uint32_t staged) {
    const module_header_t *h = (const module_header_t *)staged;
    size = sizeof *h + h->image_size + 4 * h->reloc_count;
    if (size + FIRMOIRE_SIGNATURE_SIZE > sizeof pkg) board_exit(false);
    memcpy(pkg, h, size + FIRMOIRE_SIGNATURE_SIZE);
}

int main(void) {
    /* group order n of P-256: r and s must be in 1 .. n-1 */
    static const uint8_t order[32] = {
        0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0xbc, 0xe6, 0xfa, 0xad, 0xa7, 0x17, 0x9e, 0x84, 0xf3, 0xb9, 0xca, 0xc2, 0xfc, 0x63, 0x25, 0x51};
    stack_paint();
    board_init();
    load(STAGING_ADDR);
    check(verify(), "good signature accepted");
    kprintf("signature: arena peak %u bytes, stack peak %u bytes\n", firmoire_verify_arena_peak(), stack_peak());

    for (uint32_t i = 0; i < FIRMOIRE_SIGNATURE_SIZE; i++) {
        pkg[size + i] ^= 1u << i % 8;
        check(!verify(), "changed signature refused");
        pkg[size + i] ^= 1u << i % 8;
    }
    for (uint32_t i = 0; i < size; i += 7) {
        pkg[i] ^= 1u << i % 8;
        check(!verify(), "changed package refused");
        pkg[i] ^= 1u << i % 8;
    }
    check(!firmoire_verify(pkg, size - 4, pkg + size), "shorter package refused");
    uint8_t *r = pkg + size, *s = r + 32;
    for (int i = 0; i < 9; i++) { /* r and s each: 0, n, all ones */
        int v[2] = {i % 3, i / 3};
        for (int k = 0; k < 2; k++) {
            uint8_t *p = k ? s : r;
            if (v[k] == 1) memcpy(p, order, 32);
            else memset(p, v[k] ? 0xff : 0, 32);
        }
        check(!verify(), "out-of-range signature refused");
    }
    load(STAGING_ADDR);
    check(verify(), "good signature still accepted");

    extern const firmoire_public_key_t other_keys[];
    static firmoire_public_key_t keys[3];
    #define WITH(n) firmoire_verify_with(keys, n, pkg, size, pkg + size)
    memcpy(keys[0], other_keys[0], 65);
    memset(keys[1], 0xff, 65); /* not a key at all */
    memcpy(keys[2], firmoire_trusted_keys[0], 65);
    check(firmoire_trusted_key_count == 1, "one trusted key by default");
    check(!WITH(0), "no trusted key: refused");
    check(!WITH(2), "only other keys: refused");
    check(WITH(3), "the last of several keys is enough");
    load(STAGING_ADDR + STAGING_SIZE);
    check(WITH(1) && WITH(3), "the package of the other key passes with that key");
    check(!verify(), "but not with the trusted one");

    registry_load(1);
    check(module_install(STAGING_ADDR + STAGING_SIZE) == INSTALL_REJECTED, "other key refused");
    check(module_install(STAGING_ADDR + 2 * STAGING_SIZE) == INSTALL_REJECTED, "unsigned package refused");
    check(module_install(STAGING_ADDR) == INSTALL_OK, "signed package installed");
    kprintf("signature: %u checks, %u failed\n", checks, failures);
    board_exit(failures == 0);
}
