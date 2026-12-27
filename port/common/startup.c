/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Port code shared by all boards without an operating system of their own: heap, faults, startup. */
#include "board.h"

extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss, _ram_start, _estack;
int main(void);

/* Heap for newlib malloc. */
void *_sbrk(ptrdiff_t n);
void *_sbrk(ptrdiff_t n) {
    extern char _heap_start, _heap_end;
    static char *brk = &_heap_start;
    if (n > &_heap_end - brk || n < &_heap_start - brk) return (void *)-1;
    char *old = brk;
    brk += n;
    return old;
}

#ifndef __riscv
/* An RTOS may deal with it, if only one task has failed. Returns EXC_RETURN, or 0. */
uint32_t os_fault(const uint32_t *frame, uint32_t exc, const uint32_t *saved) __attribute__((weak));
__attribute__((used)) static uint32_t report_fault(const uint32_t *frame, uint32_t exc, const uint32_t *saved) { /* saved: r4 to r11 */
    uint32_t sp = (uint32_t)frame, back = os_fault ? os_fault(frame, exc, saved) : 0;
    if (back) return back;
    bool readable = sp >= (uint32_t)&_ram_start && sp <= (uint32_t)&_estack - 32;
    crash_t *c = crash_begin(NULL);
    c->cause = *(volatile uint32_t *)0xE000ED28;
    c->address = *(volatile uint32_t *)(c->cause >> 7 & 1 ? 0xE000ED34 : 0xE000ED38);
    crash_know_arm(c, readable ? frame : NULL, saved, exc);
    if (!readable) crash_know(c, CRASH_SP, sp);
    crash_end(c, c->reg[CRASH_SP], readable ? (uint32_t)&_estack : 0);
    fault_report(true);
}
__attribute__((naked)) static void fault_handler(void) {
    __asm volatile("tst lr, #4\n ite eq\n mrseq r0, msp\n mrsne r0, psp\n mov r1, lr\n push {r4-r11}\n mov r2, sp\n bl report_fault\n add sp, #32\n bx r0");
}
#endif
void reset_handler(void);
#ifdef __riscv
__attribute__((used))
#endif
void reset_handler(void) {
    board_early_init();
    for (uint32_t *s = &_sidata, *d = &_sdata; d < &_edata;) *d++ = *s++;
    for (uint32_t *d = &_sbss; d < &_ebss;) *d++ = 0;
    main();
    board_exit(false);
}
#ifdef __riscv
/* RISC-V, machine mode only. A trap gets a stack of its own, so that a task with a bad stack pointer can still be reported. mscratch: its top, or 0 during
 * a trap. FreeRTOS replaces trap_entry when it starts: port/common/freertos_riscv.c */
void trap_entry(void);
__attribute__((used, aligned(16))) static uint8_t trap_stack[2048];
__attribute__((naked, section(".vectors"), used)) void _start(void);
void _start(void) {
    __asm volatile(".option push\n .option norelax\n la gp, __global_pointer$\n .option pop\n la sp, _estack\n la t0, trap_entry\n csrw mtvec, t0\n"
                   "la t0, trap_stack + %0\n csrw mscratch, t0\n tail reset_handler" :: "i"(sizeof trap_stack));
}
#define MTIME        ((volatile uint32_t *)MTIME_ADDR)
#define MTIMECMP     ((volatile uint32_t *)MTIMECMP_ADDR)
static uint64_t next_tick;
static uint32_t tick_cycles;
static uint64_t time_now(void) {
    uint32_t high, low;
    do high = MTIME[1], low = MTIME[0]; while (high != MTIME[1]);
    return (uint64_t)high << 32 | low;
}
static void set_timer(uint64_t when) {
    MTIMECMP[1] = UINT32_MAX; /* no interrupt in between */
    MTIMECMP[0] = (uint32_t)when;
    MTIMECMP[1] = (uint32_t)(when >> 32);
}
void board_tick_start(uint32_t hz) {
    tick_cycles = CPU_HZ / hz;
    set_timer(next_tick = time_now() + tick_cycles);
    __asm volatile("csrs mie, %0\n csrsi mstatus, 8" :: "r"(1u << 7));
}
uint32_t board_tick_left(void) {
    uint64_t when = (uint64_t)MTIMECMP[1] << 32 | MTIMECMP[0], now = time_now();
    return when > now ? (uint32_t)(when - now) : 0;
}
__attribute__((weak)) void SysTick_Handler(void) {}
__attribute__((used)) static uint32_t nested; /* not 0: a trap has happened inside a trap */
/* saved: x1 to x31, from saved[1] on */
__attribute__((used)) static void trap(uint32_t cause, const uint32_t *saved, uint32_t inside) {
    if (cause >> 31 && !inside) {
        if ((cause & 0xFF) == 7) {
            do next_tick += tick_cycles; while (next_tick <= time_now()); /* ticks that were missed are lost, as on a Cortex-M */
            set_timer(next_tick);
            SysTick_Handler();
        } else board_interrupt();
        return;
    }
    uint32_t pc, address;
    __asm volatile("csrr %0, mepc\n csrr %1, mtval" : "=r"(pc), "=r"(address));
    crash_t *c = crash_begin(NULL);
    c->cause = cause, c->address = address;
    crash_know(c, CRASH_PC, pc);
    for (uint32_t i = 1; i < 32; i++) crash_know(c, i, saved[i]);
    bool good = saved[CRASH_SP] >= (uint32_t)&_ram_start && saved[CRASH_SP] < (uint32_t)&_estack;
    crash_end(c, saved[CRASH_SP], good ? (uint32_t)&_estack : 0);
    fault_report(!inside);
}
/* The code that crashed may have lost the global pointer, with which the compiler finds variables. So this loads it again. */
__attribute__((naked, aligned(4))) void trap_entry(void) {
    __asm volatile(
        "csrrw sp, mscratch, sp\n beqz sp, 2f\n 1: addi sp, sp, -128\n"
        "sw x1, 4(sp)\n sw x5, 20(sp)\n sw x6, 24(sp)\n sw x7, 28(sp)\n sw x10, 40(sp)\n sw x11, 44(sp)\n sw x12, 48(sp)\n sw x13, 52(sp)\n"
        "sw x14, 56(sp)\n sw x15, 60(sp)\n sw x16, 64(sp)\n sw x17, 68(sp)\n sw x28, 112(sp)\n sw x29, 116(sp)\n sw x30, 120(sp)\n sw x31, 124(sp)\n"
        "sw x3, 12(sp)\n sw x4, 16(sp)\n sw x8, 32(sp)\n sw x9, 36(sp)\n sw x18, 72(sp)\n sw x19, 76(sp)\n sw x20, 80(sp)\n sw x21, 84(sp)\n"
        "sw x22, 88(sp)\n sw x23, 92(sp)\n sw x24, 96(sp)\n sw x25, 100(sp)\n sw x26, 104(sp)\n sw x27, 108(sp)\n"
        "csrrw t0, mscratch, zero\n sw t0, 8(sp)\n"
        ".option push\n .option norelax\n la gp, __global_pointer$\n .option pop\n"
        "csrr a0, mcause\n mv a1, sp\n la a2, nested\n lw a2, 0(a2)\n call trap\n"
        "addi t0, sp, 128\n csrw mscratch, t0\n"
        "lw x1, 4(sp)\n lw x5, 20(sp)\n lw x6, 24(sp)\n lw x7, 28(sp)\n lw x10, 40(sp)\n lw x11, 44(sp)\n lw x12, 48(sp)\n lw x13, 52(sp)\n"
        "lw x14, 56(sp)\n lw x15, 60(sp)\n lw x16, 64(sp)\n lw x17, 68(sp)\n lw x28, 112(sp)\n lw x29, 116(sp)\n lw x30, 120(sp)\n lw x31, 124(sp)\n"
        "lw x3, 12(sp)\n lw sp, 8(sp)\n mret\n"
        ".option push\n .option norelax\n 2: la sp, nested\n sw sp, 0(sp)\n la sp, trap_stack + %0\n .option pop\n j 1b" /* during a trap: does not return */
        :: "i"(sizeof trap_stack));
}
#else
/* Firmware may define these; otherwise they count as faults. */
#define WEAK_HANDLER(n) void n(void) __attribute__((weak, alias("fault_handler")))
WEAK_HANDLER(SVC_Handler);
WEAK_HANDLER(PendSV_Handler);
WEAK_HANDLER(SysTick_Handler);
WEAK_HANDLER(UART0_Handler); /* defined by the port, if it uses it: UART0_IRQ in board.h */
#ifndef UART0_IRQ
#define UART0_IRQ 0
#endif

__attribute__((section(".vectors"), used))
static void (*const vectors[17 + UART0_IRQ])(void) = {
    (void (*)(void))&_estack, reset_handler,
    fault_handler, fault_handler, fault_handler, fault_handler, fault_handler, fault_handler, /* the last one: SecureFault of ARMv8-M */
    [11] = SVC_Handler, [14] = PendSV_Handler, [15] = SysTick_Handler, [16 + UART0_IRQ] = UART0_Handler,
};
#endif
