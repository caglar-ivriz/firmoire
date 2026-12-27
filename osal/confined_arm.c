/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Confined tasks on ARMv7-M and ARMv8-M (Cortex-M33) with an MPU of 8 regions. Added to the RTOS are: a hook when tasks are switched, which sets the MPU
 * and takes or gives privileges; a gate into the firmware (SVC); and the faults of confined tasks.
 * The RTOS stores registers below the stack pointer with privileges; if the stack is nearly full, they get into the kernel stack and do no harm. */
#if defined OS_PROTECTS && !defined __riscv
#include <string.h>
#include "confined.h"

#define REG(a) (*(volatile uint32_t *)(a))
#define ICSR      REG(0xE000ED04)
#define SHCSR     REG(0xE000ED24)
#define CFSR      REG(0xE000ED28)
#define HFSR      REG(0xE000ED2C)
#define MMFAR     REG(0xE000ED34)
#define MPU_TYPE  REG(0xE000ED90)
#define MPU_CTRL  REG(0xE000ED94)
#define MPU_RNR   REG(0xE000ED98)
#define MPU_RBAR  REG(0xE000ED9C)
#define MPU_RASR  REG(0xE000EDA0)
#define FPCCR     REG(0xE000EF34)
#define FIRST_REGION 3u /* 0 to 2 are for the board: external memories */
#define REGIONS      CONFINED_REGIONS /* from there */
#define ENABLE    1u
#if __ARM_ARCH >= 8 /* MPU_RASR is MPU_RLAR there: where the region ends. No address may be in two regions */
#define MPU_MAIR0 REG(0xE000EDC0)
#define RAM       (1u << 1 | 1u)      /* RBAR: everybody may write, no code */
#define FLASH     (3u << 1)           /* everybody may only read. See confined_switched_in() */
#define ATTRIBUTES 0xAAFFu            /* 0: RAM, 1: flash. Cached, if there is a cache */
#define NON_SECURE(exc) (!((exc) & 0x40u))
#define FULL      (1u << 20)          /* CFSR.STKOF */
#else
#define NO_CODE   (1u << 28)
#define USER_RW   (3u << 24)
#define USER_RO   (2u << 24) /* the firmware may write: it programs the flash */
#define RAM       (1u << 19 | 3u << 16) /* cached as without a region */
#define FLASH     (2u << 16)
#define NON_SECURE(exc) false
#define FULL      0u
#endif
#define BASIC     0x10u    /* in EXC_RETURN: a frame without FPU registers */

/* --- switching --- */
static void set_privileges(bool on) { /* takes effect with the return from the exception */
    uint32_t control;
    __asm volatile("mrs %0, control" : "=r"(control));
    __asm volatile("msr control, %0\n isb" :: "r"(on ? control & ~1u : control | 1u) : "memory");
}
void confined_switched_in(confined_t *t) {
    confined_current = t;
#if __ARM_ARCH >= 8 /* "the firmware may write, tasks may read" does not exist. So the flash is only a region for tasks: others program it */
    for (uint32_t i = 0; i < REGIONS; i++) MPU_RNR = FIRST_REGION + i, MPU_RASR = 0;
    if (t) MPU_RNR = FIRST_REGION, MPU_RASR = (FLASH_REGION_ADDR + FLASH_REGION_SIZE - 32) | 1u << 1 | ENABLE;
#endif
    if (t) {
        for (uint32_t i = 0; i < REGIONS - 1; i++) {
            MPU_RNR = FIRST_REGION + 1 + i;
            MPU_RASR = 0; /* or the new address had the old size for a moment, and could cover this code */
            MPU_RBAR = t->region[i][0];
            MPU_RASR = t->region[i][1];
        }
        __asm volatile("dsb");
    }
    set_privileges(!t || t->inside);
}
static void set_psp(void *p) { __asm volatile("msr psp, %0" :: "r"(p)); }
/* The task goes on with privileges, on its kernel stack. Returns the new EXC_RETURN. */
static uint32_t enter(confined_t *t, const void *code, const void *back, const uint32_t args[6]) {
    uint32_t *f = (uint32_t *)t->stack - 10; /* registers of the exception, then two arguments on the stack */
    memcpy(f, args, 16);
    f[4] = 0, f[5] = (uint32_t)back | 1, f[6] = (uint32_t)code & ~1u, f[7] = 1u << 24;
    f[8] = args[4], f[9] = args[5];
    t->inside = true;
    set_privileges(true);
    confined_privileges(t, true);
    set_psp(f);
    return 0xFFFFFFFD; /* a task, its own stack pointer, no FPU registers; ARMv8-M: in the secure state */
}
static const uint32_t nothing[6];
static uint32_t give_up(confined_t *t, const char *why, uint32_t pc, uint32_t lr) {
#ifdef __ARM_FP
    FPCCR &= ~1u; /* its FPU registers need not be saved any more */
#endif
    os_task_faulted(t->task, why, pc, lr);
    return enter(t, os_task_finish, os_task_finish, nothing);
}
/* For include/firmoire_crash.h. frame: NULL if it is not on the stack */
static void record(const confined_t *t, const uint32_t *frame, uint32_t exc, const uint32_t *saved, uint32_t cause, uint32_t address) {
    crash_t *c = crash_begin(t->task);
    c->cause = cause, c->address = address;
    crash_know_arm(c, frame, saved, exc);
    crash_end(c, frame ? c->reg[CRASH_SP] : (uint32_t)t->stack, (uint32_t)t->stack + t->stack_size);
}
static uint32_t overflow(confined_t *t) { /* noticed without a fault */
    record(t, NULL, 0, NULL, 1u << 4, 0);
    return give_up(t, "stack overflow", 0, 0);
}
/* Whatever the task did to its stack pointer: nothing is read or written there with privileges before this. */
static bool on_stack(const confined_t *t, const uint32_t *frame, uint32_t exc) {
    uint32_t at = (uint32_t)frame - (uint32_t)t->stack, size = exc & BASIC ? 32 : 104;
    return at < t->stack_size && t->stack_size - at >= size;
}

/* --- the gate --- */
__attribute__((naked)) static void leave(void) { __asm volatile("svc 1\n b ."); } /* r0: the result */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter" /* the assembler code uses them */
__attribute__((naked)) uintptr_t os_call(uint32_t what, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uintptr_t e) {
    /* dsb: a Cortex-M7 reports a forbidden write late. It shall not be inside the firmware then */
    __asm volatile("push {r4, lr}\n ldr r12, [sp, #8]\n ldr lr, [sp, #12]\n dsb\n svc 1\n pop {r4, pc}");
}
#pragma GCC diagnostic pop
uint32_t confined_gate(uint32_t *frame, uint32_t exc) {
    confined_t *t = confined_current;
    if (!t) return 0;
    if (!t->inside) {
        if (!on_stack(t, frame, exc)) return overflow(t);
        t->frame = frame, t->exc = exc;
#ifdef __ARM_FP
        if (!(exc & BASIC)) __asm volatile("vstmia %0, {s16-s31}" :: "r"(t->fpu) : "memory"); /* first, the processor stores the others in the frame */
#endif
        uint32_t args[6] = {frame[0], frame[1], frame[2], frame[3], frame[4], frame[5]};
        return enter(t, os_called, leave, args);
    }
    /* It is inside the firmware now, so these are trusted. SVC 1 is ours, and others are calls of the RTOS */
    if ((((const uint16_t *)frame[6])[-1] & 255) != 1) return 0;
    uint32_t result = frame[0];
#ifdef __ARM_FP
    FPCCR &= ~1u; /* what the firmware had in the FPU is not needed */
    if (!(t->exc & BASIC)) __asm volatile("vldmia %0, {s16-s31}" :: "r"(t->fpu));
#endif
    t->frame[0] = result;
    t->inside = false;
    set_privileges(false);
    confined_privileges(t, false);
    set_psp(t->frame);
    return t->exc;
}
/* The RTOS stores r4 to r11 below the stack pointer, with privileges. So look at that first. */
uint32_t confined_before_switch(uint32_t *frame, uint32_t exc) {
    confined_t *t = confined_current;
    return !t || t->inside || on_stack(t, frame, exc) ? exc : overflow(t);
}

/* --- faults --- from port/common/startup.c. Returns EXC_RETURN, or 0: it is not a confined task that has failed */
uint32_t os_fault(const uint32_t *frame, uint32_t exc, const uint32_t *saved);
uint32_t os_fault(const uint32_t *frame, uint32_t exc, const uint32_t *saved) { /* saved: r4 to r11 */
    confined_t *t = confined_current;
    uint32_t cause = CFSR, exception = ICSR & 511, address = cause >> 7 & 1 ? MMFAR : REG(0xE000ED38);
    if (!t || t->inside || !(exc & 8) || exception < 3 || exception > 7) return 0;
    if (NON_SECURE(exc)) { /* it has left the secure state (BXNS). There is nothing, but it has got away from its stack pointer */
        REG(0xE000EDE4) = REG(0xE000EDE4), CFSR = cause, HFSR = HFSR;
        record(t, NULL, 0, NULL, 0, 0);
        return give_up(t, "FAULT", 0, 0);
    }
    if (!(exc & 4)) return 0;
    CFSR = cause, HFSR = HFSR; /* writing ones clears them */
    bool full = cause & (1u << 4 | 1u << 5 | 1u << 12 | 1u << 13 | FULL) || !on_stack(t, frame, exc) || /* the registers could not be stored */
                (cause & 1u << 7 && address - (uint32_t)t->memory < KERNEL_STACK);              /* or a push went too far */
    record(t, full ? NULL : frame, exc, saved, cause, address);
    return full ? give_up(t, "stack overflow", 0, 0) : give_up(t, "FAULT", frame[6], frame[5]);
}

/* --- regions --- */
__attribute__((unused)) static uint32_t log2_of(uint32_t size) { return 31 - (uint32_t)__builtin_clz(size); }
void confined_set_region(confined_t *t, uint32_t i, uint32_t start, uint32_t size) {
#if __ARM_ARCH >= 8
    t->region[i][0] = start | RAM;
    t->region[i][1] = size ? (start + size - 32) | ENABLE : 0;
#else
    t->region[i][0] = start | 1u << 4 | (FIRST_REGION + 1 + i);
    t->region[i][1] = size ? NO_CODE | USER_RW | RAM | (log2_of(size) - 1) << 1 | ENABLE : 0;
#endif
}
bool confined_unit_ready(void) { /* once */
    static bool done;
    if (done) return true;
    if ((MPU_TYPE >> 8 & 255) < FIRST_REGION + REGIONS) return false;
    __asm volatile("dmb");
#if __ARM_ARCH >= 8
    MPU_MAIR0 = ATTRIBUTES;
    for (uint32_t i = 0; i < REGIONS; i++) MPU_RNR = FIRST_REGION + i, MPU_RASR = 0;
    MPU_RNR = FIRST_REGION, MPU_RBAR = FLASH_REGION_ADDR | FLASH;
#else
    MPU_RBAR = FLASH_REGION_ADDR | 1u << 4 | FIRST_REGION;
    MPU_RASR = USER_RO | FLASH | (log2_of(FLASH_REGION_SIZE) - 1) << 1 | ENABLE;
    for (uint32_t i = 1; i < REGIONS; i++) MPU_RBAR = 1u << 4 | (FIRST_REGION + i), MPU_RASR = 0;
#endif
    MPU_CTRL = 1u << 2 | ENABLE; /* with privileges, everything else is as without MPU */
    SHCSR |= 7u << 16 | (__ARM_ARCH >= 8 ? 1u << 19 : 0); /* each kind of fault for itself: a hard fault would lose the cause */
    __asm volatile("dsb\n isb");
    return done = true;
}
#endif
