/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Confined tasks on RISC-V: they run in user mode, and the PMP (physical memory protection) decides what they reach. The firmware runs in machine mode,
 * which the PMP does not limit. It needs 5 PMP entries, each a power of two in size (NAPOT).
 *
 * Every trap of such a task first gets here, and all of its registers go onto its kernel stack. Nothing is ever stored where its own stack pointer
 * leads. From then on this is an ordinary task of the RTOS in machine mode, which can call the firmware, or be interrupted. So the RTOS needs no
 * changes, and its trap handler never sees user mode.
 * mscratch: while a confined task runs in user mode, the top of its kernel stack; otherwise 0. */
#if defined OS_PROTECTS && defined __riscv
#include <string.h>
#include "confined.h"

enum { PC, RA, SP, GP, A0 = 10, FRAME = 32 }; /* registers in a frame: x1 to x31, and mepc in the place of x0 */
enum { FETCH_FAULT = 1, LOAD_FAULT = 5, STORE_FAULT = 7, CALL = 8 }; /* mcause */
#define CSR_READ(name) ({ uint32_t v_; __asm volatile("csrr %0, " name : "=r"(v_)); v_; })
#define CSR_WRITE(name, v) __asm volatile("csrw " name ", %0" :: "r"(v) : "memory")
#define NAPOT 0x18u
#define READ  1u
#define WRITE 2u
#define EXECUTE 4u
static uint32_t napot(uint32_t start, uint32_t size) { return start >> 2 | (size / 8 - 1); }

static void interrupts(bool on) {
    if (on) __asm volatile("csrsi mstatus, 8" ::: "memory");
    else __asm volatile("csrci mstatus, 8" ::: "memory");
}
/* Entry 0: the flash. 1 to 4: the task */
static void protect(const confined_t *t) {
    static const confined_t *last;
    static uint32_t made;
    if (last == t && made == t->number) return;
    last = t, made = t->number;
    CSR_WRITE("pmpaddr1", t->region[0][0]);
    CSR_WRITE("pmpaddr2", t->region[1][0]);
    CSR_WRITE("pmpaddr3", t->region[2][0]);
    CSR_WRITE("pmpaddr4", t->region[3][0]);
    CSR_WRITE("pmpcfg0", (NAPOT | READ | EXECUTE) | t->region[0][1] << 8 | t->region[1][1] << 16 | t->region[2][1] << 24);
    __asm volatile("csrc pmpcfg1, %0\n csrs pmpcfg1, %1" :: "r"(0xFF), "r"(t->region[3][1]) : "memory");
}
_Static_assert(CONFINED_REGIONS == 5, "protect() sets 5 entries");

void confined_traps(void);
_Noreturn void confined_go(const uint32_t *frame, void *kernel_stack);
__attribute__((used)) static void confined_trap(uint32_t *r, uint32_t cause, uint32_t address) { /* interrupts are off, before and after */
    confined_t *t = confined_current;
    if (cause >> 31) {
        interrupts(true); /* now the RTOS gets it, and perhaps lets other tasks run */
        __asm volatile("nop");
        interrupts(false);
    } else if (cause == CALL) {
        r[PC] += 4;
        t->inside = true;
        interrupts(true);
        uint32_t result = os_called(r[A0], r[A0 + 1], r[A0 + 2], r[A0 + 3], r[A0 + 4], r[A0 + 5]);
        interrupts(false);
        t->inside = false;
        r[A0] = result;
    } else {
        /* Its stack is full if it has left it downwards. The first access may be far below. */
        bool full = r[SP] - (uint32_t)t->stack > t->stack_size ||
                    ((cause == LOAD_FAULT || cause == STORE_FAULT) && address - (uint32_t)t->memory < KERNEL_STACK);
        crash_t *c = crash_begin(t->task);
        c->cause = cause, c->address = address;
        for (uint32_t i = 0; i < FRAME; i++) crash_know(c, i, r[i]);
        bool there = r[SP] - (uint32_t)t->stack < t->stack_size;
        crash_end(c, there ? r[SP] : (uint32_t)t->stack, (uint32_t)t->stack + t->stack_size);
        t->inside = true;
        os_task_faulted(t->task, full ? "stack overflow" : "FAULT", r[PC], r[RA]);
        interrupts(true);
        os_task_finish();
    }
    protect(t); /* others may have run */
}
/* The global pointer must be ours in the firmware, which finds variables with it. The task may have put anything there. */
#define OUR_GP ".option push\n .option norelax\n la gp, __global_pointer$\n .option pop\n"
__attribute__((naked, aligned(4))) void confined_traps(void) {
    __asm volatile(
        "csrrw sp, mscratch, sp\n bnez sp, 1f\n"
        "csrrw sp, mscratch, sp\n j freertos_risc_v_trap_handler\n" /* it came from machine mode */
        "1: addi sp, sp, -128\n"
        "sw x1, 4(sp)\n sw x3, 12(sp)\n sw x4, 16(sp)\n sw x5, 20(sp)\n sw x6, 24(sp)\n sw x7, 28(sp)\n sw x8, 32(sp)\n sw x9, 36(sp)\n"
        "sw x10, 40(sp)\n sw x11, 44(sp)\n sw x12, 48(sp)\n sw x13, 52(sp)\n sw x14, 56(sp)\n sw x15, 60(sp)\n sw x16, 64(sp)\n sw x17, 68(sp)\n"
        "sw x18, 72(sp)\n sw x19, 76(sp)\n sw x20, 80(sp)\n sw x21, 84(sp)\n sw x22, 88(sp)\n sw x23, 92(sp)\n sw x24, 96(sp)\n sw x25, 100(sp)\n"
        "sw x26, 104(sp)\n sw x27, 108(sp)\n sw x28, 112(sp)\n sw x29, 116(sp)\n sw x30, 120(sp)\n sw x31, 124(sp)\n"
        "csrrw t0, mscratch, zero\n sw t0, 8(sp)\n csrr t0, mepc\n sw t0, 0(sp)\n" OUR_GP
        "mv a0, sp\n csrr a1, mcause\n csrr a2, mtval\n call confined_trap\n"
        "mv a0, sp\n addi a1, sp, 128\n j confined_go");
}
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter" /* the assembler code uses them */
/* To user mode, with these registers. Interrupts are off. */
__attribute__((naked)) _Noreturn void confined_go(const uint32_t *frame, void *kernel_stack) {
    __asm volatile(
        "csrw mscratch, a1\n"
        "li t0, 0x1800\n csrc mstatus, t0\n li t0, 0x80\n csrs mstatus, t0\n" /* back to user mode, and then with interrupts */
        "lw t0, 0(a0)\n csrw mepc, t0\n"
        "lw x1, 4(a0)\n lw x2, 8(a0)\n lw x3, 12(a0)\n lw x4, 16(a0)\n lw x5, 20(a0)\n lw x6, 24(a0)\n lw x7, 28(a0)\n lw x8, 32(a0)\n lw x9, 36(a0)\n"
        "lw x11, 44(a0)\n lw x12, 48(a0)\n lw x13, 52(a0)\n lw x14, 56(a0)\n lw x15, 60(a0)\n lw x16, 64(a0)\n lw x17, 68(a0)\n"
        "lw x18, 72(a0)\n lw x19, 76(a0)\n lw x20, 80(a0)\n lw x21, 84(a0)\n lw x22, 88(a0)\n lw x23, 92(a0)\n lw x24, 96(a0)\n lw x25, 100(a0)\n"
        "lw x26, 104(a0)\n lw x27, 108(a0)\n lw x28, 112(a0)\n lw x29, 116(a0)\n lw x30, 120(a0)\n lw x31, 124(a0)\n"
        "lw x10, 40(a0)\n mret");
}
__attribute__((naked)) uintptr_t os_call(uint32_t what, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uintptr_t e) {
    __asm volatile("ecall\n ret"); /* the arguments are in a0 to a5, and the result comes in a0 */
}
#pragma GCC diagnostic pop
void confined_begin(void *task) {
    confined_t *t = task;
    uint32_t frame[FRAME] = {0};
    interrupts(false);
    __asm volatile("mv %0, gp" : "=r"(frame[GP])); /* for our own functions that it calls, such as os_pool_calloc() */
    frame[PC] = (uint32_t)t->run, frame[A0] = (uint32_t)t->arg, frame[SP] = (uint32_t)t->stack + t->stack_size;
    protect(t);
    confined_go(frame, t->stack);
}
void confined_switched_in(confined_t *t) { confined_current = t; }

/* --- regions --- */
void confined_set_region(confined_t *t, uint32_t i, uint32_t start, uint32_t size) {
    static uint32_t number;
    if (!i) t->number = ++number; /* protect() must notice a new task in the memory of an old one */
    t->region[i][0] = size ? napot(start, size) : 0;
    t->region[i][1] = size ? NAPOT | READ | WRITE : 0;
}
#define WORKS(address, config, shift) ({ \
    CSR_WRITE(address, 0x3FFFFFF8u); /* regions of 32 bytes: these bits can be set */ \
    __asm volatile("csrs " config ", %0" :: "r"((NAPOT | READ) << (shift))); \
    bool ok_ = CSR_READ(address) >> 3 == 0x3FFFFFF8u >> 3 && (CSR_READ(config) >> (shift) & 255) == (NAPOT | READ); \
    __asm volatile("csrc " config ", %0" :: "r"(255u << (shift))); \
    ok_; })
bool confined_unit_ready(void) { /* once. A chip without PMP reports an illegal instruction here */
    static bool done;
    if (done) return true;
    CSR_WRITE("pmpcfg0", 0);
    __asm volatile("csrc pmpcfg1, %0" :: "r"(255));
    if (!WORKS("pmpaddr0", "pmpcfg0", 0) || !WORKS("pmpaddr1", "pmpcfg0", 8) || !WORKS("pmpaddr2", "pmpcfg0", 16) || !WORKS("pmpaddr3", "pmpcfg0", 24) ||
        !WORKS("pmpaddr4", "pmpcfg1", 0)) return false; /* locked by the boot code, too few entries, or larger units */
    CSR_WRITE("pmpaddr0", napot(FLASH_REGION_ADDR, FLASH_REGION_SIZE)); /* protect() switches it on */
    return done = true;
}
#endif
