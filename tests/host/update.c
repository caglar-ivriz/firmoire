/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* The serial receiver with inaccessible memory right behind its buffers: random bytes, and valid transfers over a
 * line that damages, loses, repeats and inserts bytes. */
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "firmoire_loader.h"
#include "firmoire_update.h"
#include "guarded.h"

/* Deltas have their own test. */
bool module_read(uint32_t id, uint32_t version, uint32_t offset, void *buf, uint32_t len) {
    (void)id, (void)version, (void)offset, (void)buf, (void)len;
    return false;
}

static uint32_t seed = 1;
static uint32_t rnd(uint32_t n) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed % n; }

static char answer[64]; /* the last one */
void kprintf(const char *f, ...) {
    va_list a;
    va_start(a, f);
    vsnprintf(answer, sizeof answer, f, a);
    va_end(a);
}
static uint32_t crc32(const uint8_t *p, uint32_t n) {
    uint32_t crc = UINT32_MAX;
    while (n--) {
        crc ^= *p++;
        for (int i = 0; i < 8; i++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
    }
    return ~crc;
}
static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> 8 * i); }
static uint32_t frame(uint8_t *f, char type, uint32_t offset, const uint8_t *data, uint32_t len) {
    f[0] = 0xE5, f[1] = 0x4D, f[2] = (uint8_t)type, f[3] = 0, f[4] = (uint8_t)len, f[5] = (uint8_t)(len >> 8);
    put32(f + 6, offset);
    if (len) memcpy(f + 10, data, len);
    put32(f + 10 + len, crc32(f, 10 + len));
    return 14 + len;
}

/* Stands in for the loader: "slot" receives what would go to flash. */
static uint8_t *slot;
static uint32_t slot_used;
static bool stream_failed;
void module_stream_begin(bool (*accept)(uint32_t)) { (void)accept; slot_used = 0; stream_failed = false; }
bool module_stream_write(const void *data, uint32_t len) {
    if (len > 8192 - slot_used) stream_failed = true;
    if (stream_failed) return false;
    memcpy(slot + slot_used, data, len);
    slot_used += len;
    return true;
}

int main(int argc, char **argv) {
    (void)argv;
    enum { CAPACITY = 8192 };
    uint8_t *buffer = guarded(CAPACITY), *package = malloc(CAPACITY), f[1100];
    update_t *u = guarded(sizeof *u);
    if (argc > 1) buffer[CAPACITY] = 1; /* proves that the guard works */
    slot = guarded(CAPACITY);
    unsigned complete = 0, sent = 0, most = 0, transfers = 20000;

    /* 1. Valid frames with arbitrary fields, and noise: must stay inside the buffer. */
    update_init(u, buffer, CAPACITY);
    for (unsigned i = 0; i < 300000; i++) {
        if (i == 150000) update_init_direct(u, NULL);
        uint32_t len = rnd(4) ? rnd(40) : rnd(1025);
        static const uint32_t edge[] = {0, 1, 1023, 1024, 1025, CAPACITY - 1, CAPACITY, CAPACITY + 1, 0x7FFFFFFF, 0xFFFFFFFF, 0xFFFFFC00};
        uint32_t offset = rnd(2) ? edge[rnd(11)] : rnd(2) ? u->received : rnd(CAPACITY + 10);
        uint32_t n = frame(f, "SDEQDDDx"[rnd(8)], offset, package, len);
        if (rnd(10) == 0) f[rnd(n)] ^= (uint8_t)(1u << rnd(8));
        for (uint32_t k = 0; k < n; k++) update_feed(u, f[k]);
        for (uint32_t k = rnd(8) ? 0 : rnd(50); k; k--) update_feed(u, (uint8_t)rnd(256));
        if (u->received > u->total || (u->buffer && u->total > CAPACITY)) return printf("FAIL: state out of range\n"), 1;
    }

    /* 2. What arrives completely must be what was sent, whatever the line does. */
    for (unsigned t = 0; t < transfers; t++) {
        uint32_t size = 1 + rnd(t % 10 ? 600 : CAPACITY), block = 1 + rnd(1024), at = 0;
        for (uint32_t i = 0; i < size; i++) package[i] = (uint8_t)rnd(256);
        for (uint32_t i = 0; i + 8 < size; i += 1 + rnd(200)) /* data that looks like frames */
            memcpy(package + i, (uint8_t[]){0xE5, 0x4D, 'D', 0, (uint8_t)rnd(256), (uint8_t)rnd(5)}, 6);
        memset(buffer, 0, CAPACITY);
        memset(slot, 0, CAPACITY);
        if (t % 2) update_init(u, buffer, CAPACITY);
        else update_init_direct(u, NULL);
        bool done = false, started = false; /* the limit only finds real stalls: tiny blocks recover slowly */
        for (unsigned tries = 0; !done && tries < 100000; tries++, most = tries > most ? tries : most) {
            uint32_t len = size - at < block ? size - at : block;
            uint32_t n = !started ? frame(f, 'S', size, NULL, 0) : at < size ? frame(f, 'D', at, package + at, len) : frame(f, 'E', size, NULL, 0);
            uint32_t kind = rnd(8), where = rnd(n);
            answer[0] = 0;
            sent++;
            for (int copy = kind == 4 ? 2 : 1; copy; copy--)
                for (uint32_t k = 0; k < n && !done; k++) {
                    if (kind == 1 && k == where) continue;
                    if (kind == 2 && k == where && update_feed(u, (uint8_t)rnd(256)) == UPDATE_COMPLETE) { done = true; break; }
                    if (update_feed(u, kind == 0 && k == where ? f[k] ^ (uint8_t)(1u << rnd(8)) : f[k]) == UPDATE_COMPLETE) done = true;
                }
            unsigned next;
            if (rnd(10) && sscanf(answer, "@at %u", &next) == 1) at = next, started = true; /* else the answer got lost */
        }
        if (!done) return printf("FAIL: transfer %u got stuck: size %u, block %u, at %u\n", t, size, block, at), 1;
        if (memcmp(t % 2 ? buffer : slot, package, size)) return printf("FAIL: transfer %u delivered wrong data\n", t), 1;
        complete++;
    }
    printf("update receiver: 300000 random frames; %u transfers with %u frames over a bad line (at most %u for one), all correct\nPASS\n", complete, sent, most);
    return 0;
}
