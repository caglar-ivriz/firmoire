/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* include/osal.h for Zephyr. Options it needs: port/zephyr/prj.conf. */
#include <zephyr/kernel.h>
#include <zephyr/sys/barrier.h>
#include <string.h>
#include "osal.h"

/* Everything comes from here, so that it shows if something was not given back. */
#if defined OS_PROTECTS && defined CONFIG_FIRMOIRE_OSAL_AREA
#define AREA CONFIG_FIRMOIRE_OSAL_AREA
/* Memory of a task must be aligned to its size. To find that in a heap, Zephyr needs a hole of almost twice the size, even where such a piece was
 * just given back. So the large pieces come from an area of their own (port/zephyr/heap.ld), where one of 32 KB fits exactly. */
#define UNIT 256u
#define LARGEST 32768u /* the area is aligned to that */
BUILD_ASSERT(AREA % LARGEST == 0 && AREA && CONFIG_FIRMOIRE_OSAL_HEAP >= AREA + 7232, "too little left for the heap");
extern uint8_t firmoire_heap[], firmoire_area[];
static uint8_t taken[AREA / UNIT]; /* for each unit: 0, or in the first one of a piece the power of two of its size, and TAKEN in the others */
#define TAKEN 255u
static struct k_heap os_heap;
#define HEAP_SIZE ((uint32_t)(firmoire_area - firmoire_heap) + AREA)
static int heap_init(void) {
    k_heap_init(&os_heap, firmoire_heap, HEAP_SIZE - AREA);
    return 0;
}
SYS_INIT(heap_init, PRE_KERNEL_1, 0);
static void *area_alloc(uint32_t size) { /* a power of two */
    uint32_t n = size / UNIT, free = 0;
    void *p = NULL;
    if (size < UNIT || size > LARGEST) return NULL;
    k_sched_lock();
    for (uint32_t at = 0; !p && at < AREA / UNIT; at += n) {
        for (free = 0; free < n && !taken[at + free]; free++) {}
        if (free < n) continue;
        memset(&taken[at], TAKEN, n);
        taken[at] = (uint8_t)(31 - __builtin_clz(size));
        p = firmoire_area + at * UNIT;
    }
    k_sched_unlock();
    return p;
}
static bool area_free(void *p) {
    uint32_t offset = (uint32_t)((uint8_t *)p - firmoire_area);
    if (offset >= AREA) return false;
    k_sched_lock();
    __ASSERT_NO_MSG(offset % UNIT == 0 && taken[offset / UNIT] && taken[offset / UNIT] != TAKEN);
    memset(&taken[offset / UNIT], 0, (1u << taken[offset / UNIT]) / UNIT);
    k_sched_unlock();
    return true;
}
static uint32_t area_used(void) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < AREA / UNIT; i++) n += taken[i] ? UNIT : 0;
    return n;
}
#else
#define HEAP_SIZE CONFIG_FIRMOIRE_OSAL_HEAP
K_HEAP_DEFINE(os_heap, HEAP_SIZE);
#endif
static uint32_t used(struct k_heap *heap) {
    struct sys_memory_stats stats;
    sys_heap_runtime_stats_get(&heap->heap, &stats);
    return stats.allocated_bytes; /* free_bytes also depends on the number of holes */
}
static void *allocate(size_t align, size_t size) {
    return size < HEAP_SIZE ? k_heap_aligned_alloc(&os_heap, align, size, K_NO_WAIT) : NULL;
}
void *os_calloc(size_t n, size_t size) {
    size_t total;
    if (__builtin_mul_overflow(n, size, &total) || !total) return NULL;
    void *p = allocate(8, total);
    if (p) memset(p, 0, total);
    return p;
}
void os_free(void *p) {
    if (!p) return;
#ifdef AREA
    if (area_free(p)) return;
#endif
    k_heap_free(&os_heap, p);
}
uint32_t os_heap_free(void) {
    uint32_t n = HEAP_SIZE - used(&os_heap);
#ifdef AREA
    n -= area_used();
#endif
    return n;
}

/* --- time --- */
BUILD_ASSERT(CONFIG_SYS_CLOCK_TICKS_PER_SEC >= 1000, "times are in ms");
static k_timeout_t timeout(uint32_t ms) { return ms == OS_FOREVER ? K_FOREVER : K_MSEC(ms); }
uint32_t os_ms(void) { return k_uptime_get_32(); }
void os_sleep(uint32_t ms) {
    if (!ms) k_yield();
    else k_sleep(timeout(ms));
}

/* --- tasks --- */
struct os_task {
    struct k_thread thread; /* first: os_task_of() */
    struct k_sem wake;
    k_thread_stack_t *stack;
    void (*run)(void *);
    void *arg;
#ifdef OS_PROTECTS
    struct k_mem_domain domain;
    bool confined;
#endif
};
static void entry(void *task, void *unused1, void *unused2) {
    os_task_t *t = task;
    ARG_UNUSED(unused1);
    ARG_UNUSED(unused2);
    k_thread_custom_data_set(t); /* other threads, such as main, have NULL there */
    t->run(t->arg);
}
bool os_task_create(os_task_t **handle, void (*run)(void *), void *arg, const char *name, uint32_t stack, uint32_t priority) {
    *handle = NULL;
    if (stack > HEAP_SIZE) return false;
    os_task_t *t = os_calloc(1, sizeof *t);
    k_thread_stack_t *s = allocate(Z_KERNEL_STACK_OBJ_ALIGN, K_KERNEL_STACK_LEN(stack));
    if (!t || !s) {
        os_free(t);
        os_free(s);
        return false;
    }
    t->stack = s, t->run = run, t->arg = arg;
    k_sem_init(&t->wake, 0, 1);
    *handle = t;
    k_thread_create(&t->thread, s, stack, entry, t, NULL, NULL, K_PRIO_PREEMPT(10 - (int)priority), 0, K_FOREVER);
    k_thread_name_set(&t->thread, name);
    k_thread_start(&t->thread);
    return true;
}
_Noreturn void os_start(void (*run)(void *), void *arg, const char *name, uint32_t stack, uint32_t priority) {
    os_task_t *t;
    k_sched_time_slice_set(1, K_PRIO_PREEMPT(9)); /* equal priorities take turns every ms, as in FreeRTOS */
    if (!os_task_create(&t, run, arg, name, stack, priority)) os_failed("not enough memory to start", NULL);
    for (;;) k_sleep(K_FOREVER); /* Zephyr runs already, and its main thread must not end */
}
_Noreturn void os_task_finish(void) {
    k_thread_abort(k_current_get());
    CODE_UNREACHABLE;
}
bool os_task_finished(os_task_t *t) { return k_thread_join(&t->thread, K_NO_WAIT) == 0; }
void os_task_delete(os_task_t *t) {
#ifdef OS_PROTECTS
    if (t->confined) k_object_free(t->stack);
    else
#endif
    os_free(t->stack);
    os_free(t);
}
os_task_t *os_task_self(void) { return k_current_get()->custom_data; } /* k_thread_custom_data_get() would be a system call */
bool os_task_ready(os_task_t *t) { return t->thread.base.thread_state & _THREAD_QUEUED; } /* there is no official function */
uint32_t os_task_stack_unused(os_task_t *t) {
    size_t unused = 0;
    k_thread_stack_space_get(&t->thread, &unused);
    return unused;
}
void os_task_raise(os_task_t *t, uint32_t priority) {
    int wanted = K_PRIO_PREEMPT(10 - (int)priority); /* smaller is higher */
    k_sched_lock();
    if (k_thread_priority_get(&t->thread) > wanted) k_thread_priority_set(&t->thread, wanted);
    k_sched_unlock();
}
void os_task_priority(uint32_t priority) { k_thread_priority_set(k_current_get(), K_PRIO_PREEMPT(10 - (int)priority)); }
void os_wait(uint32_t ms) {
    os_task_t *t = os_task_self();
    if (t) k_sem_take(&t->wake, timeout(ms));
    else os_sleep(ms);
}
void os_wake(os_task_t *t) { k_sem_give(&t->wake); }

/* --- mutexes, queues --- */
void *os_mutex_create(void) {
    struct k_mutex *m = os_calloc(1, sizeof *m);
    if (m) k_mutex_init(m);
    return m;
}
void os_mutex_destroy(void *mutex) { os_free(mutex); }
void os_mutex_lock(void *mutex) { k_mutex_lock(mutex, K_FOREVER); }
void os_mutex_unlock(void *mutex) { k_mutex_unlock(mutex); }
bool os_mutex_is_mine(void *mutex) { return ((struct k_mutex *)mutex)->owner == k_current_get(); }

void *os_queue_create(uint32_t length, uint32_t item_size) {
    size_t bytes;
    if (__builtin_mul_overflow(length, item_size, &bytes) || bytes > HEAP_SIZE) return NULL;
    struct k_msgq *q = os_calloc(1, sizeof *q + bytes);
    if (q) k_msgq_init(q, (char *)(q + 1), item_size, length);
    return q;
}
void os_queue_destroy(void *queue) { os_free(queue); }
bool os_queue_send(void *queue, const void *item, uint32_t ms) { return k_msgq_put(queue, item, timeout(ms)) == 0; }
bool os_queue_receive(void *queue, void *item, uint32_t ms) { return k_msgq_get(queue, item, timeout(ms)) == 0; }

/* All interrupts, unlike irq_lock(): a fault or an assertion may leave this one for good. */
uint32_t os_critical_enter(void) {
    uint32_t before;
    __asm__ volatile("mrs %0, primask\n cpsid i" : "=r"(before) :: "memory");
    return before;
}
void os_critical_exit(uint32_t before) { __asm__ volatile("msr primask, %0" :: "r"(before) : "memory"); }

/* --- confined tasks: threads in Zephyr's user mode --- */
#ifdef OS_PROTECTS
#include <zephyr/internal/syscall_handler.h>
#include <zephyr/sys/sys_heap.h>
#include "os_call.h"

/* One system call for everything. The firmware checks what it is given. */
uintptr_t z_impl_os_zephyr_call(uint32_t what, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uintptr_t e) {
    return os_called(what, a, b, c, d, e);
}
static inline uintptr_t z_vrfy_os_zephyr_call(uint32_t what, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uintptr_t e) {
    return os_called(what, a, b, c, d, e);
}
#include <zephyr/syscalls/os_zephyr_call_mrsh.c>
uintptr_t os_call(uint32_t what, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uintptr_t e) {
    barrier_dsync_fence_full(); /* a Cortex-M7 reports a forbidden write to a system register late. A precaution, so that it is not inside the firmware then */
    return os_zephyr_call(what, a, b, c, d, e);
}
/* System registers are not subject to the MPU. So on an ARMv8-M, Zephyr's check finds them open to everybody: we must not touch them for a task. */
#define SYSTEM 0xE0000000u
static bool may(const void *p, size_t size, int write) {
    uintptr_t at = (uintptr_t)p;
    return !size || (at < SYSTEM && size <= SYSTEM - at && arch_buffer_validate(p, size, write) == 0);
}
bool os_may_read(const void *p, size_t size) { return may(p, size, 0); }
bool os_may_write(const void *p, size_t size) { return may(p, size, 1); }

/* k_thread_stack_alloc() aligns every stack like one of the default size, but the MPU needs the alignment of its own size. So we
 * describe the stack to the kernel ourselves: | stack | privileged stack | description |. */
#define PRIVILEGED (CONFIG_PRIVILEGED_STACK_SIZE + MPU_GUARD_ALIGN_AND_SIZE) /* Zephyr puts the guard below the full size */
static k_thread_stack_t *user_stack(size_t len) {
    struct k_object *object;
    struct k_heap *before = k_current_get()->resource_pool;
    k_thread_heap_assign(k_current_get(), &os_heap);
    object = k_object_create_dynamic_aligned(os_region_align(len), len + PRIVILEGED + sizeof(struct z_stack_data));
    k_current_get()->resource_pool = before;
    if (!object) return NULL;
    uint8_t *stack = object->name;
    memset(stack + len, 0xAA, PRIVILEGED); /* os_call_stack_unused() */
    struct z_stack_data *data = (struct z_stack_data *)(stack + len + PRIVILEGED);
    data->size = len, data->priv = stack + len;
    object->type = K_OBJ_THREAD_STACK_ELEMENT;
    object->data.stack_data = data;
    return (k_thread_stack_t *)stack;
}
static void user_entry(void *run, void *arg, void *unused) {
    ARG_UNUSED(unused);
    ((void (*)(void *))run)(arg);
}
bool os_task_create_confined(os_task_t **handle, void (*run)(void *), void *arg, const char *name, uint32_t stack, uint32_t priority,
                             const os_memory_t memory[OS_MAX_MEMORY]) {
    *handle = NULL;
    if (!stack || stack > HEAP_SIZE / 2) return false;
    for (uint32_t i = 0; i < OS_MAX_MEMORY; i++) {
        uint32_t size = memory[i].size;
        if (size && (size != os_region_size(size) || (uintptr_t)memory[i].start % os_region_align(size))) return false;
    }
    size_t len = K_THREAD_STACK_LEN(stack);
    os_task_t *t = os_calloc(1, sizeof *t);
    k_thread_stack_t *s = t ? user_stack(len) : NULL;
    if (!s) {
        os_free(t);
        return false;
    }
    t->stack = s, t->confined = true;
    k_sem_init(&t->wake, 0, 1);
    bool ok = k_mem_domain_init(&t->domain, 0, NULL) == 0;
    for (uint32_t i = 0; i < OS_MAX_MEMORY; i++) {
        struct k_mem_partition part = {.start = (uintptr_t)memory[i].start, .size = memory[i].size, .attr = K_MEM_PARTITION_P_RW_U_RW};
        if (part.size) ok = ok && k_mem_domain_add_partition(&t->domain, &part) == 0;
    }
    k_thread_create(&t->thread, s, len, user_entry, (void *)run, arg, NULL, K_PRIO_PREEMPT(10 - (int)priority), K_USER, K_FOREVER);
    ok = ok && k_mem_domain_add_thread(&t->domain, &t->thread) == 0;
    if (!ok) { /* never without protection */
        k_thread_abort(&t->thread);
        os_task_delete(t);
        return false;
    }
    t->thread.custom_data = t;
    t->thread.resource_pool = NULL; /* it cannot create kernel objects */
    k_thread_name_set(&t->thread, name);
    *handle = t;
    k_thread_start(&t->thread);
    return true;
}
uint32_t os_call_stack_unused(os_task_t *t) {
    const uint8_t *p = (const uint8_t *)t->thread.arch.priv_stack_start;
    uint32_t n = 0;
    while (n < CONFIG_PRIVILEGED_STACK_SIZE && p[n] == 0xAA) n++;
    return n;
}
bool os_task_kill(os_task_t *t) {
    bool outside;
    k_sched_lock();
    outside = os_task_finished(t) || t->thread.arch.mode & CONTROL_nPRIV_Msk; /* in user mode: not in a system call */
    if (outside) k_thread_abort(&t->thread);
    k_sched_unlock();
    return outside;
}
/* reason: K_ERR_*. esf: NULL if there is no usable stack frame, as after a task has left the secure state (BXNS). From k_sys_fatal_error_handler(). True: Zephyr shall end the current thread. */
bool os_zephyr_fault(unsigned int reason, const struct arch_esf *esf) {
    os_task_t *t = os_task_self();
    if (!t || !t->confined || !z_arm_thread_is_in_user_mode() || (esf ? esf->basic.xpsr & IPSR_ISR_Msk : !(SCB->ICSR & SCB_ICSR_RETTOBASE_Msk))) return false; /* or an interrupt handler */
    if (reason == K_ERR_STACK_CHK_FAIL) os_task_faulted(t, "stack overflow", 0, 0); /* there was no room to save pc */
    else os_task_faulted(t, "FAULT", esf ? esf->basic.pc : 0, esf ? esf->basic.lr : 0);
    return true;
}

/* sys_heap works without the kernel. It is in the same memory, in front. */
void *os_aligned_alloc(size_t align, size_t size) {
#ifndef AREA
    return allocate(align, size);
#else
    bool fits = align == size && !(size & (size - 1));
    void *p = fits && size >= LARGEST / 2 ? area_alloc(size) : NULL; /* small pieces leave the area to the large ones as long as possible */
    if (!p) p = allocate(align, size);
    return p || !fits ? p : area_alloc(size);
#endif
}
void os_pool_init(void *memory, uint32_t size) {
    struct sys_heap *heap = memory;
    sys_heap_init(heap, heap + 1, size - sizeof *heap);
}
void *os_pool_calloc(void *memory, size_t n, size_t size) {
    size_t total;
    if (__builtin_mul_overflow(n, size, &total) || !total) return NULL;
    void *p = sys_heap_aligned_alloc(memory, 8, total);
    if (p) memset(p, 0, total);
    return p;
}
void os_pool_free(void *memory, void *p) { if (p) sys_heap_free(memory, p); }
#endif
