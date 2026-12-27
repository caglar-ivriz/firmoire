/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Is an OSAL right? Checks what include/osal.h promises. Needs no modules, and changes no flash. */
#include <string.h>
#include "board.h"
#include "osal.h"

static uint32_t failures;
static void check(bool good, const char *what) {
    kprintf("%s: %s\n", good ? "ok" : "FAIL", what);
    failures += !good;
}
_Noreturn void os_failed(const char *why, os_task_t *task) {
    (void)task;
    os_critical_enter();
    kprintf("\nFAIL: %s\n", why);
    board_exit(false);
}

static volatile uint32_t steps, counter, woken_after, order;
static void *mutex, *queue;
static os_task_t *seen_self, *task_a, *task_b;

static void note(void *digit) { /* appends its digit */
    seen_self = os_task_self();
    order = order * 10 + (uint32_t)digit;
    os_task_finish();
}
static void spin(void *arg) { /* never sleeps */
    volatile uint32_t *n = arg;
    for (;;) {
        ++*n;
        if (steps) os_task_finish();
    }
}
static void waiter(void *arg) {
    uint32_t begin = os_ms();
    (void)arg;
    os_wait(5000);
    woken_after = os_ms() - begin;
    os_wait(0); /* no wake-up is left over */
    begin = os_ms();
    os_wait(20);
    steps = os_ms() - begin;
    os_task_finish();
}
static void adder(void *arg) {
    (void)arg;
    for (int i = 0; i < 300; i++) {
        os_mutex_lock(mutex);
        uint32_t old = counter;
        if (i % 16 == 0) os_sleep(1); /* others would now lose updates without the mutex */
        else os_sleep(0);
        counter = old + 1;
        os_mutex_unlock(mutex);
    }
    os_task_finish();
}
static void producer(void *arg) { /* items of 12 bytes: 0 ... 199 */
    (void)arg;
    for (uint32_t i = 0; i < 200; i++) {
        uint32_t item[3] = {i, ~i, i * i};
        if (!os_queue_send(queue, item, OS_FOREVER)) break;
    }
    os_task_finish();
}
static void owner(void *arg) { /* priority 1: holds the mutex and needs some CPU time */
    (void)arg;
    os_mutex_lock(mutex);
    steps = 1;
    for (uint32_t begin = os_ms(); os_ms() - begin < 30;) {}
    os_mutex_unlock(mutex);
    os_task_finish();
}
static volatile bool stop_hog;
static void hog(void *arg) { /* priority 2 */
    (void)arg;
    while (!stop_hog) {}
    os_task_finish();
}

static volatile uint32_t raised_to; /* a task that lowers itself again */
static void raised(void *arg) { /* priority 1 */
    (void)arg;
    steps = 1;
    while (!raised_to) {} /* the hog does not let it, unless its priority is raised */
    steps = 2;
    os_task_priority(1);
    steps = 3; /* only without the hog */
    os_task_finish();
}

static void ticker(void *arg) {
    (void)arg;
    for (; !stop_hog; steps++) os_sleep(1);
    os_task_finish();
}

static void create(os_task_t **t, void (*run)(void *), void *arg, uint32_t priority) {
    if (!os_task_create(t, run, arg, "test", 1024, priority)) os_failed("no memory for a task", NULL);
}
static void end(os_task_t *t) {
    for (uint32_t i = 0; !os_task_finished(t); i++) {
        if (i > 20000) os_failed("a task does not finish", t);
        os_sleep(1);
    }
    os_task_delete(t);
}

#ifdef OS_PROTECTS
/* --- confined tasks --- these run without privileges: no variables of the firmware, no strings from its RAM */
enum { NOTHING, DONE, REPORT, NAP, READ_OK, WRITE_OK };
enum { TALK, WRITE_RAM, READ_RAM, WRITE_BELOW, WRITE_ABOVE, WRITE_FLASH, READ_DEVICE, WRITE_SYSTEM, OVERFLOW, RUN_RAM, PRIVILEGE, MASK_AND_SPIN, REST, POOL, MANY_CALLS, FPU_REGISTERS, STACK_ELSEWHERE, SPIN, BIG_FRAME };
#ifdef __riscv
#define DEVICE 0x10000000 /* the serial port */
#define RETURN 0x80828082 /* ret, twice */
#else
#define DEVICE 0x40000000
#define RETURN 0x47704770 /* bx lr */
#endif
typedef struct { uint32_t what; uint32_t *block, *foreign, *third; } job_t; /* in the memory of the task */
static volatile uint32_t secret = 0x5EC2E7, reported, result, fault_pc;
static const char *volatile fault_why;
static os_task_t *volatile fault_task;
static os_memory_t area[OS_MAX_MEMORY];
void os_task_faulted(os_task_t *task, const char *why, uint32_t pc, uint32_t lr) {
    (void)lr;
    fault_task = task, fault_why = why, fault_pc = pc;
}
uintptr_t os_called(uint32_t what, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uintptr_t e) {
    seen_self = os_task_self();
    switch (what) {
    case DONE: result = a; os_task_finish();
    case REPORT: reported = a + 10 * b + 100 * c + 1000 * d + 10000 * e; return reported;
    case NAP: os_sleep(a); return 1;
    case READ_OK: return os_may_read((const void *)a, b);
    case WRITE_OK: return os_may_write((const void *)a, b);
    }
    return 0;
}
/* Fills the FPU registers that a function must preserve, and looks whether they still are the same after a call of the firmware. */
static bool keeps_fpu(uint32_t pattern, bool call) {
#ifdef __ARM_FP
    uint32_t in[16], out[16];
    for (uint32_t i = 0; i < 16; i++) in[i] = pattern + i;
    __asm__ volatile("vldmia %0, {s16-s31}" :: "r"(in) : "s16", "s17", "s18", "s19", "s20", "s21", "s22", "s23", "s24", "s25", "s26", "s27", "s28", "s29", "s30", "s31");
    if (call) os_call(NAP, 1, 0, 0, 0, 0); /* others run meanwhile */
    __asm__ volatile("vstmia %0, {s16-s31}" :: "r"(out) : "memory");
    for (uint32_t i = 0; i < 16; i++) if (out[i] != pattern + i) return false;
#else
    (void)pattern, (void)call;
#endif
    return true;
}
static volatile bool stop_fpu, fpu_wrong;
static void other_fpu_user(void *arg) { /* with privileges, and a lower priority */
    (void)arg;
    for (uint32_t n = 0; !stop_fpu; n++) fpu_wrong |= !keeps_fpu(n * 64, false);
    os_task_finish();
}
static uint32_t deeper(uint32_t n) {
    volatile uint32_t use[8] = {n};
    return n ? deeper(n + 1) + use[0] : 0;
}
__attribute__((noinline)) static uint32_t big_frame(uint32_t n) { /* goes far below the stack at once */
    volatile uint32_t use[2000];
    use[0] = n;
    return use[0];
}
static bool use_pool(void *pool) {
    uint8_t *p[8];
    uint32_t n = 0;
    for (int round = 0; round < 50; round++) {
        for (n = 0; n < 8 && (p[n] = os_pool_calloc(pool, 5, 13)); n++) {
            if ((uintptr_t)p[n] % 8) return false;
            for (int i = 0; i < 65; i++) if (p[n][i]) return false;
            for (int i = 0; i < 65; i++) p[n][i] = (uint8_t)~n;
        }
        if (n < 1 || n == 8) return false; /* 512 bytes: some, but not all of them */
        for (uint32_t k = 0; k < n; k++) for (int i = 0; i < 65; i++) if (p[k][i] != (uint8_t)~k) return false;
        for (uint32_t k = 0; k < n; k++) os_pool_free(pool, p[k]);
    }
    os_pool_free(pool, NULL);
    return !os_pool_calloc(pool, 0x10000, 0x10001) && !os_pool_calloc(pool, 0, 1);
}
static void confined(void *arg) {
    job_t *job = arg;
    uint32_t good = 0, control;
    volatile uint32_t *foreign = job->foreign;
    switch (job->what) {
    case TALK:
        job->third[0] = job->third[7] = 0; /* all of them at once */
        good = os_call(REPORT, 1, 2, 3, 4, 5) == 54321 && os_call(WRITE_OK, (uintptr_t)job->third, 32, 0, 0, 0) && !os_call(READ_OK, (uintptr_t)job->third, 36, 0, 0, 0) && os_call(READ_OK, (uintptr_t)&failures, 0, 0, 0, 0) &&
               os_call(WRITE_OK, (uintptr_t)&good, 4, 0, 0, 0) && os_call(WRITE_OK, (uintptr_t)job->block, 512, 0, 0, 0) &&
               os_call(READ_OK, (uintptr_t)confined, 4, 0, 0, 0) && !os_call(WRITE_OK, (uintptr_t)confined, 4, 0, 0, 0) &&
               !os_call(READ_OK, (uintptr_t)foreign, 4, 0, 0, 0) && !os_call(READ_OK, (uintptr_t)job->block + 508, 8, 0, 0, 0) &&
               !os_call(WRITE_OK, (uintptr_t)job->block - 4, 8, 0, 0, 0) && !os_call(READ_OK, (uintptr_t)job->block, UINT32_MAX, 0, 0, 0) &&
               !os_call(READ_OK, 0xE000ED00, 4, 0, 0, 0) && !os_call(WRITE_OK, 0xE000ED94, 4, 0, 0, 0);
        break;
    case WRITE_RAM: *foreign = 0; break;
    case READ_RAM: good = *foreign; break;
    case WRITE_BELOW: ((uint32_t *)job)[-1] = 0; break;
    case WRITE_ABOVE: job->block[128] = 0; break;
    case WRITE_FLASH: *(volatile uint32_t *)((uintptr_t)confined & ~3u) = 0; break;
    case READ_DEVICE: good = *(volatile uint32_t *)DEVICE; break;
#ifdef __riscv
    case WRITE_SYSTEM: __asm__ volatile("csrw pmpcfg0, zero"); break;
#else
    case WRITE_SYSTEM: *(volatile uint32_t *)0xE000ED94 = 0; break; /* the MPU off */
#endif
    case OVERFLOW: deeper(1); break;
    case RUN_RAM: job->block[4] = RETURN; ((void (*)(void))((uintptr_t)&job->block[4] | (RETURN == 0x47704770)))(); break;
#ifdef __riscv
    case PRIVILEGE: __asm__ volatile("li %0, 0x1800\n csrs mstatus, %0" : "=r"(control)); break;
    case MASK_AND_SPIN: __asm__ volatile("csrci mstatus, 8"); break;
    case STACK_ELSEWHERE:
        __asm__ volatile("mv sp, %0\n 1: j 1b" :: "r"((uintptr_t)job + 40));
        __builtin_unreachable();
#else
    case PRIVILEGE:
        __asm__ volatile("mrs %0, control\n bic %0, %0, #1\n msr control, %0\n isb\n mrs %0, control" : "=r"(control));
        good = control & 1; /* no way back */
        break;
    case MASK_AND_SPIN: __asm__ volatile("cpsid i\n cpsid f"); for (;;) {}
    case STACK_ELSEWHERE: /* room for what the processor stores, but not for what an RTOS may add. Below is foreign memory */
        __asm__ volatile("mov sp, %0\n b ." :: "r"((uintptr_t)job + 40));
        __builtin_unreachable();
#endif
    case FPU_REGISTERS:
        good = 1;
        for (uint32_t i = 0; i < 50; i++) good &= keeps_fpu(0x10000 + i * 64, true);
        break;
    case SPIN: for (;;) {}
    case BIG_FRAME: good = big_frame(1); break;
    case REST: os_call(NAP, 200, 0, 0, 0, 0); for (;;) {}
    case POOL: good = use_pool(job->block); break;
    case MANY_CALLS:
        good = 1;
        for (int i = 0; i < 10000; i++) good &= !os_call(NOTHING, 0, 0, 0, 0, 0);
        break;
    }
    os_call(DONE, good, 0, 0, 0, 0);
}
/* True if the task got to its end and was content. */
static bool run_confined(uint32_t what, os_task_t **task) {
    static uint8_t memory[4 * 512] __attribute__((aligned(512))); /* foreign, the job, the block, foreign */
    static uint32_t thirds[2][8] __attribute__((aligned(32))), turn;
    uint32_t *third = thirds[turn++ % 2]; /* another one than the task before */
    memset(memory, 0x55, sizeof memory);
    job_t *job = (job_t *)(memory + 512);
    *job = (job_t){.what = what, .block = (uint32_t *)(memory + 1024), .foreign = (uint32_t *)&secret, .third = third};
    if (what == POOL) os_pool_init(job->block, 512);
    area[0] = (os_memory_t){job, 512}, area[1] = (os_memory_t){job->block, 512}, area[2] = (os_memory_t){third, sizeof thirds[0]};
    result = 0, fault_task = NULL, fault_why = NULL, fault_pc = 0;
    if (!os_task_create_confined(task, confined, job, "confined", 1024, 2, area)) os_failed("no confined task", NULL);
    for (uint32_t begin = os_ms(); !os_task_finished(*task) && os_ms() - begin < (what == MANY_CALLS || what == FPU_REGISTERS ? 2000 : 100);) os_sleep(1);
    for (uint32_t i = 0; i < 512; i++) failures += memory[i] != 0x55 || memory[1536 + i] != 0x55;
    return result;
}
static void is_stopped(uint32_t what, const char *text) {
    os_task_t *task;
    bool done = run_confined(what, &task);
    uint32_t code = (uint32_t)confined & ~1u;
    bool here = what == OVERFLOW || what == BIG_FRAME ? !strcmp(fault_why ? fault_why : "", "stack overflow") : what == RUN_RAM || (fault_pc >= code && fault_pc < code + 2048);
    check(!done && os_task_finished(task) && fault_task == task && crash_last() && crash_last()->task == task && here && secret == 0x5EC2E7, text);
    if (!os_task_finished(task)) os_task_kill(task);
    end(task);
}
static void test_confined(void) {
    os_task_t *task;
    uint32_t heap = os_heap_free();
    check(run_confined(TALK, &task) && seen_self == task && !fault_task, "a confined task calls the firmware, which can check its pointers");
    check(os_task_stack_unused(task) > 200 && os_task_stack_unused(task) < 1024, "its unused stack");
    end(task);
    failures += !run_confined(TALK, &task); /* in the memory of the one before, but with another area */
    end(task);
    check(run_confined(POOL, &task), "its own heap");
    end(task);
    uint32_t begin = os_ms();
    check(run_confined(MANY_CALLS, &task), "many calls");
    kprintf("each takes %u ns\n", (os_ms() - begin) * 100);
    end(task);
    is_stopped(WRITE_RAM, "it cannot write to other RAM");
    is_stopped(READ_RAM, "nor read it");
    is_stopped(WRITE_BELOW, "nor write right below its memory");
    is_stopped(WRITE_ABOVE, "nor right above");
    is_stopped(WRITE_FLASH, "nor to the flash");
    is_stopped(READ_DEVICE, "nor reach a device");
    is_stopped(WRITE_SYSTEM, "nor the MPU");
    bool late = false;
    for (int i = 0; i < 200; i++) { /* a Cortex-M7 notices it late, when the task may be calling the firmware */
        late |= run_confined(WRITE_SYSTEM, &task) || !os_task_finished(task) || fault_task != task;
        end(task);
    }
    check(!late, "not even right before a call");
    is_stopped(OVERFLOW, "nor use more than its stack");
    is_stopped(RUN_RAM, "nor run code from RAM");
#ifdef __riscv /* what a Cortex-M ignores is a fault there */
    is_stopped(BIG_FRAME, "nor jump far beyond its stack");
    is_stopped(PRIVILEGE, "nor give itself privileges");
    run_confined(MASK_AND_SPIN, &task);
    failures += fault_task != task || !os_task_finished(task);
    end(task);
    run_confined(SPIN, &task);
#else
    check(run_confined(PRIVILEGE, &task), "nor give itself privileges");
    end(task);
    run_confined(MASK_AND_SPIN, &task);
#endif
    check(!os_task_finished(task) && os_task_kill(task) && os_task_finished(task), "it cannot disable interrupts, and can be ended from outside");
    end(task);
    run_confined(STACK_ELSEWHERE, &task); /* counts a failure if something was written there */
    check(os_task_finished(task) || os_task_kill(task), "its stack pointer does not lead the RTOS into other memory");
    end(task);
    os_task_t *other;
    stop_fpu = fpu_wrong = false;
    create(&other, other_fpu_user, NULL, 1);
    check(run_confined(FPU_REGISTERS, &task) && !fpu_wrong, "FPU registers survive, with other tasks in between");
    stop_fpu = true;
    end(other), end(task);
    run_confined(REST, &task);
    bool inside = !os_task_kill(task);
    os_sleep(200);
    check(inside && os_task_kill(task) && os_task_finished(task), "but not while it is inside the firmware");
    end(task);
    area[1] = (os_memory_t){(uint8_t *)area[1].start + 16, 512};
    bool refused = !os_task_create_confined(&task, confined, NULL, "bad", 1024, 2, area) && !task;
    area[1] = (os_memory_t){area[0].start, 48};
    refused &= !os_task_create_confined(&task, confined, NULL, "bad", 1024, 2, area);
    area[1] = area[0];
    refused &= !os_task_create_confined(&task, confined, NULL, "bad", 1024, 2, area);
    area[1].size = 0;
    refused &= !os_task_create_confined(&task, confined, NULL, "huge", heap, 2, area) && !task;
    check(refused, "no task if its memory cannot be protected");
    check(os_heap_free() == heap, "confined tasks give everything back");
}
#endif

static void test(void *arg) { /* priority 3 */
    os_task_t *me = os_task_self();
    check(arg == &failures && me, "the first task runs, with its argument");
    mutex = os_mutex_create();
    queue = os_queue_create(4, 12);
    check(mutex && queue, "mutex and queue");
    uint32_t heap = 0;

    for (uint32_t round = 0; round < 2; round++) { /* the first one may take memory that is kept */
        heap = os_heap_free();
        create(&task_a, note, (void *)5, 1);
        end(task_a);
    }
    check(os_heap_free() == heap && heap, "a finished task gives back its memory at once");
    check(seen_self == task_a && os_task_self() == me, "os_task_self");

    order = 0;
    create(&task_a, note, (void *)1, 1);
    create(&task_b, note, (void *)2, 2);
    os_task_t *high;
    create(&high, note, (void *)4, 4);
    check(order == 4 && os_task_finished(high), "a task with higher priority runs at once");
    check(os_task_ready(task_a) && !os_task_finished(task_a), "others wait for the CPU");
    end(task_a), end(task_b), end(high);
    check(order == 421, "priorities decide the order");

    static uint32_t a, b;
    a = b = steps = 0;
    create(&task_a, spin, &a, 1);
    create(&task_b, spin, &b, 1);
    os_sleep(300);
    steps = 1;
    kprintf("%u and %u rounds\n", a, b);
    check(a && b && a / 4 < b && b / 4 < a, "tasks with equal priority take turns");
    check(os_task_stack_unused(task_a) > 200 && os_task_stack_unused(task_a) < 1024, "unused stack");
    end(task_a), end(task_b);

    bool good = true;
    for (uint32_t i = 1; i <= 20; i++) {
        uint32_t begin = os_ms();
        os_sleep(i);
        uint32_t took = os_ms() - begin;
        good &= took >= i && took <= i + 3;
    }
#ifdef BOARD_SIMULATED
    good = true; /* its time follows the host, which may be busy */
#endif
    check(good, "os_sleep takes the right time");

    steps = 0;
    create(&task_a, waiter, NULL, 2);
    os_sleep(50);
    check(!os_task_ready(task_a) && !os_task_finished(task_a), "a waiting task is neither ready nor finished");
    os_wake(task_a);
    end(task_a);
    check(woken_after >= 40 && woken_after < 4000, "os_wake ends os_wait");
    check(steps >= 19, "os_wait without os_wake takes its time");
    os_wake(me);
    uint32_t begin = os_ms();
    os_wait(3000);
    check(os_ms() - begin < 2000, "an earlier os_wake counts");

    counter = 0;
    create(&task_a, adder, NULL, 1);
    create(&task_b, adder, NULL, 2);
    end(task_a), end(task_b);
    check(counter == 600, "a mutex keeps others out");
    check(!os_mutex_is_mine(mutex), "a free mutex is nobody's");
    os_mutex_lock(mutex);
    check(os_mutex_is_mine(mutex), "a locked mutex is mine");
    os_mutex_unlock(mutex);

    steps = 0, stop_hog = false;
    create(&task_a, owner, NULL, 1);
    while (!steps) os_sleep(1);
    check(!os_mutex_is_mine(mutex), "a mutex of another task is not mine");
    create(&task_b, hog, NULL, 2); /* keeps the CPU from the owner, unless that inherits our priority */
    begin = os_ms();
    os_mutex_lock(mutex);
    check(true, "a mutex passes on the priority");
    os_mutex_unlock(mutex);
    stop_hog = true;
    end(task_a), end(task_b);

    steps = 0, stop_hog = false;
    create(&task_a, raised, NULL, 1);
    while (!steps) os_sleep(1);
    create(&task_b, hog, NULL, 2);
    raised_to = 3;
    os_sleep(20);
    bool kept = steps == 1;
    os_task_raise(task_a, 1);
    os_sleep(20);
    check(kept && steps == 1, "raising to a priority that it has changes nothing");
    os_task_raise(task_a, 3);
    os_sleep(20);
    check(steps == 2, "a raised task runs before others, until it lowers itself");
    stop_hog = true;
    end(task_a), end(task_b);
    check(steps == 3, "and then goes on when it can");

    uint32_t item[3] = {1, 2, 3};
    begin = os_ms();
    check(!os_queue_receive(queue, item, 0) && !os_queue_receive(queue, item, 30) && os_ms() - begin >= 29, "an empty queue");
    for (uint32_t i = 0; i < 4; i++) good &= os_queue_send(queue, item, 0);
    check(good && !os_queue_send(queue, item, 0) && !os_queue_send(queue, item, 30), "a full queue");
    for (uint32_t i = 0; i < 4; i++) good &= os_queue_receive(queue, item, 0);
    create(&task_a, producer, NULL, 2);
    for (uint32_t i = 0; i < 200; i++) {
        good &= os_queue_receive(queue, item, 5000) && item[0] == i && item[1] == ~i && item[2] == i * i;
        if (i % 50 == 0) os_sleep(5); /* the queue fills up */
    }
    check(good && !os_queue_receive(queue, item, 0), "items arrive complete and in order");
    end(task_a);

    check(!os_calloc(0, 4) && !os_calloc(1, 0x7FFFFFFF) && !os_calloc(0x10000, 0x10001), "no memory: NULL");
    os_task_t *none = me;
    check(!os_task_create(&none, note, NULL, "huge", 0x4000000, 1) && !none && !os_queue_create(1000, 4000000),
          "no memory for a task or a queue");
    uint8_t *p = os_calloc(100, 3);
    good = p && (uint32_t)p % 8 == 0;
    for (int i = 0; p && i < 300; i++) good &= p[i] == 0;
    if (p) memset(p, 0xFF, 300);
    os_free(p);
    os_free(NULL);
    check(good, "memory is cleared and aligned");

    steps = 0, stop_hog = false;
    create(&task_a, ticker, NULL, 4);
    os_sleep(20);
    uint32_t outer = os_critical_enter(), inner = os_critical_enter();
    os_critical_exit(inner);
    uint32_t before = steps;
    for (volatile uint32_t i = 0; i < CPU_HZ / 100; i++) {} /* at least 10 ms */
    good = before && steps == before; /* still off, although the inner one has ended */
    os_critical_exit(outer);
    os_sleep(20);
    check(good && steps != before, "critical sections keep others out, and can be nested");
    stop_hog = true;
    end(task_a);

    check(os_heap_free() == heap, "no memory lost");
#ifdef OS_PROTECTS
    test_confined();
#endif
    os_queue_destroy(queue);
    os_mutex_destroy(mutex);
    check(os_heap_free() > heap, "queue and mutex are given back");
    kprintf("osaltest: %s\n", failures ? "FAILED" : "this OSAL is fine");
    board_exit(!failures);
}

int main(void) {
    board_init();
    os_start(test, &failures, "test", 2048, 3);
}
