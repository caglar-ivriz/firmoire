/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Receives a package over any byte stream (UART, socket, USB), into RAM for
 * module_install() or directly into a slot. Damaged, lost or repeated blocks are sent again, so the line may
 * be unreliable. This protects against accidents only; the signature check in
 * the loader decides whether a package is trusted.
 *
 * Frame, little-endian: E5 4D | type u8 | 0 | length u16 | offset u32 | data | CRC-32 of
 * everything before. Types:
 *   'S' start       offset = size of the package
 *   'D' data        up to UPDATE_BLOCK bytes at offset
 *   'R' remove      offset = module ID; answered with @removed or @refused remove
 *   'E' end         offset = size of the package
 * Instead of a package, a delta may be sent (tools/delta.py). It is applied on arrival, so
 * the firmware always gets the package. If that fails, the answer is "@refused delta".
 *   'Q' query
 * S, D and an E that does not fit are answered with "@at N": N bytes have arrived,
 * continue there. A damaged frame is answered with "@bad". */
#ifndef FIRMOIRE_UPDATE_H
#define FIRMOIRE_UPDATE_H
#include <stdint.h>
#include "firmoire_delta.h"

#define UPDATE_BLOCK 1024u

typedef enum {
    UPDATE_NONE,
    UPDATE_COMPLETE, /* call module_install() with the buffer, or without one module_stream_end().
                      * That may also be due to an early error: it tells which */
    UPDATE_QUERY,    /* the other side asks for the running versions */
} update_event_t;

typedef struct {
    uint8_t *buffer; /* NULL: directly into a slot */
    bool (*accept)(uint32_t module_id);
    /* Set it after the init function to allow the removal of modules; false: refused. In contrast to a package, the
     * request is not signed: whoever can reach the line can remove modules. */
    bool (*remove)(uint32_t module_id);
    uint32_t capacity, written, total, received, count; /* count: bytes of the current frame */
    uint8_t frame[10 + UPDATE_BLOCK + 4];
    bool is_delta;
    delta_t delta;
} update_t;

/* buffer: word-aligned and at least STAGING_SIZE bytes, because module_install()
 * may look that far. */
void update_init(update_t *u, void *buffer, uint32_t capacity);
/* Without a buffer: uses module_stream_begin(accept) and module_stream_write(). */
void update_init_direct(update_t *u, bool (*accept)(uint32_t module_id));
update_event_t update_feed(update_t *u, uint8_t byte);
#endif
