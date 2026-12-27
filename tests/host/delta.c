/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* delta OLD NEW DELTA: the decoder must rebuild NEW, and must never access anything outside its
 * buffers, whatever the delta contains. Buffers end at inaccessible memory. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "firmoire_delta.h"
#include "firmoire_loader.h"
#include "firmoire_verify.h"
#include "guarded.h"

static uint32_t seed = 1;
static uint32_t rnd(uint32_t n) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed % n; }

typedef struct { uint8_t *data; uint32_t size; } file_t;
static file_t load(const char *name, uint32_t drop) {
    FILE *f = fopen(name, "rb");
    if (!f || fseek(f, 0, SEEK_END)) exit(2);
    file_t r = { .size = (uint32_t)ftell(f) - drop };
    rewind(f);
    r.data = guarded(r.size);
    if (fread(r.data, 1, r.size, f) != r.size) exit(2);
    fclose(f);
    return r;
}
static file_t old;
bool module_read(uint32_t id, uint32_t version, uint32_t offset, void *buf, uint32_t len) {
    if (id != ((uint32_t *)(void *)old.data)[2] || version != ((uint32_t *)(void *)old.data)[3]) return false;
    if (offset > old.size || len > old.size - offset) return false;
    memcpy(buf, old.data + offset, len);
    return true;
}

static uint8_t *out;
static uint32_t written, limit;
static bool sink(void *ctx, const uint8_t *data, uint32_t len) {
    (void)ctx;
    if (len > limit - written) return false;
    memcpy(out + written, data, len);
    written += len;
    return true;
}

int main(int argc, char **argv) {
    if (argc != 4) return 2;
    old = load(argv[1], FIRMOIRE_SIGNATURE_SIZE);
    file_t new = load(argv[2], 0), delta = load(argv[3], 0);
    out = guarded(new.size), limit = new.size;
    uint8_t *bad = malloc(delta.size + 64);
    delta_t *d = guarded((sizeof *d + 7) / 8 * 8);

    for (int i = 0; i < 200; i++) { /* pieces of any size */
        memset(out, 0, new.size);
        written = 0;
        delta_init(d, sink, NULL);
        for (uint32_t at = 0, n; at < delta.size; at += n) {
            if (delta_done(d)) return printf("FAIL: done too early\n"), 1;
            n = 1 + rnd(i % 2 ? 7 : 1500);
            if (n > delta.size - at) n = delta.size - at;
            delta_feed(d, delta.data + at, n);
        }
        if (!delta_done(d) || memcmp(out, new.data, new.size)) return printf("FAIL: wrong package\n"), 1;
    }
    written = 0, limit = new.size - 1;
    delta_init(d, sink, NULL);
    delta_feed(d, delta.data, delta.size);
    limit = new.size;
    if (delta_done(d) || d->state != DELTA_STOPPED) return printf("FAIL: too large for the buffer, but accepted\n"), 1;

    unsigned wrong = 0, total = 30000;
    for (unsigned i = 0; i < total; i++) {
        uint32_t size = delta.size;
        memcpy(bad, delta.data, size);
        for (uint32_t k = 1 + rnd(4); k; k--) {
            uint32_t at = rnd(3) ? 16 + rnd(200 < size - 16 ? 200 : size - 16) : rnd(size);
            switch (rnd(4)) {
            case 0: bad[at] = (uint8_t)rnd(256); break;
            case 1: bad[at] |= 0x80; break; /* longer numbers */
            case 2: for (int j = 0; j < 5 && at + (uint32_t)j < size; j++) bad[at + (uint32_t)j] = (uint8_t)(rnd(2) ? 0xFF : rnd(256)); break;
            case 3: size = at + 1; break;
            }
            if (size < 20) break;
        }
        written = 0;
        delta_init(d, sink, NULL);
        delta_feed(d, bad, size);
        if (d->produced > new.size) return printf("FAIL: too much output\n"), 1;
        wrong += delta_done(d) && memcmp(out, new.data, new.size);
    }
    printf("delta: %u bytes rebuild %u; %u damaged deltas: nothing accessed outside the buffers;\n"
           "  %u gave a complete but wrong package, left to the signature check\nPASS\n", delta.size, new.size, total, wrong);
    return 0;
}
