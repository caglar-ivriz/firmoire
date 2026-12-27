/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Between osal/confined.c, the file for the processor (confined_arm.c, confined_riscv.c), and the one for the RTOS (freertos_confined.c, rtx_confined.c). */
#ifndef OSAL_CONFINED_H
#define OSAL_CONFINED_H
#include "board.h"
#include "osal.h"
#define CONFINED_REGIONS 5u    /* flash, stack, and the memory of the task */
#ifdef __riscv
#define KERNEL_STACK     1280u /* with two times all registers: of the task, and what the RTOS stores in a switch */
#else
#define KERNEL_STACK     1152u /* the last 128 bytes: what a switch and an interrupt take */
#endif

typedef struct confined {
    os_task_t *task;                 /* the RTOS's file sets it */
    uint8_t *memory, *stack;         /* | kernel stack | stack |, in one piece */
    uint32_t stack_size;
    os_memory_t area[OS_MAX_MEMORY];
    uint32_t region[CONFINED_REGIONS - 1][2]; /* RBAR, RASR or RLAR; on RISC-V: address, configuration */
    volatile bool inside;            /* in os_called(), with privileges, on the kernel stack */
#ifdef __riscv
    void (*run)(void *);             /* the RTOS's file sets these two */
    void *arg;
    uint32_t number;                 /* unique */
#else
    uint32_t *frame, exc;            /* then: where it goes on */
#endif
#ifdef __ARM_FP
    uint32_t fpu[16]; /* s16 to s31 */
#endif
} confined_t;

/* Checks the wishes, and gets the memory: KERNEL_STACK + stack_size bytes, for the RTOS to use as one stack. False: impossible */
bool confined_prepare(confined_t *t, uint32_t stack, const os_memory_t memory[OS_MAX_MEMORY]);
void confined_switched_in(confined_t *t); /* on every switch to another task. NULL: not a confined one */
#ifdef __riscv
/* The RTOS only gets the kernel stack: t->memory, KERNEL_STACK bytes. There this runs, with t as argument, and the task begins */
void confined_begin(void *t);
void confined_traps(void); /* the trap handler. It passes on to the one of the RTOS what is not from a confined task */
#else
/* Before the RTOS stores registers on the stack of a task, in PendSV and the like. They return the EXC_RETURN to go on with. */
uint32_t confined_before_switch(uint32_t *frame, uint32_t exc);
uint32_t confined_gate(uint32_t *frame, uint32_t exc); /* SVC from a task. 0: it is for the RTOS */
#endif
uint32_t confined_stack_unused(const confined_t *t);

/* The file for the processor provides: */
extern confined_t *volatile confined_current; /* NULL: the running task is none of these. confined_switched_in() sets it */
bool confined_unit_ready(void);  /* false: this chip cannot do it */
void confined_set_region(confined_t *t, uint32_t i, uint32_t start, uint32_t size);

/* The RTOS's file provides: */
#ifdef OS_CMSIS_RTX
#define STACK_FILL 0xCC /* what the RTOS fills new stacks with */
#else
#define STACK_FILL 0xA5
#endif
confined_t *confined_of(os_task_t *task);
int32_t confined_lock(void); /* no other task runs until confined_unlock() */
void confined_unlock(int32_t before);
void confined_privileges(confined_t *t, bool on); /* called after a change, in case the RTOS keeps a record of that */

/* For the RTOS's os_free() and os_heap_free() */
bool os_area_free(void *p); /* false: not from there */
uint32_t os_area_unused(void);
#endif
