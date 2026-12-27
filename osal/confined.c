/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Confined tasks (include/osal.h): what does not depend on the processor or on the RTOS. confined_arm.c and confined_riscv.c protect the memory and
 * are the gate into the firmware; freertos_confined.c and rtx_confined.c connect them to an RTOS. Its kernel stays as it is, and its own tasks
 * keep their privileges.
 *
 * Memory of such a task, in one piece:  | kernel stack | stack |
 * While it runs without privileges, the kernel stack is empty. */
#ifdef OS_PROTECTS
#include <string.h>
#include "confined.h"

confined_t *volatile confined_current;

/* --- memory for confined tasks --- The heap of the RTOS cannot align. Large pieces from the bottom, small ones from the top, so that room for a large one remains */
#define UNIT 128u
static uint8_t area[CONFINED_AREA] __attribute__((section(".aligned"), aligned(1024)));
static uint8_t taken[CONFINED_AREA / UNIT]; /* 1: first unit of a piece, 2: another one */
_Static_assert(CONFINED_AREA % UNIT == 0, "whole units");
/* p + before is a multiple of align */
static void *area_alloc(uint32_t before, uint32_t align, uint32_t size) {
    uint32_t n = (before + size + UNIT - 1) / UNIT, all = sizeof area / UNIT, i;
    void *p = NULL;
    if (!size || size > sizeof area || n > all) return NULL;
    int32_t lock = confined_lock();
    for (uint32_t k = 0; !p && k <= all - n; k++) {
        uint32_t at = size >= 16384 ? k : all - n - k;
        if (((uint32_t)area + at * UNIT + before) % align) continue;
        for (i = 0; i < n && !taken[at + i]; i++) {}
        if (i < n) continue;
        memset(&taken[at], 2, n);
        taken[at] = 1;
        p = area + at * UNIT;
    }
    confined_unlock(lock);
    return p;
}
bool os_area_free(void *p) {
    uint32_t at = (uint32_t)p - (uint32_t)area;
    if (at >= sizeof area) return false;
    if (at % UNIT || taken[at / UNIT] != 1) os_failed("memory given back that was not taken", NULL);
    int32_t lock = confined_lock();
    at /= UNIT;
    do taken[at++] = 0; while (at < sizeof area / UNIT && taken[at] == 2);
    confined_unlock(lock);
    return true;
}
uint32_t os_area_unused(void) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < sizeof area / UNIT; i++) n += taken[i] ? 0 : UNIT;
    return n;
}
void *os_aligned_alloc(size_t align, size_t size) { return align ? area_alloc(0, align, size) : NULL; }

/* --- tasks --- */
_Static_assert(!(FLASH_REGION_SIZE & (FLASH_REGION_SIZE - 1)) && FLASH_REGION_ADDR % FLASH_REGION_SIZE == 0, "a region");
bool confined_prepare(confined_t *t, uint32_t stack, const os_memory_t memory[OS_MAX_MEMORY]) {
    if (!stack || stack > sizeof area / 2 || !confined_unit_ready()) return false;
    for (uint32_t i = 0; i < OS_MAX_MEMORY; i++) {
        uint32_t size = memory[i].size, start = (uint32_t)memory[i].start;
        if (size && (size != os_region_size(size) || start % os_region_align(size))) return false;
        for (uint32_t k = 0; size && k < i; k++)
            if (memory[k].size && start < (uint32_t)memory[k].start + memory[k].size && (uint32_t)memory[k].start < start + size) return false;
    }
    uint32_t size = os_region_size(stack < 256 ? 256 : stack);
    uint8_t *m = area_alloc(KERNEL_STACK, os_region_align(size), size);
    if (!m) return false;
    t->memory = m, t->stack = m + KERNEL_STACK, t->stack_size = size, t->inside = false;
    memcpy(t->area, memory, sizeof t->area);
    confined_set_region(t, 0, (uint32_t)t->stack, size);
    for (uint32_t i = 0; i < OS_MAX_MEMORY; i++) confined_set_region(t, 1 + i, (uint32_t)memory[i].start, memory[i].size);
    return true;
}
static uint32_t unused(const uint8_t *p, uint32_t size) {
    uint32_t n = 0;
    while (n < size && p[n] == STACK_FILL) n++;
    return n;
}
uint32_t confined_stack_unused(const confined_t *t) { return unused(t->stack, t->stack_size); }
uint32_t os_call_stack_unused(os_task_t *task) { return unused(confined_of(task)->memory + 4, KERNEL_STACK - 4); } /* RTX has a mark at the end */

/* --- pointers --- */
static bool inside(uint32_t p, uint32_t size, uint32_t start, uint32_t length) {
    return p - start < length && size <= length - (p - start);
}
bool os_may_write(const void *p, size_t size) {
    const confined_t *t = confined_current;
    if (!size || !t) return true;
    bool ok = inside((uint32_t)p, size, (uint32_t)t->stack, t->stack_size);
    for (uint32_t i = 0; i < OS_MAX_MEMORY; i++) ok |= inside((uint32_t)p, size, (uint32_t)t->area[i].start, t->area[i].size);
    return ok;
}
bool os_may_read(const void *p, size_t size) {
    return os_may_write(p, size) || inside((uint32_t)p, size, FLASH_REGION_ADDR, FLASH_REGION_SIZE) ||
           inside((uint32_t)p, size, SLOT_ADDR, SLOT_COUNT * SLOT_SIZE);
}
#endif
