/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Rebuilds a package from the installed version and a small delta (tools/delta.py), while
 * the delta arrives. A delta is not signed: whatever it contains, nothing is accessed outside
 * the old package, no more than the announced size is produced, and the signature of the
 * result is checked by the installation.
 *
 * Format, little-endian: "EDLT", module id, old version, header CRC of the old package, size
 * of the new package; then steps. A step is a number (7 bits per byte, lowest first, bit 7:
 * more follows) with the kind in its lowest 2 bits and a length n above:
 *   0 literal   n bytes follow: append them
 *   1 copy      append n bytes from the old position, and advance it
 *   2 seek      move the old position by n, coded as 2n or -2n - 1
 *   3 replace   as literal, and advance the old position too
 * The old package is taken without its signature. */
#ifndef FIRMOIRE_DELTA_H
#define FIRMOIRE_DELTA_H
#include <stdbool.h>
#include <stdint.h>

#define DELTA_MAGIC 0x544C4445u

/* Takes the next bytes of the new package; false stops the decoder. */
typedef bool (*delta_sink_t)(void *ctx, const uint8_t *data, uint32_t len);

typedef struct {
    delta_sink_t sink;
    void *ctx;
    uint32_t produced, at, left, value, shift;
    uint32_t head[5], head_bytes;
    enum { DELTA_HEAD, DELTA_STEP, DELTA_DATA, DELTA_BAD, DELTA_STOPPED } state;
} delta_t;

void delta_init(delta_t *d, delta_sink_t sink, void *ctx);
/* Sets the state to DELTA_BAD if the delta is damaged or made for another package, and to
 * DELTA_STOPPED if the sink returned false. */
void delta_feed(delta_t *d, const uint8_t *data, uint32_t len);
bool delta_done(const delta_t *d); /* the whole package was rebuilt */
#endif
