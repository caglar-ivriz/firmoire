/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Confined tasks on Keil RTX5: what osal/confined.c needs from it. RTX has zones and unprivileged threads itself, but its own SVC runs any function whose address a
 * thread passes, with privileges. So SVCs of a confined task never reach RTX: only the firmware calls it, after our gate. Options: RTX_Config.h, for OS_PROTECTS. */
#ifdef OS_PROTECTS
#include "RTE_Components.h"
#include CMSIS_device_header
#include "rtx_os.h"
#include "cmsis_rtos2.h"
#include "confined.h"
#undef SVC_Handler /* RTX_Config.h renames those of RTX, for its assembler file */
#undef PendSV_Handler
#undef SysTick_Handler
#if DOMAIN_NS
#error "only tried in the secure state"
#endif

typedef struct {
    confined_t c; /* first */
    osRtxThread_t thread;
} task_t;

confined_t *confined_of(os_task_t *task) { return task->confined; }
int32_t confined_lock(void) { return osKernelLock(); }
void confined_unlock(int32_t before) { osKernelRestoreLock(before); }
/* RTX sets the privileges from this when it chooses a thread. confined_switched_in() comes after that and sets them again, so this only matters if RTX ever
 * chooses the running thread again: then the zone does not change. No test does that. */
void confined_privileges(confined_t *t, bool on) {
    osRtxThread_t *thread = &((task_t *)t)->thread;
    thread->attr = (uint8_t)((thread->attr & ~(osThreadPrivileged | osThreadUnprivileged)) | (on ? osThreadPrivileged : osThreadUnprivileged));
}
/* RTX calls this when it switches to a thread of another zone. Each confined task has its own, and 0 is for all others: os_cmsis_create() */
void osZoneSetup_Callback(uint32_t zone) { confined_switched_in(zone ? os_cmsis_tasks[zone - 1].confined : NULL); }

void SVC_Handler(void);
__attribute__((naked)) void SVC_Handler(void) {
    __asm volatile("tst lr, #4\n beq rtx_svc\n mrs r0, psp\n mov r1, lr\n push {r1, lr}\n bl confined_gate\n pop {r1, lr}\n cbz r0, 1f\n bx r0\n 1: b rtx_svc");
}
#define SWITCHES(handler) __asm volatile("tst lr, #4\n beq " handler "\n mrs r0, psp\n mov r1, lr\n bl confined_before_switch\n mov lr, r0\n b " handler)
void PendSV_Handler(void);
__attribute__((naked)) void PendSV_Handler(void) { SWITCHES("rtx_pendsv"); }
void SysTick_Handler(void);
__attribute__((naked)) void SysTick_Handler(void) { SWITCHES("rtx_systick"); }

bool os_task_create_confined(os_task_t **handle, void (*run)(void *), void *arg, const char *name, uint32_t stack, uint32_t priority,
                             const os_memory_t memory[OS_MAX_MEMORY]) {
    *handle = NULL;
    task_t *t = os_calloc(1, sizeof *t);
    if (t && confined_prepare(&t->c, stack, memory)) {
        osThreadAttr_t attr = {.name = name, .attr_bits = osThreadUnprivileged, .cb_mem = &t->thread, .cb_size = sizeof t->thread,
                               .stack_mem = t->c.memory, .stack_size = KERNEL_STACK + t->c.stack_size};
        if (os_cmsis_create(handle, run, arg, &attr, priority, &t->c)) return true;
        os_area_free(t->c.memory);
    }
    os_free(t);
    return false;
}
bool os_task_kill(os_task_t *task) {
    int32_t lock = osKernelLock();
    bool outside = task->finished || !task->confined->inside;
    if (outside && !task->finished) {
        task->finished = true;
        osThreadSuspend(task->id);
    }
    osKernelRestoreLock(lock);
    return outside;
}
#endif
