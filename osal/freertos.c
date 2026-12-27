/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* include/osal.h for FreeRTOS. FreeRTOSConfig.h: firmware/freertos. */
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "queue.h"
#include "osal.h"

_Static_assert(configTICK_RATE_HZ == 1000, "times are in ms");
_Static_assert(configMAX_PRIORITIES > 4, "priorities 1 to 4");

static TickType_t ticks(uint32_t ms) { return ms; } /* OS_FOREVER is portMAX_DELAY */
static TickType_t at_least(uint32_t ms) { return ms && ms < portMAX_DELAY - 1 ? ms + 1 : ms; } /* the running tick is shorter */
static TaskHandle_t handle(os_task_t *task) { return (TaskHandle_t)task; }

void vApplicationStackOverflowHook(TaskHandle_t task, char *name);
void vApplicationStackOverflowHook(TaskHandle_t task, char *name) {
    (void)name;
    os_failed("stack overflow", (os_task_t *)task);
}
_Noreturn void assert_failed(const char *file, int line) { /* configASSERT */
    kprintf("\nassert %s:%d", file, line);
    os_failed("assertion failed", NULL);
}
void vApplicationMallocFailedHook(void);
void vApplicationMallocFailedHook(void) {} /* the caller gets NULL */
void vApplicationTickHook(void);
void vApplicationTickHook(void) {}

bool os_task_create(os_task_t **task, void (*run)(void *), void *arg, const char *name, uint32_t stack, uint32_t priority) {
    *task = NULL;
    return xTaskCreate(run, name, stack / sizeof(StackType_t), arg, priority, (TaskHandle_t *)task) == pdPASS;
}
_Noreturn void os_start(void (*run)(void *), void *arg, const char *name, uint32_t stack, uint32_t priority) {
    os_task_t *task;
    if (os_task_create(&task, run, arg, name, stack, priority)) vTaskStartScheduler(); /* returns without heap for the idle task */
    os_failed("not enough memory to start", NULL);
}
_Noreturn void os_task_finish(void) {
    for (;;) vTaskSuspend(NULL); /* not vTaskDelete(NULL): the idle task would free its memory at some later time */
}
bool os_task_finished(os_task_t *task) { return eTaskGetState(handle(task)) == eSuspended; }
#ifdef OS_PROTECTS /* freertos_confined.c */
bool os_confined_delete(os_task_t *task);
bool os_confined_stack_unused(os_task_t *task, uint32_t *bytes);
bool os_area_free(void *p);
uint32_t os_area_unused(void);
#else
#define os_confined_delete(task) false
#define os_confined_stack_unused(task, bytes) false
#define os_area_free(p) false
#define os_area_unused() 0u
#endif
void os_task_delete(os_task_t *task) {
    if (!os_confined_delete(task)) vTaskDelete(handle(task));
}
os_task_t *os_task_self(void) { return (os_task_t *)xTaskGetCurrentTaskHandle(); }
bool os_task_ready(os_task_t *task) { return eTaskGetState(handle(task)) == eReady; }
uint32_t os_task_stack_unused(os_task_t *task) {
    uint32_t bytes = 0;
    return os_confined_stack_unused(task, &bytes) ? bytes : uxTaskGetStackHighWaterMark(handle(task)) * sizeof(StackType_t);
}

void os_task_raise(os_task_t *task, uint32_t priority) {
    vTaskSuspendAll();
    if (uxTaskPriorityGet(handle(task)) < priority) vTaskPrioritySet(handle(task), priority);
    xTaskResumeAll();
}
void os_task_priority(uint32_t priority) { vTaskPrioritySet(NULL, priority); }

uint32_t os_ms(void) { return xTaskGetTickCountFromISR(); } /* reads one word: allowed everywhere */
void os_sleep(uint32_t ms) {
    if (ms) vTaskDelay(at_least(ms));
    else { taskYIELD(); }
}
void os_wait(uint32_t ms) { ulTaskNotifyTake(pdTRUE, at_least(ms)); }
void os_wake(os_task_t *task) { xTaskNotifyGive(handle(task)); }

void *os_mutex_create(void) { return xSemaphoreCreateMutex(); }
void os_mutex_destroy(void *mutex) { vSemaphoreDelete(mutex); }
void os_mutex_lock(void *mutex) { xSemaphoreTake(mutex, portMAX_DELAY); }
void os_mutex_unlock(void *mutex) { xSemaphoreGive(mutex); }
bool os_mutex_is_mine(void *mutex) { return xSemaphoreGetMutexHolder(mutex) == xTaskGetCurrentTaskHandle(); }

void *os_queue_create(uint32_t length, uint32_t item_size) { return xQueueCreate(length, item_size); }
void os_queue_destroy(void *queue) { vQueueDelete(queue); }
bool os_queue_send(void *queue, const void *item, uint32_t ms) { return xQueueSend(queue, item, ticks(ms)) == pdTRUE; }
bool os_queue_receive(void *queue, void *item, uint32_t ms) { return xQueueReceive(queue, item, ticks(ms)) == pdTRUE; }

void *os_calloc(size_t n, size_t size) { return n && size ? pvPortCalloc(n, size) : NULL; }
void os_free(void *p) {
    if (!os_area_free(p)) vPortFree(p);
}
uint32_t os_heap_free(void) { return xPortGetFreeHeapSize() + os_area_unused(); }

/* All interrupts: a fault or an assertion may leave this one for good. */
uint32_t os_critical_enter(void) {
    uint32_t before;
#ifdef __riscv
    __asm volatile("csrrci %0, mstatus, 8" : "=r"(before) :: "memory");
#else
    __asm volatile("mrs %0, primask\n cpsid i" : "=r"(before) :: "memory");
#endif
    return before;
}
void os_critical_exit(uint32_t before) {
#ifdef __riscv
    __asm volatile("csrs mstatus, %0" :: "r"(before & 8) : "memory");
#else
    __asm volatile("msr primask, %0" :: "r"(before) : "memory");
#endif
}
