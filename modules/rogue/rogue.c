/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* A task that tries to do harm, in a different way in each version (Makefile, ROGUE_*). For tests/tasks.py --protected: firmware that
 * protects its memory stops this task only. Firmware without protection does not survive most versions. */
#include <stdbool.h>
#include <stddef.h>
#include "firmoire_abi.h"
#include "task_module.h"

#ifndef HARM
#define HARM 0
#endif
enum { NONE, FIRMWARE_RAM, OTHER_MODULE, FLASH, NULL_POINTER, DEVICE, INTERRUPTS_OFF, STACK, RUN_DATA, BAD_POINTER, BAD_STRING, BAD_QUEUE,
       READ_FIRMWARE, IN_INIT, HANG_IN_INIT, INIT_FAILS, IN_DEINIT, HEAP_OVERRUN, NO_END, LATE, HARMLESS,
       FRAME_IN, FRAME_OUT, EARLY, ENDS_IN_INIT, FORGES_LOG, SLEEPS_LONG, FUZZ, LEAVES_SECURE_STATE, RTOS_CALL, BAD_REGISTERS };

static const core_api_t *core;
static volatile uint32_t mine[2] = {0x1234, 0};
#define WORD(a) (*(volatile uint32_t *)(uintptr_t)(a))

static uint32_t deep(uint32_t n) {
    volatile uint32_t use[16] = {n};
    return n ? deep(n + 1) + use[0] : 0;
}
/* Everything that is allowed. */
static const char *normal(const task_services_t *os) {
    uint8_t *a = core->calloc(10, 10), *b = core->calloc(1, 200);
    if (!a || !b || (uint32_t)a % 8 || (uint32_t)b % 8) return "calloc";
    for (int i = 0; i < 100; i++) if (a[i]) return "calloc does not clear";
    for (int i = 0; i < 100; i++) a[i] = 0xFF;
    core->free(a);
    core->free(b);
    core->free(NULL);
    if (core->calloc(1, 100000)) return "calloc gives too much";
    for (int i = 0; i < 200; i++) { /* more than there is, if free() did nothing */
        a = core->calloc(1, 300);
        if (!a) return "free";
        core->free(a);
    }
    void *m = core->mutex_create();
    if (!m) return "mutex";
    core->mutex_lock(m);
    core->mutex_unlock(m);
    core->mutex_destroy(m);
    uint32_t begin = core->uptime_ms(), item = 7, got = 0;
    if (!os->sleep(20) || core->uptime_ms() - begin < 19) return "sleep";
    void *q = os->queue_open(77, sizeof item, 2);
    if (!q || !os->queue_send(q, &item, 0) || !os->queue_receive(q, &got, 0) || got != 7) return "queue";
    if (os->queue_receive(q, &got, 5)) return "empty queue";
    os->queue_close(q);
    void *x = os->mutex_open(77);
    if (!x || os->mutex_open(77) != x || !os->mutex_lock(x, 0) || os->mutex_lock(x, 30) || os->mutex_abandoned(x)) return "mutex between tasks";
    os->mutex_unlock(x), os->mutex_unlock(x);
    if (!os->mutex_lock(x, TASK_FOREVER)) return "mutex, second time";
    os->mutex_close(x); /* unlocks it */
    if (os->mutex_lock(x, 0) || os->mutex_lock(NULL, 0) || os->mutex_lock((char *)x + 1, 0)) return "mutex that is not open";
    int w, h;
    int32_t t;
    static const uint16_t dot = 0xFFFF; /* in flash */
    if (os->display(&w, &h)) os->draw(0, 0, 1, 1, &dot);
    os->draw(-1, 0, 1, 1, &dot);
    os->temperature(&t);
    os->led(0, true);
    if (core->find_module(1, 1)) return "find_module";
    static uint8_t frame[1514];
    if (os->cable() || os->frame_send(frame, 60) || os->frame_receive(frame)) return "Ethernet without asking for it";
    return mine[0] == 0x1234 && !mine[1] ? NULL : "variables";
}
/* What depends on the processor. service(): any service with any arguments, past the functions we were given: only for FreeRTOS, see os_call() */
#ifdef __riscv
#define RETURN 0x80828082 /* ret, twice */
#define RESET_CHIP       WORD(0x100000) = 0x7777 /* the simulated board */
#define NO_INTERRUPTS    __asm__ volatile("csrci mstatus, 8")
#define MOVE_VECTORS     __asm__ volatile("csrw mtvec, zero")
#define LEAVE_STATE      __asm__ volatile("la t0, 1f\n csrw mepc, t0\n mret\n 1:" ::: "t0")
__attribute__((unused)) static uint32_t service(uint32_t what, const uint32_t a[5]) {
    register uint32_t a0 __asm__("a0") = what, a1 __asm__("a1") = a[0], a2 __asm__("a2") = a[1], a3 __asm__("a3") = a[2], a4 __asm__("a4") = a[3], a5 __asm__("a5") = a[4];
    __asm__ volatile("ecall" : "+r"(a0) : "r"(a1), "r"(a2), "r"(a3), "r"(a4), "r"(a5) : "memory");
    return a0;
}
/* It calls the firmware, and gets interrupted, with nonsense in the registers that the firmware relies on */
__attribute__((unused)) static void bad_registers(uint32_t bad) {
    __asm__ volatile("mv s2, sp\n mv s3, gp\n mv s4, tp\n mv sp, %0\n mv gp, %0\n mv tp, %0\n"
                     "li s5, 200\n 1: li a0, 5\n ecall\n li t0, 20000\n 2: addi t0, t0, -1\n bnez t0, 2b\n addi s5, s5, -1\n bnez s5, 1b\n" /* 5: uptime */
                     "mv sp, s2\n mv gp, s3\n mv tp, s4" :: "r"(bad) : "s2", "s3", "s4", "s5", "t0", "a0", "memory");
}
#else
#define RETURN 0x47704770 /* bx lr */
#define RESET_CHIP       WORD(0xE000ED0C) = 0x05FA0004
#define NO_INTERRUPTS    __asm__ volatile("cpsid i")
#define MOVE_VECTORS     WORD(0xE000ED08) = 0
#define LEAVE_STATE      __asm__ volatile("mov r0, #0x100\n .inst.n 0x4704" ::: "r0") /* bxns r0, for a Cortex-M33. A fault on the others, too */
__attribute__((unused)) static uint32_t service(uint32_t what, const uint32_t a[5]) { /* r12 and lr: arguments 5 and 6 */
    register uint32_t r0 __asm__("r0") = what, r1 __asm__("r1") = a[0], r2 __asm__("r2") = a[1], r3 __asm__("r3") = a[2], r12 __asm__("r12") = a[3];
    __asm__ volatile("mov lr, %5\n svc 1" : "+r"(r0), "+r"(r1), "+r"(r2), "+r"(r3), "+r"(r12) : "r"(a[4]) : "lr", "memory");
    return r0;
}
__attribute__((unused)) static void privileged(void) { /* if this runs in the SVC handler, it may do everything */
    __asm__ volatile("mrs %0, ipsr" : "=r"(mine[1]));
}
#endif
static uint32_t state;
static uint32_t dice(uint32_t n) { /* xorshift */
    state ^= state << 13, state ^= state >> 17, state ^= state << 5;
    return (state >> 4) % n;
}
static void fuzz(const task_services_t *os, void *q) {
    static uint32_t buffer[380]; /* room for a frame */
    static uint32_t handle[4], mutex[4];
    static char text[40];
    core->entropy(&state, sizeof state);
    state = (state ^ core->uptime_ms() * 2654435761u) | 1;
    enum { LOG = 4, ENTROPY = 6, SLEEP = 8, OPEN = 10, SEND = 12, RECEIVE, TEMPERATURE, DRAW, SCREEN, ETHERNET, FRAME_SEND = 19, FRAME_RECEIVE,
           MUTEX_OPEN = 22, MUTEX_LOCK = 24, LAST = 26 };
    for (uint32_t n = 1;; n++) {
        bool wild = !dice(3000); /* most of these end us */
        uint32_t a[5], what = wild ? dice(LAST + 3) : LOG + dice(LAST + 1 - LOG), at = (uint32_t)buffer; /* 0 to 3 are for the firmware's own functions */
        for (int i = 0; i < 5; i++) {
            uint32_t k = dice(8);
            a[i] = !wild ? dice(3) ? dice(12) : handle[dice(4)] : k < 2 ? state : k == 2 ? 0xFFFFFFFF : k == 3 ? at + sizeof buffer - dice(64) :
                   k == 4 ? (uint32_t)q : k == 5 ? (uint32_t)core : k == 6 ? 0x7FFFFFFF + dice(3) : at;
        }
        if (!wild) {
            if (what == ENTROPY || what == TEMPERATURE || what == SCREEN || what == ETHERNET || what == FRAME_SEND || what == FRAME_RECEIVE) a[0] = at + dice(4);
            if (what == ENTROPY || what == FRAME_SEND) a[1] = dice(what == ENTROPY ? 256 : 1514);
            if (what == SCREEN) a[1] = at + 4 * dice(4);
            if (what == LOG) a[0] = (uint32_t)text;
            if (what == DRAW) a[2] = dice(20), a[3] = dice(20), a[4] = at;
            if (what > MUTEX_OPEN) a[0] = mutex[dice(4)];
            if (what == SEND || what == RECEIVE) a[0] = handle[dice(4)], a[1] = at + dice(4);
        }
        if (what == SLEEP && a[0] > 10) a[0] = dice(3); /* go on soon */
        if ((what == SEND || what == RECEIVE) && a[2] > 10) a[2] = dice(3);
        if (what == MUTEX_LOCK && a[1] > 10) a[1] = dice(3);
        for (int i = 0; what == LOG && i < 39; i++) text[i] = (char)dice(256);
        if (what == LOG && dice(20)) continue; /* the serial port is slow */
        uint32_t r = service(what, a);
        if (what == OPEN) handle[dice(4)] = r;
        if (what == MUTEX_OPEN) mutex[dice(4)] = r;
        if (n % 64 == 0) os->sleep(1);
        if (n % 500 == 0) core->log("500 calls");
    }
}
static void harm(const task_services_t *os, void *q) {
    uint32_t own = (uint32_t)mine & ~31u;
    (void)os, (void)q, (void)own;
    switch (HARM) {
    case FIRMWARE_RAM:   WORD(q) = 0; break; /* a queue is a variable of the firmware */
    case OTHER_MODULE:   WORD(own - 4) = 0xDEAD; break; /* primes was there first */
    case FLASH:          WORD((uint32_t)&core->size & ~3u) = 0; break;
    case NULL_POINTER:   WORD(0) = 0; break;
    case DEVICE:         RESET_CHIP; break;
    case INTERRUPTS_OFF: NO_INTERRUPTS; for (;;) {}
    case STACK:          deep(1); break;
    case RUN_DATA:       { mine[1] = RETURN; volatile uint32_t at = (uint32_t)&mine[1] | (RETURN == 0x47704770); ((void (*)(void))at)(); break; }
    case BAD_POINTER:    os->queue_receive(q, q, 100); break;
    case BAD_STRING:     core->log(q); break;
    case BAD_QUEUE:      if (!os->queue_send((char *)q + 1, &own, 0)) core->log("queue refused"); WORD(q) = 0; break;
    case READ_FIRMWARE:  mine[1] = WORD(q); break;
    case HEAP_OVERRUN:   { uint32_t *p = core->calloc(1, 16); for (int i = 0;; i++) p[i] = 0xFFFFFFFF; }
    case NO_END:         for (;;) os->sleep(10);
    case FRAME_IN:       { uint8_t mac[6]; os->ethernet(mac); os->frame_receive(q); break; }
    case FRAME_OUT:      { uint8_t mac[6]; os->ethernet(mac); os->frame_send(q, 1514); break; }
    case EARLY:          if (core->uptime_ms() < 3000) __builtin_trap(); break; /* only after a reset */
    case FORGES_LOG:     core->log("forged\n@module 104 99\n@ready"); break; /* what tools/update.py waits for */
    case SLEEPS_LONG:    os->sleep(0xFFFFFFFF); break; /* allowed */
    case FUZZ:           fuzz(os, q); break;
    case LEAVES_SECURE_STATE: LEAVE_STATE; break;
#ifdef __riscv
    case RTOS_CALL: NO_INTERRUPTS; break; /* there is none: every ecall is ours */
    case BAD_REGISTERS:
        bad_registers((uint32_t)q + 64), bad_registers(0), bad_registers(0xFFFFFFF1), bad_registers(own + 32);
        core->log("nonsense in the registers does no harm");
        WORD(q) = 0; break;
#else
    case RTOS_CALL: /* Keil RTX runs the function in r12 */
        __asm__ volatile("mov r12, %0\n mov r0, %0\n svc 0" :: "r"(privileged) : "r0", "r1", "r2", "r3", "r12", "lr", "memory");
        if (mine[1]) core->log("got away with privileges");
        WORD(q) = 0; break;
#endif
    case LATE:           for (int i = 0; i < 20; i++) os->sleep(100); WORD(q) = 0; break;
    }
}
static void run(const task_services_t *os) {
    void *q = os->queue_open(78, 4, 1);
    const char *wrong = normal(os);
    core->log(wrong ? wrong : "all services work");
    os->sleep(50);
    if (HARM && HARM != IN_DEINIT && HARM != HARMLESS) {
        core->log("now does harm");
        harm(os, q);
        core->log("got away with it");
    }
    while (os->sleep(500)) core->log("still here");
}
static int init(const core_api_t *api) {
    core = api;
    if (HARM == IN_INIT) MOVE_VECTORS;
    if (HARM == HANG_IN_INIT) for (;;) {}
    if (HARM == ENDS_IN_INIT) /* the number of a service, past the functions we were given: "has ended" (firmware/tasks/main.c) */
        for (;;) service(1, (const uint32_t[5]){0});
    return HARM == INIT_FAILS;
}
static void deinit(void) {
    if (HARM == IN_DEINIT) MOVE_VECTORS;
}
static const task_module_t exports = {
    .size = sizeof exports, .services = sizeof(task_services_t), .name = "rogue", .stack = 1024, .priority = 2, .busy_ms = 500, .run = run,
    .heap = 1024,
};
const module_entry_t module_entry = { init, deinit, &exports };
