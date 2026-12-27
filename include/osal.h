/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* What firmware needs from an RTOS. One file in osal/ provides it for each RTOS; firmware/osaltest checks such a file.
 * Neither the loader nor any module uses this. Not for interrupts, unless it says so. Times are in ms. */
#ifndef OSAL_H
#define OSAL_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define OS_FOREVER UINT32_MAX

/* Starts the RTOS with one task. Before it, only the functions that create something may be used. */
_Noreturn void os_start(void (*run)(void *), void *arg, const char *name, uint32_t stack, uint32_t priority);

/* --- tasks --- stack: bytes. priority: 1 (lowest) to 4. A task with a higher one runs whenever it can; equal ones
 * take turns. name must stay valid. NULL: not enough memory. run() must not return, but call os_task_finish(). */
typedef struct os_task os_task_t;
/* *handle is set before the task runs for the first time. Returns false and sets NULL if there is no memory. */
bool os_task_create(os_task_t **handle, void (*run)(void *), void *arg, const char *name, uint32_t stack, uint32_t priority);
_Noreturn void os_task_finish(void);     /* the calling task never runs again. Its memory stays until os_task_delete() */
bool os_task_finished(os_task_t *task);
void os_task_delete(os_task_t *task);    /* one that has finished; frees all its memory at once */
os_task_t *os_task_self(void);
bool os_task_ready(os_task_t *task);     /* it could go on, but another task has the CPU */
uint32_t os_task_stack_unused(os_task_t *task); /* bytes that were never used */
void os_task_raise(os_task_t *task, uint32_t priority); /* another task gets at least that priority, at once. It may lose it when it unlocks a mutex */
void os_task_priority(uint32_t priority); /* the calling task's own, up or down. Not while it holds a mutex */

/* --- time --- */
uint32_t os_ms(void);                    /* since the start; wraps around. Also for interrupts */
void os_sleep(uint32_t ms);              /* at least that long; 0 lets others of the same priority run */
void os_wait(uint32_t ms);               /* the same, but os_wake() ends it, even if it came before */
void os_wake(os_task_t *task);

/* --- mutexes --- not recursive. The owner inherits the priority of those who wait. NULL: not enough memory */
void *os_mutex_create(void);
void os_mutex_destroy(void *mutex);
void os_mutex_lock(void *mutex);
void os_mutex_unlock(void *mutex);
bool os_mutex_is_mine(void *mutex);      /* locked by the calling task */

/* --- queues --- of items with a fixed size, which are copied. NULL: not enough memory */
void *os_queue_create(uint32_t length, uint32_t item_size);
void os_queue_destroy(void *queue);      /* nobody may be waiting for it */
bool os_queue_send(void *queue, const void *item, uint32_t ms); /* false: still full after that time */
bool os_queue_receive(void *queue, void *item, uint32_t ms);    /* false: still empty after that time */

/* --- memory --- for tasks, mutexes, queues and modules */
void *os_calloc(size_t n, size_t size);  /* NULL if there is none left, or for 0 bytes */
void os_free(void *p);                   /* NULL is allowed */
uint32_t os_heap_free(void);             /* bytes; the same again after everything was given back */

/* Short pieces of code that nothing may interrupt. Can be nested. */
uint32_t os_critical_enter(void);
void os_critical_exit(uint32_t before);

/* --- confined tasks --- only if the build defines OS_PROTECTS, because the RTOS and the chip can do it.
 * Such a task runs without privileges. It can write to its stack and to the given memory, and read these and the flash.
 * Everything else faults: other RAM, devices, the interrupt controller. It cannot disable interrupts.
 * It must not call any function of this file but os_call() and os_pool_*(), nor use variables of the firmware. */
#ifdef OS_PROTECTS
typedef struct { void *start; uint32_t size; } os_memory_t; /* size: 0, or as follows */
/* What the MPU can cover: on ARMv7-M and RISC-V a power of two from 32, at a multiple of it; on ARMv8-M any multiple of 32, at one. size: 1 to 2^30 */
static inline uint32_t os_region_size(uint32_t size) { /* rounded up */
#if __ARM_ARCH >= 8
    return (size + 31) & ~31u;
#else
    uint32_t n = 32;
    while (n < size) n *= 2;
    return n;
#endif
}
static inline uint32_t os_region_align(uint32_t size) {
#if __ARM_ARCH >= 8
    (void)size;
    return 32;
#else
    return size;
#endif
}
#define OS_MAX_MEMORY 3u /* what 8 MPU regions leave */
/* Also false if the memory cannot be protected like that. arg is passed on, not checked. */
bool os_task_create_confined(os_task_t **handle, void (*run)(void *), void *arg, const char *name, uint32_t stack, uint32_t priority,
                             const os_memory_t memory[OS_MAX_MEMORY]);
/* Calls os_called() with privileges, in the same task, on another stack of 1 KB or more. */
uintptr_t os_call(uint32_t what, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uintptr_t e);
uintptr_t os_called(uint32_t what, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uintptr_t e); /* the firmware provides it */
uint32_t os_call_stack_unused(os_task_t *task); /* bytes of that stack that were never used */
/* Inside os_called(): may the calling task itself access all of that? */
bool os_may_read(const void *p, size_t size);
bool os_may_write(const void *p, size_t size);
/* Ends a confined task from outside, at once. False: it is inside os_called(), where it could hold a mutex. Then try again,
 * or let os_called() end it. Not for the calling task. Then os_task_delete(). */
bool os_task_kill(os_task_t *task);
/* The firmware provides this: a confined task did something forbidden, or its stack is full. The RTOS has ended it; the others go on.
 * In interrupt context. pc: where, or 0 if unknown; lr: probably the caller. */
void os_task_faulted(os_task_t *task, const char *why, uint32_t pc, uint32_t lr);

void *os_aligned_alloc(size_t align, size_t size); /* for such memory. os_free() */
#endif

/* --- pools --- osal/pool.c: a heap inside some memory, for one user at a time. A confined task has one in its own memory and uses it without
 * os_call(), so it can only damage its own. */
#define OS_POOL_MIN 256u
void os_pool_init(void *memory, uint32_t size); /* aligned to 8. size: at least OS_POOL_MIN */
void *os_pool_calloc(void *memory, size_t n, size_t size); /* like os_calloc() */
void os_pool_free(void *memory, void *p);
uint32_t os_pool_unused(void *memory); /* bytes */

/* The firmware provides this. Called for a stack overflow and for errors inside the RTOS. task may be NULL. Any context. */
_Noreturn void os_failed(const char *why, os_task_t *task);
#endif
