/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* A small heap in given memory (include/osal.h): for confined tasks, and for an RTOS that has none. First fit. */
#include <string.h>
#include "osal.h"

typedef struct { uint32_t size, used; } block_t; /* size: with this head, a multiple of 8. The next block follows */
typedef struct { uint32_t size, unused; } pool_t;

void os_pool_init(void *memory, uint32_t size) {
    size &= ~7u;
    *(pool_t *)memory = (pool_t){size, 0};
    *(block_t *)((pool_t *)memory + 1) = (block_t){size - sizeof(pool_t), 0};
}
void *os_pool_calloc(void *memory, size_t n, size_t size) {
    size_t total;
    if (__builtin_mul_overflow(n, size, &total) || !total || total > ((pool_t *)memory)->size) return NULL;
    uint8_t *end = (uint8_t *)memory + ((pool_t *)memory)->size;
    uint32_t need = ((uint32_t)total + 7 + sizeof(block_t)) & ~7u;
    for (block_t *b = (block_t *)((pool_t *)memory + 1); (uint8_t *)b < end; b = (block_t *)((uint8_t *)b + b->size)) {
        if (b->size < sizeof *b) return NULL; /* the task has written over it */
        if (b->used) continue;
        for (block_t *next; next = (block_t *)((uint8_t *)b + b->size), (uint8_t *)next < end && !next->used && next->size;) b->size += next->size;
        if (b->size < need) continue;
        if (b->size - need >= 2 * sizeof *b) {
            *(block_t *)((uint8_t *)b + need) = (block_t){b->size - need, 0};
            b->size = need;
        }
        b->used = 1;
        return memset(b + 1, 0, total);
    }
    return NULL;
}
void os_pool_free(void *memory, void *p) {
    (void)memory;
    if (p) ((block_t *)p - 1)->used = 0; /* joined with its neighbours by the next os_pool_calloc() */
}
uint32_t os_pool_unused(void *memory) {
    uint8_t *end = (uint8_t *)memory + ((pool_t *)memory)->size;
    uint32_t n = 0;
    for (block_t *b = (block_t *)((pool_t *)memory + 1); (uint8_t *)b < end && b->size >= sizeof *b; b = (block_t *)((uint8_t *)b + b->size))
        n += b->used ? 0 : b->size;
    return n;
}
