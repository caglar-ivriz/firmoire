/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* include/osal.h for any RTOS with the CMSIS-RTOS2 API, such as Keil RTX5. Without memory protection for tasks.
 * With OS_PROTECTS, rtx_confined.c adds that for RTX5.
 * It uses nothing but that API. What the API does not have is in a small file for each RTOS: cmsis_rtx.c, cmsis_freertos.c. PORTING.md tells what goes there. */
#include "cmsis_os2.h"
#include "osal.h"
#include "cmsis_rtos2.h"
#ifdef OS_PROTECTS
#include "confined.h"
#else
#define os_area_free(p) false
#define os_area_unused() 0u
#endif

#ifndef OS_HEAP_SIZE
#define OS_HEAP_SIZE (64u * 1024u)
#endif
_Static_assert(OS_FOREVER == osWaitForever, "passed on as it is");

os_task_t os_cmsis_tasks[OS_MAX_TASKS]; /* not in the heap: a task whose stack overflows would damage it, just when we need it */

/* --- memory --- the API has only blocks of a fixed size */
static uint64_t heap[OS_HEAP_SIZE / 8];
static void begin(void) { /* whatever is called first */
    static bool begun;
    if (begun) return;
    begun = true;
    os_pool_init(heap, sizeof heap);
    if (osKernelInitialize() != osOK) os_failed("the RTOS does not start", NULL);
}
/* osKernelLock() fails before the start and in handlers, where nobody can come in between. Then osKernelRestoreLock() does nothing. */
void *os_calloc(size_t n, size_t size) {
    begin();
    int32_t lock = osKernelLock();
    void *p = os_pool_calloc(heap, n, size);
    osKernelRestoreLock(lock);
    return p;
}
void os_free(void *p) {
    if (os_area_free(p)) return;
    int32_t lock = osKernelLock();
    os_pool_free(heap, p);
    osKernelRestoreLock(lock);
}
uint32_t os_heap_free(void) {
    int32_t lock = osKernelLock();
    uint32_t n = os_pool_unused(heap) + os_area_unused();
    osKernelRestoreLock(lock);
    return n;
}
uint32_t os_critical_enter(void) {
    uint32_t before;
    __asm volatile("mrs %0, primask\n cpsid i" : "=r"(before) :: "memory");
    return before;
}
void os_critical_exit(uint32_t before) { __asm volatile("msr primask, %0" :: "r"(before) : "memory"); }

/* --- time --- */
static uint32_t at_least(uint32_t ms) { return ms && ms < OS_FOREVER - 1 ? ms + 1 : ms; } /* the running tick is shorter */
uint32_t os_ms(void) { return osKernelGetTickCount(); }
void os_sleep(uint32_t ms) {
    if (ms) osDelay(at_least(ms));
    else osThreadYield();
}
void os_wait(uint32_t ms) { osThreadFlagsWait(1, osFlagsWaitAny, at_least(ms)); }
void os_wake(os_task_t *task) { osThreadFlagsSet(task->id, 1); }

/* --- tasks --- */
static osPriority_t priority_of(uint32_t priority) { return (osPriority_t)(osPriorityLow + (int32_t)(priority - 1) * (osPriorityBelowNormal - osPriorityLow)); }

os_task_t *os_cmsis_task(osThreadId_t id) {
    for (uint32_t i = 0; id && i < OS_MAX_TASKS; i++)
        if (os_cmsis_tasks[i].id == id) return &os_cmsis_tasks[i];
    return NULL;
}
os_task_t *os_task_self(void) { return os_cmsis_task(osThreadGetId()); }
static void body(void *arg) {
    os_task_t *t = arg;
    t->id = osThreadGetId();
    t->run(t->arg);
}
bool os_cmsis_create(os_task_t **handle, void (*run)(void *), void *arg, osThreadAttr_t *attr, uint32_t priority, struct confined *confined) {
    os_task_t *t = NULL;
    begin();
    uint32_t before = os_critical_enter();
    for (uint32_t i = 0; !t && i < OS_MAX_TASKS; i++)
        if (!os_cmsis_tasks[i].used) *(t = &os_cmsis_tasks[i]) = (os_task_t){.used = true, .run = run, .arg = arg};
    os_critical_exit(before);
    *handle = t;
    if (!t) return false;
    attr->priority = priority_of(priority);
#ifdef OS_PROTECTS
    t->confined = confined;
    if (confined) confined->task = t, attr->attr_bits |= osThreadZone((uint32_t)(t - os_cmsis_tasks) + 1);
#endif
    /* It may run before osThreadNew() returns, and must have its id then. A confined one cannot set it itself, but on RTX it is this address */
    if (confined) t->id = attr->cb_mem;
    osThreadId_t id = confined ? osThreadNew(run, arg, attr) : osThreadNew(body, t, attr);
    if (id) {
        t->id = id;
        return true;
    }
    t->id = NULL;
    *handle = NULL;
    t->used = false;
    return false;
}
bool os_task_create(os_task_t **handle, void (*run)(void *), void *arg, const char *name, uint32_t stack, uint32_t priority) {
    return os_cmsis_create(handle, run, arg, &(osThreadAttr_t){.name = name, .stack_size = (stack + 7) & ~7u}, priority, NULL);
}
_Noreturn void os_start(void (*run)(void *), void *arg, const char *name, uint32_t stack, uint32_t priority) {
    os_task_t *task;
    if (!os_task_create(&task, run, arg, name, stack, priority)) os_failed("not enough memory to start", NULL);
    if (osKernelGetTickFreq() != 1000) os_failed("the RTOS needs a tick of 1 ms", NULL);
    osKernelStart();
    os_failed("the RTOS does not start", NULL);
}
_Noreturn void os_task_finish(void) {
    os_task_t *t = os_task_self();
    t->finished = true;
    for (;;) osThreadSuspend(t->id); /* not osThreadExit(): that frees its memory at some later time */
}
bool os_task_finished(os_task_t *task) { return task->finished; }
void os_task_delete(os_task_t *task) {
    if (osThreadTerminate(task->id) != osOK) os_failed("a task cannot be deleted", task);
    task->id = NULL; /* another one may get it */
#ifdef OS_PROTECTS
    if (task->confined) os_area_free(task->confined->memory), os_free(task->confined);
#endif
    task->used = false;
}
bool os_task_ready(os_task_t *task) { return !task->finished && osThreadGetState(task->id) == osThreadReady; }
uint32_t os_task_stack_unused(os_task_t *task) {
#ifdef OS_PROTECTS
    if (task->confined) return confined_stack_unused(task->confined);
#endif
    return osThreadGetStackSpace(task->id);
}
void os_task_raise(os_task_t *task, uint32_t priority) {
    int32_t lock = osKernelLock();
    if (osThreadGetPriority(task->id) < priority_of(priority)) osThreadSetPriority(task->id, priority_of(priority));
    osKernelRestoreLock(lock);
}
void os_task_priority(uint32_t priority) { osThreadSetPriority(osThreadGetId(), priority_of(priority)); }

/* --- mutexes, queues --- */
void *os_mutex_create(void) {
    begin();
    return osMutexNew(&(const osMutexAttr_t){.attr_bits = osMutexPrioInherit});
}
void os_mutex_destroy(void *mutex) { osMutexDelete(mutex); }
void os_mutex_lock(void *mutex) { osMutexAcquire(mutex, osWaitForever); }
void os_mutex_unlock(void *mutex) { osMutexRelease(mutex); }
bool os_mutex_is_mine(void *mutex) { return osMutexGetOwner(mutex) == osThreadGetId(); }

void *os_queue_create(uint32_t length, uint32_t item_size) {
    begin();
    return osMessageQueueNew(length, item_size, NULL);
}
void os_queue_destroy(void *queue) { osMessageQueueDelete(queue); }
bool os_queue_send(void *queue, const void *item, uint32_t ms) { return osMessageQueuePut(queue, item, 0, ms) == osOK; }
bool os_queue_receive(void *queue, void *item, uint32_t ms) { return osMessageQueueGet(queue, item, NULL, ms) == osOK; }
