/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* FreeRTOS under osal/cmsis_rtos2.c, through Arm's CMSIS-RTOS2 layer for it. Only to test that file with a second RTOS: osal/freertos.c is better,
 * because it can protect memory. */
#include "FreeRTOS.h"
#include "task.h"
#include "cmsis_rtos2.h"

uint32_t SystemCoreClock = CPU_HZ;

void vApplicationStackOverflowHook(TaskHandle_t task, char *name);
void vApplicationStackOverflowHook(TaskHandle_t task, char *name) {
    (void)name;
    os_failed("stack overflow", os_cmsis_task(task));
}
_Noreturn void assert_failed(const char *file, int line) { /* configASSERT */
    kprintf("\nassert %s:%d", file, line);
    os_failed("assertion failed", NULL);
}
void vApplicationMallocFailedHook(void);
void vApplicationMallocFailedHook(void) {}
void vApplicationTickHook(void);
void vApplicationTickHook(void) {}
/* Instead of one of its heap_*.c, so that os_heap_free() shows everything */
void *pvPortMalloc(size_t size) { return os_calloc(1, size); }
void vPortFree(void *p) { os_free(p); }
