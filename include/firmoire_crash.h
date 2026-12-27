/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* What is known about the last crash: all registers, the cause, and the top of the stack. The code is in port/common/report.c.
 * It is printed as lines that begin with "crash:", from which tools/crash.py finds the lines in the source. It is also kept over a reset, so that
 * firmware can look at crash_last() later, and send it somewhere if nobody has read the serial port.
 * The stack may contain secrets, such as keys of a TLS connection. -DCRASH_STACK_WORDS=0 leaves it out. */
#ifndef FIRMOIRE_CRASH_H
#define FIRMOIRE_CRASH_H
#include <stdbool.h>
#include <stdint.h>
#ifndef CRASH_STACK_WORDS
#define CRASH_STACK_WORDS 48u
#endif
#ifdef __riscv
enum { CRASH_PC, CRASH_LR, CRASH_SP, CRASH_REGISTERS = 32 };           /* pc, then x1 to x31 */
#else
enum { CRASH_SP = 13, CRASH_LR, CRASH_PC, CRASH_PSR, CRASH_REGISTERS }; /* r0 to r15, xpsr */
#endif

typedef struct {
    uint32_t magic, check;
    const void *task;           /* the os_task_t of a protected task that was stopped, otherwise NULL. Only means something until the reset */
    uint32_t known;             /* bit n: reg[n] is known */
    uint32_t reg[CRASH_REGISTERS];
    uint32_t cause, address;    /* CFSR and what MMFAR or BFAR says; on RISC-V, mcause and mtval */
    uint32_t stack_at, words;   /* what follows was there. After a stack overflow: the end that it has reached */
    uint32_t stack[CRASH_STACK_WORDS + 1];
} crash_t;

/* The last crash since power-on, or NULL. Hangs and errors that the firmware finds itself are not crashes. */
const crash_t *crash_last(void);
void crash_forget(void);
void crash_print(void);

/* For ports and for osal/: begin, fill in what is known, end. end copies the stack from stack_at up to limit. */
crash_t *crash_begin(const void *task);
void crash_know(crash_t *c, uint32_t reg, uint32_t value);
void crash_end(crash_t *c, uint32_t stack_at, uint32_t limit);
#ifndef __riscv
/* frame: what the processor has stored, or NULL. saved: r4 to r11, or NULL. exc: EXC_RETURN */
void crash_know_arm(crash_t *c, const uint32_t *frame, const uint32_t *saved, uint32_t exc);
#endif
#endif
