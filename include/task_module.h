/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* A module that brings its own task. The firmware needs no knowledge of it: every module with an ID in this range has
 * the exports below, and firmware/tasks runs it as a task of its RTOS, FreeRTOS or Zephyr. */
#ifndef TASK_MODULE_H
#define TASK_MODULE_H
#include <stdbool.h>
#include <stdint.h>

#define MODULE_ID_TASKS     100u /* 100 to 199 */
#define MODULE_ID_TASKS_END 200u
#define MODULE_ID_LIBRARIES 1u   /* 1 to 99: modules without a task, which others use, such as mbedTLS */

/* A task can use one library: name it in module_needs (firmoire_abi.h), and get it with core->find_module() in init(). The library has
 * to be installed first. Then:
 *  - It belongs to this task alone. Another task that needs it has to wait until this one is removed.
 *  - It runs inside the task: with its stack, its heap and its busy_ms. Its init() is called before the task's, its deinit() after, each time the
 *    task starts, and its variables are new then. So whatever went wrong before, nothing of it is left.
 *  - A library that needs another one cannot be used.
 *  - A new version of the library is tested with the task. If the task fails with it, the older version comes back. */

/* init(), run() and deinit() of such a module are all called in its task, and nothing else ever calls into the module.
 *
 * Some firmware protects its memory (Zephyr, see port/zephyr/README.md). Then the task can write only to its stack, its own variables
 * and its heap, and read these and the flash. It cannot reach devices or disable interrupts. Every pointer that it passes to a
 * service must point there. If it does something else, or hangs, only this task is stopped. So write modules as if this was always so. */

/* What the task may use, besides the core services. Only from inside run(). */
typedef struct {
    uint32_t size; /* append-only */
    /* Waits; 0 only lets others run. False: the task shall end, so clean up and return from run() soon. Returns early
     * in that case. */
    bool (*sleep)(uint32_t ms);
    void (*led)(unsigned index, bool on); /* ignored if the board has fewer */

    /* Queues between tasks, also of different modules. Agree on an ID, the item and the length in a common header. The first
     * who opens a queue creates it; it lives until the last one has closed it, so its contents survive the update of one side.
     * NULL: no memory, too many queues, or it exists with another item size. */
    void *(*queue_open)(uint32_t id, uint32_t item_size, uint32_t length);
    void (*queue_close)(void *queue); /* the firmware does it for a task that has ended */
    /* Copy one item. Wait up to ms if the queue is full or empty; TASK_FOREVER: without limit. Waiting counts as sleeping.
     * False: not possible in that time, or the task shall end (then sleep() is false as well). A task that shall end gets no more
     * items: they stay for its successor. It can still send, without waiting. */
    bool (*queue_send)(void *queue, const void *item, uint32_t ms);
    bool (*queue_receive)(void *queue, void *item, uint32_t ms);

    bool (*temperature)(int32_t *milli_celsius); /* of the chip. False: there is no such sensor */
    /* The display. draw() copies a rectangle of RGB565 pixels, without gaps between the lines. */
    void (*draw)(int x, int y, int w, int h, const uint16_t *pixels);
    bool (*display)(int *width, int *height);    /* false: there is none, and draw() does nothing */

    /* The Ethernet port, for one task at a time: the first that asks has it until it ends. False: there is none, or another task has it. */
    bool (*ethernet)(uint8_t mac[6]);            /* its own address */
    bool (*cable)(void);                         /* connected? Ask every 200 ms or so */
    bool (*frame_send)(const void *frame, uint32_t size); /* up to 1514 bytes, without checksum. False: dropped */
    uint32_t (*frame_receive)(void *frame);      /* needs room for 1514 bytes. Size, or 0: nothing has arrived. Never waits */

    void (*works)(void); /* the task has done what it is for: see proof_ms. May be called again */

    /* Mutexes between tasks, also of different modules, for something that only one may use at a time. Agree on an ID in a common header.
     * The first who opens a mutex creates it. NULL: too many. The firmware closes it for a task that has ended.
     *  - Do not hold one for longer than busy_ms, asleep or not: after that the task counts as hanging. (Time in which it has to wait for another
     *    task that holds a mutex does not count, unless they wait for each other.)
     *  - While others wait, the owner has at least their priority. The next owner is the one with the highest priority that waits, and of several
     *    the first. */
    void *(*mutex_open)(uint32_t id);
    void (*mutex_close)(void *mutex); /* unlocks it, too */
    /* Waits up to ms; TASK_FOREVER: without limit. Waiting counts as sleeping. False: it is not yours, because it was not free in that time, the task shall
     * end (then this does not wait), or you have it already. */
    bool (*mutex_lock)(void *mutex, uint32_t ms);
    void (*mutex_unlock)(void *mutex); /* ignored if it is not yours. A task that shall end must still do it */
    /* Ask after mutex_lock(). True: an owner before you crashed, was stopped or ended without mutex_unlock(). What the mutex protects may be half
     * changed, so put it in order. The next mutex_unlock() ends this state. */
    bool (*mutex_abandoned)(void *mutex);
} task_services_t;

#define TASK_FOREVER UINT32_MAX

typedef struct {
    uint32_t size;
    uint32_t services; /* how much of task_services_t it uses: sizeof, or offsetof of the first field it can do without */
    const char *name;
    uint32_t stack;    /* bytes, 512 to 16384. An interrupt with FPU needs about 200 of them */
    uint32_t priority; /* 1 to 3 (highest). The firmware's own work is above */
    uint32_t busy_ms;  /* the longest time between two calls of sleep(). After that the task counts as hanging */
    /* The task. May return when its work is done. It must give back what it took from the core, and hold no mutex
     * then. The module's init() runs before, and deinit() afterwards. */
    void (*run)(const task_services_t *os);
    /* Since 2026-12; size tells whether it is there. How much the task takes from core->calloc() at most, in bytes, with what its library takes, and including some for
     * administration: 0, or 256 to 32768. A firmware that protects its memory gives it a heap of its own of that size. Without this field, or with 0,
     * calloc() returns NULL there. */
    uint32_t heap;
    /* Since the service works(). How long the task may take until it calls works(), up to 30000 ms. If it does not, or returns from run() before, the new version is given up
     * and the older one comes back: of the task, or of its library, whichever is new. Only asked if there is an older version. All other
     * tasks run then, so it may need them. 0, or without this field: a version is good if its task runs for a second. */
    uint32_t proof_ms;
} task_module_t;
#endif
