/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include <stddef.h>
#include "firmoire_abi.h"
#include "firmoire_delta.h"
#include "firmoire_loader.h"

enum { LITERAL, COPY, SEEK, REPLACE };

void delta_init(delta_t *d, delta_sink_t sink, void *ctx) {
    *d = (delta_t){ .sink = sink, .ctx = ctx };
}
static uint32_t module_of(const delta_t *d) { return d->head[1]; }
static uint32_t size_of(const delta_t *d) { return d->head[4]; }

static bool head_ok(const delta_t *d) {
    uint32_t crc;
    return d->head[0] == DELTA_MAGIC &&
           module_read(module_of(d), d->head[2], offsetof(module_header_t, header_crc), &crc, sizeof crc) &&
           crc == d->head[3];
}
static bool put(delta_t *d, const uint8_t *data, uint32_t len) {
    if (!d->sink(d->ctx, data, len)) {
        d->state = DELTA_STOPPED;
        return false;
    }
    d->produced += len;
    return true;
}
static bool step(delta_t *d) {
    uint32_t kind = d->value & 3, n = d->value >> 2;
    d->value = d->shift = 0;
    if (kind == SEEK) {
        d->at += n & 1 ? ~(n >> 1) : n >> 1; /* module_read() checks the position */
        return true;
    }
    if (n > size_of(d) - d->produced) return false;
    if (kind == COPY) {
        uint8_t piece[128];
        for (uint32_t done = 0, k; done < n; done += k) {
            k = n - done < sizeof piece ? n - done : sizeof piece;
            if (!module_read(module_of(d), d->head[2], d->at + done, piece, k)) return false;
            if (!put(d, piece, k)) return true;
        }
    } else if (n) {
        d->left = n;
        d->state = DELTA_DATA;
    }
    if (kind != LITERAL) d->at += n;
    return true;
}

void delta_feed(delta_t *d, const uint8_t *data, uint32_t len) {
    while (len && d->state < DELTA_BAD) {
        uint32_t used = 1;
        switch (d->state) {
        case DELTA_HEAD:
            ((uint8_t *)d->head)[d->head_bytes++] = *data;
            if (d->head_bytes == sizeof d->head) d->state = head_ok(d) ? DELTA_STEP : DELTA_BAD;
            break;
        case DELTA_STEP:
            if (d->shift > 28) {
                d->state = DELTA_BAD;
                break;
            }
            d->value |= (*data & 127u) << d->shift;
            d->shift += 7;
            if (!(*data & 128) && !step(d)) d->state = DELTA_BAD;
            break;
        case DELTA_DATA:
            used = len < d->left ? len : d->left;
            if (!put(d, data, used)) break;
            d->left -= used;
            if (!d->left) d->state = DELTA_STEP;
            break;
        default:
            break;
        }
        data += used;
        len -= used;
    }
}
bool delta_done(const delta_t *d) {
    return d->state == DELTA_STEP && !d->shift && d->produced == size_of(d);
}
