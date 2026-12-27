/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* What the FreeRTOS port for RISC-V expects from the firmware. Its own trap handler takes over when the scheduler starts, because before that there is
 * no task on whose stack it could store registers: traceSTARTING_SCHEDULER in FreeRTOSConfig.h. */
#include "FreeRTOS.h"
#include "task.h"

void freertos_risc_v_trap_handler(void);
void freertos_take_traps(void);
#ifdef OS_PROTECTS
#include "../../osal/confined.h" /* its handler is in between */
void freertos_take_traps(void) { __asm volatile("csrw mscratch, zero\n csrw mtvec, %0" :: "r"(confined_traps)); }
#else
void freertos_take_traps(void) { __asm volatile("csrw mtvec, %0" :: "r"(freertos_risc_v_trap_handler)); }
#endif

void freertos_risc_v_application_interrupt_handler(void);
void freertos_risc_v_application_interrupt_handler(void) { board_interrupt(); }
void freertos_risc_v_application_exception_handler(void);
void freertos_risc_v_application_exception_handler(void) {
    const uint32_t *saved = *(uint32_t *const *)xTaskGetCurrentTaskHandle(); /* its first field is the stack pointer: mepc, mstatus, ra ... */
    uint32_t pc, gp, tp, sp = (uint32_t)saved + 31 * 4;
    crash_t *c = crash_begin(NULL);
    __asm volatile("csrr %0, mepc\n csrr %1, mcause\n csrr %2, mtval\n mv %3, gp\n mv %4, tp" : "=r"(pc), "=r"(c->cause), "=r"(c->address), "=r"(gp), "=r"(tp));
    crash_know(c, CRASH_PC, pc);
    crash_know(c, CRASH_LR, saved[2]);
    crash_know(c, CRASH_SP, sp);
    crash_know(c, 3, gp);
    crash_know(c, 4, tp);
    for (uint32_t i = 5; i < 32; i++) crash_know(c, i, saved[i - 2]);
    extern uint32_t _estack;
    crash_end(c, sp, (uint32_t)&_estack);
    fault_report(true);
}
