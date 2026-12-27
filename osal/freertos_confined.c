/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Confined tasks on FreeRTOS: what osal/confined.c needs from it. Options: FreeRTOSConfig.h, for OS_PROTECTS. */
#ifdef OS_PROTECTS
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "confined.h"
#undef SVC_Handler /* FreeRTOSConfig.h renames those of the kernel */
#undef PendSV_Handler
#if __ARM_ARCH >= 8 && !configRUN_FREERTOS_SECURE_ONLY
#error "only tried in the secure state"
#endif

typedef struct {
    StaticTask_t tcb; /* first: the handle */
    confined_t c;
} task_t;

confined_t *confined_of(os_task_t *task) { return (confined_t *)xTaskGetApplicationTaskTag((TaskHandle_t)task); }
int32_t confined_lock(void) {
    vTaskSuspendAll();
    return 0;
}
void confined_unlock(int32_t before) {
    (void)before;
    xTaskResumeAll();
}
void confined_privileges(confined_t *t, bool on) { (void)t, (void)on; } /* this kernel does not touch them */
void os_switched_in(void *tag) { confined_switched_in(tag); } /* traceTASK_SWITCHED_IN(), in the interrupt that switches */
#ifdef __riscv
#define BEGIN_CODE    confined_begin
#define BEGIN_ARG     &t->c
#define RTOS_STACK(t) KERNEL_STACK
#else
#define BEGIN_CODE    run
#define BEGIN_ARG     arg
#define RTOS_STACK(t) (KERNEL_STACK + (t)->c.stack_size)

__attribute__((used)) static _Noreturn void foreign_svc(void) { os_failed("SVC from a task that is not confined", NULL); }
void SVC_Handler(void);
__attribute__((naked)) void SVC_Handler(void) { /* on the main stack: the kernel starts its first task. A task cannot do that */
    __asm volatile("tst lr, #4\n beq freertos_svc\n mrs r0, psp\n mov r1, lr\n bl confined_gate\n cbz r0, 1f\n bx r0\n 1: b foreign_svc");
}
void PendSV_Handler(void);
__attribute__((naked)) void PendSV_Handler(void) {
    __asm volatile("mrs r0, psp\n mov r1, lr\n bl confined_before_switch\n mov lr, r0\n b freertos_pendsv");
}
#endif

bool os_task_create_confined(os_task_t **handle, void (*run)(void *), void *arg, const char *name, uint32_t stack, uint32_t priority,
                             const os_memory_t memory[OS_MAX_MEMORY]) {
    *handle = NULL;
    task_t *t = pvPortCalloc(1, sizeof *t);
    if (!t || !confined_prepare(&t->c, stack, memory)) {
        vPortFree(t);
        return false;
    }
    t->c.task = (os_task_t *)t;
#ifdef __riscv
    t->c.run = run, t->c.arg = arg;
    memset(t->c.stack, STACK_FILL, t->c.stack_size);
#endif
    vTaskSuspendAll(); /* it must not run before it is confined */
    TaskHandle_t h = xTaskCreateStatic(BEGIN_CODE, name ? name : "", RTOS_STACK(t) / sizeof(StackType_t), BEGIN_ARG, priority,
                                       (StackType_t *)t->c.memory, &t->tcb);
    configASSERT(h == (TaskHandle_t)t);
    vTaskSetApplicationTaskTag(h, (TaskHookFunction_t)&t->c);
    *handle = (os_task_t *)t;
    xTaskResumeAll();
    return true;
}
/* For osal/freertos.c. False: not a confined one. */
bool os_confined_delete(os_task_t *task) {
    confined_t *c = confined_of(task);
    if (!c) return false;
    vTaskDelete((TaskHandle_t)task); /* frees nothing: we have provided the memory */
    os_area_free(c->memory);
    vPortFree(task);
    return true;
}
bool os_confined_stack_unused(os_task_t *task, uint32_t *bytes) {
    const confined_t *c = confined_of(task);
    if (c) *bytes = confined_stack_unused(c);
    return c != NULL;
}
bool os_task_kill(os_task_t *task) {
    taskENTER_CRITICAL();
    bool finished = os_task_finished(task), outside = finished || !confined_of(task)->inside;
    if (outside && !finished) vTaskSuspend((TaskHandle_t)task);
    taskEXIT_CRITICAL();
    return outside;
}
#endif
