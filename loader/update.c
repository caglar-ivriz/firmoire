/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include <string.h>
#include "board.h"
#include "firmoire_loader.h"
#include "firmoire_update.h"

#define HEAD 10u

static uint32_t crc32(const uint8_t *p, uint32_t n) {
    uint32_t crc = UINT32_MAX;
    while (n--) {
        crc ^= *p++;
        for (int i = 0; i < 8; i++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
    }
    return ~crc;
}
static uint32_t get32(const uint8_t *p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

void update_init(update_t *u, void *buffer, uint32_t capacity) {
    memset(u, 0, sizeof *u);
    u->buffer = buffer;
    u->capacity = capacity;
}

void update_init_direct(update_t *u, bool (*accept)(uint32_t module_id)) {
    memset(u, 0, sizeof *u);
    u->accept = accept;
}

static bool take(void *ctx, const uint8_t *data, uint32_t len) {
    update_t *u = ctx;
    if (!u->buffer) return module_stream_write(data, len);
    if (len > u->capacity - u->written) return false;
    memcpy(u->buffer + u->written, data, len);
    u->written += len;
    return true;
}
/* The next bytes of a package or delta. */
static update_event_t data(update_t *u, const uint8_t *p, uint32_t len) {
    if (!u->received) {
        u->is_delta = len >= 4 && get32(p) == DELTA_MAGIC;
        delta_init(&u->delta, take, u);
        u->written = 0;
        if (!u->buffer) module_stream_begin(u->accept);
    }
    bool ok;
    if (u->is_delta) {
        delta_feed(&u->delta, p, len);
        ok = u->delta.state < DELTA_BAD;
    } else {
        ok = take(u, p, len);
    }
    u->received += len;
    if (ok) return UPDATE_NONE;
    u->total = u->received = 0;
    if (!u->buffer && (!u->is_delta || u->delta.state == DELTA_STOPPED)) return UPDATE_COMPLETE;
    kprintf(u->is_delta && u->delta.state == DELTA_BAD ? "@refused delta\n" : "@refused size\n");
    return UPDATE_NONE;
}

static update_event_t handle(update_t *u, uint32_t len) {
    uint32_t offset = get32(u->frame + 6);
    switch (u->frame[2]) {
    case 'Q':
        return UPDATE_QUERY;
    case 'R':
        kprintf(u->remove && u->remove(offset) ? "@removed\n" : "@refused remove\n");
        return UPDATE_NONE;
    case 'S':
        u->received = 0;
        u->total = !u->buffer || offset <= u->capacity ? offset : 0;
        if (!u->total) {
            kprintf("@refused size\n");
            return UPDATE_NONE;
        }
        break;
    case 'D': /* a repeated block has a lower offset and is only answered */
        if (offset == u->received && len && len <= u->total - u->received) {
            uint32_t total = u->total;
            update_event_t event = data(u, u->frame + HEAD, len);
            if (event != UPDATE_NONE || u->total != total) return event; /* ended early */
        }
        break;
    case 'E':
        if (u->total && u->received == u->total && offset == u->total) {
            u->total = u->received = 0;
            if (!u->is_delta || delta_done(&u->delta)) return UPDATE_COMPLETE;
            kprintf("@refused delta\n");
            return UPDATE_NONE;
        }
        break;
    default:
        return UPDATE_NONE;
    }
    kprintf("@at %u\n", u->received);
    return UPDATE_NONE;
}

/* After a damaged frame, the bytes received so far are searched for the next one. If they
 * were dropped, data that looks like the start of a frame could keep a sender that repeats
 * the same block out of step forever. */
update_event_t update_feed(update_t *u, uint8_t byte) {
    uint8_t *f = u->frame;
    update_event_t event = UPDATE_NONE;
    bool good = false, bad = false;
    f[u->count++] = byte;
    while (u->count && event == UPDATE_NONE) {
        uint32_t drop = 1;
        if (f[0] == 0xE5 && (u->count < 2 || f[1] == 0x4D)) {
            if (u->count < HEAD) break;
            uint32_t len = f[4] | (uint32_t)f[5] << 8;
            if (len <= UPDATE_BLOCK) {
                if (u->count < HEAD + len + 4) break;
                if (get32(f + HEAD + len) == crc32(f, HEAD + len)) {
                    event = handle(u, len);
                    good = true;
                    drop = HEAD + len + 4;
                } else {
                    bad = true;
                }
            }
        }
        while (drop < u->count && f[drop] != 0xE5) drop++;
        u->count -= drop;
        memmove(f, f + drop, u->count);
    }
    if (bad && !good) kprintf("@bad\n");
    return event;
}
