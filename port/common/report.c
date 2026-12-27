/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Printing and crash reports, for every port. */
#include "board.h"

#define REG(a) (*(volatile uint32_t *)(a))
#define putch board_putc

static void put_num(uint32_t v, uint32_t base) {
    char buf[10]; int n = 0;
    do { buf[n++] = "0123456789abcdef"[v % base]; v /= base; } while (v);
    while (n) putch(buf[--n]);
}
void kvprintf(const char *f, va_list ap) {
    for (; *f; f++) {
        if (*f != '%') { putch(*f); continue; }
        switch (*++f) {
        case 's': for (const char *s = va_arg(ap, const char *); *s; s++) putch(*s); break;
        case 'd': { int v = va_arg(ap, int);
                    if (v < 0) putch('-');
                    put_num(v < 0 ? 0u - (uint32_t)v : (uint32_t)v, 10); break; }
        case 'u': put_num(va_arg(ap, uint32_t), 10); break;
        case 'x': putch('0'); putch('x'); put_num(va_arg(ap, uint32_t), 16); break;
        case '%': putch('%'); break;
        default: return;
        }
    }
}
void kprintf(const char *f, ...) {
    va_list ap;
    va_start(ap, f);
    kvprintf(f, ap);
    va_end(ap);
}

/* From the loader, if it is linked. */
bool module_at(uint32_t address, uint32_t *id, uint32_t *version, uint32_t *offset) __attribute__((weak));
static bool print_module(const char *name, uint32_t address) {
    uint32_t id, version, offset;
    if (!module_at || !module_at(address & ~1u, &id, &version, &offset)) return false;
    kprintf("core: %s is in module %u v%u, offset %x\n", name, id, version, offset);
    if (board_fault_in_module) board_fault_in_module(id, version);
    return true;
}

/* --- the last crash: include/firmoire_crash.h --- */
#define CRASH_MAGIC 0x43524153u
static BOARD_KEPT crash_t crash;
static uint32_t crash_sum(void) { /* the RAM may contain anything after power-on */
    uint32_t sum = CRASH_MAGIC;
    for (const uint32_t *p = &crash.check + 1; p < (const uint32_t *)(&crash + 1); p++) sum = (sum << 5 | sum >> 27) ^ *p;
    return sum;
}
const crash_t *crash_last(void) { return crash.magic == CRASH_MAGIC && crash.check == crash_sum() ? &crash : NULL; }
void crash_forget(void) { crash.magic = 0; }
crash_t *crash_begin(const void *task) {
    for (uint32_t *p = (uint32_t *)&crash; p < (uint32_t *)(&crash + 1); p++) *p = 0;
    crash.task = task;
    return &crash;
}
void crash_know(crash_t *c, uint32_t reg, uint32_t value) { c->reg[reg] = value, c->known |= 1u << reg; }
void crash_end(crash_t *c, uint32_t at, uint32_t limit) {
    c->stack_at = at &= ~3u;
    const uint32_t most = CRASH_STACK_WORDS; /* may be 0 */
    for (; c->words < most && at < limit && limit - at >= 4; at += 4) c->stack[c->words++] = REG(at);
    c->magic = CRASH_MAGIC;
    c->check = crash_sum();
}
#ifdef __riscv
static const char *const names[CRASH_REGISTERS] = {"pc", "ra", "sp", "gp", "tp", "t0", "t1", "t2", "s0", "s1", "a0", "a1", "a2", "a3", "a4", "a5", "a6", "a7",
    "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6"};
static void print_cause(const crash_t *c) {
    static const char *const text[] = {"jump to an odd address", "runs code where there is none, at", "invalid or forbidden instruction", "breakpoint or __builtin_trap()",
        "unaligned read of", "forbidden read of", "unaligned write to", "forbidden write to"};
    bool known = c->cause < sizeof text / sizeof *text;
    kprintf("crash: %s", known ? text[c->cause] : "unknown cause");
    if (c->cause != 2 && c->cause != 3) kprintf(" %x", c->address);
    kprintf(" (mcause %u, mtval %x)\n", c->cause, c->address);
}
#else
static const char *const names[CRASH_REGISTERS] = {"r0", "r1", "r2", "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10", "r11", "r12", "sp", "lr", "pc", "xpsr"};
static void print_cause(const crash_t *c) {
    static const struct { uint8_t bit; const char *text; } causes[] = {
        {20, "stack overflow"}, {4, "stack overflow"}, {12, "stack overflow"}, {0, "runs code where it may not"}, {8, "runs code where there is none"},
        {1, "forbidden access"}, {9, "access to an address where nothing is"}, {10, "bad write, some instructions before pc"}, {16, "invalid instruction or __builtin_trap()"},
        {17, "jump to an even address, which is not Thumb code"}, {18, "invalid return from an exception"}, {19, "the FPU is not switched on"},
        {24, "unaligned access"}, {25, "division by zero"}};
    const char *why = "unknown cause";
    for (uint32_t i = 0; i < sizeof causes / sizeof *causes; i++)
        if (c->cause >> causes[i].bit & 1) { why = causes[i].text; break; }
    kprintf("crash: %s", why);
    if (c->cause & (1u << 7 | 1u << 15)) kprintf(", address %x", c->address);
    kprintf(" (cfsr %x)\n", c->cause);
}
void crash_know_arm(crash_t *c, const uint32_t *frame, const uint32_t *saved, uint32_t exc) {
    for (uint32_t i = 0; saved && i < 8; i++) crash_know(c, 4 + i, saved[i]);
    if (!frame) return;
    for (uint32_t i = 0; i < 4; i++) crash_know(c, i, frame[i]);
    crash_know(c, 12, frame[4]);
    crash_know(c, CRASH_LR, frame[5]);
    crash_know(c, CRASH_PC, frame[6]);
    crash_know(c, CRASH_PSR, frame[7]);
    crash_know(c, CRASH_SP, (uint32_t)frame + (exc & 0x10 ? 32 : 104) + (frame[7] >> 9 & 1) * 4);
}
#endif
/* Where a module is, once for each: tools/crash.py needs it to understand the numbers */
static void print_place(uint32_t address, uint32_t seen[4]) {
    uint32_t id, version, offset, i = 0;
    if (!module_at || !module_at(address & ~1u, &id, &version, &offset)) return;
    while (i < 4 && seen[i] && seen[i] != id) i++;
    if (i == 4 || seen[i] == id) return;
    seen[i] = id;
    kprintf("crash: module %u v%u is at %x\n", id, version, (address & ~1u) - offset);
}
void crash_print(void) {
    const crash_t *c = crash_last();
    uint32_t seen[4] = {0}, n = 0;
    if (!c) return;
    print_cause(c);
    for (uint32_t i = 0; i < CRASH_REGISTERS; i++) {
        if (!(c->known >> i & 1)) continue;
        kprintf("%s%s %x", n % 8 ? " " : n ? "\ncrash: " : "crash: ", names[i], c->reg[i]);
        n++;
    }
    if (n) kprintf("\n");
    for (uint32_t i = 0; i < c->words; i++) {
        if (i % 8 == 0) kprintf("%scrash: stack %x:", i ? "\n" : "", c->stack_at + 4 * i);
        kprintf(" %x", c->stack[i]);
    }
    if (c->words) kprintf("\n");
    if (c->known >> CRASH_PC & 1) print_place(c->reg[CRASH_PC], seen);
    if (c->known >> CRASH_LR & 1) print_place(c->reg[CRASH_LR], seen);
    for (uint32_t i = 0; i < c->words; i++) print_place(c->stack[i], seen);
}

_Noreturn void fault_report(bool readable) {
    const crash_t *c = crash_last();
    kprintf("core: FAULT, resetting");
    if (c && c->known >> CRASH_PC & 1) kprintf(" (pc %x lr %x sp %x cause %x)", c->reg[CRASH_PC], c->reg[CRASH_LR], c->reg[CRASH_SP], c->cause);
    kprintf("\n");
    if (!readable) kprintf("core: and that during an interrupt or another fault\n");
#ifndef __riscv
    if (c && c->cause >> 10 & 1) kprintf("core: imprecise: the cause is some instructions before pc\n"); /* a buffered write, for example */
#endif
    if (c && c->known >> CRASH_PC & 1 && !print_module("pc", c->reg[CRASH_PC])) print_module("lr", c->reg[CRASH_LR]);
    crash_print();
    board_reset();
}
