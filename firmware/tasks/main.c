/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Tasks that arrive as modules: they are added, replaced and removed while the RTOS and the other tasks go on. Which RTOS: see include/osal.h.
 * This firmware knows none of them (include/task_module.h). Commands come from tools/update.py.
 * With OS_PROTECTS, they run without privileges: whatever one of them does, the others and the firmware go on, without a reset. */
#include <string.h>
#include "board.h"
#include "osal.h"
#include "firmoire_loader.h"
#include "firmoire_update.h"
#include "task_module.h"
#if defined BOARD_HAS_LCD || defined BOARD_HAS_LCD_MEMORY
#include "lcd.h"
#define HAS_DISPLAY 1
#endif

#ifdef BOARD_HAS_ETHERNET
#include "../../port/common/eth.h"
#endif

#define MAX_TASKS 8u
#define MAX_LIBRARIES 4u
#define PROOF_MS  1000u /* a task must run that long before it is confirmed */
#define MAX_PROOF_MS 30000u /* and may take that long to report success, if it wants to. tools/update.py waits 90 s for two attempts */
#define MAX_QUEUES 8u
#define MAX_QUEUE_BYTES 4096u
#define MAX_MUTEXES 8u
#define HOST_PRIO 4     /* above all modules, so that none of them can keep it from working */

/* The host holds the console while the loader or the receiver may print, but not while it waits for a task: that
 * one may want to print as well. */
static void *console;
static void console_lock(void) { os_mutex_lock(console); }
static void console_unlock(void) { os_mutex_unlock(console); }

/* Which modules crashed or hung since power-on. One that was confirmed long ago and keeps failing must not take the whole
 * device with it: after some resets the firmware goes on without it. */
#define MAX_TROUBLE (MAX_TASKS + MAX_LIBRARIES)
#define TROUBLE_MAGIC 0x7A5C0002u
#define MAX_CRASHES 3u
static BOARD_KEPT struct {
    uint32_t magic;
    struct { uint32_t id, version, crashes; } of[MAX_TROUBLE];
} trouble;
static uint32_t crashes(uint32_t id, uint32_t version) {
    for (uint32_t i = 0; i < MAX_TROUBLE; i++)
        if (trouble.of[i].id == id && trouble.of[i].version == version) return trouble.of[i].crashes;
    return 0;
}
static void count_crash(uint32_t id, uint32_t version) {
    uint32_t at = 0; /* its own entry, or the one with the fewest crashes */
    for (uint32_t i = 0; i < MAX_TROUBLE; i++) {
        if (trouble.of[i].id == id) { at = i; break; }
        if (trouble.of[i].crashes < trouble.of[at].crashes) at = i;
    }
    uint32_t before = crashes(id, version);
    trouble.of[at].id = id, trouble.of[at].version = version, trouble.of[at].crashes = before + 1;
}

static _Noreturn void die(const char *why, const char *name) {
    os_critical_enter();
    kprintf("\napp: %s: %s, resetting\n", name, why);
    board_reset(); /* counts as a failed start if a module is not confirmed yet */
}
/* --- libraries: modules that tasks use --- */
/* There is one copy of a library's variables, and what it allocates is in the heap of the task that calls it. So two tasks cannot share it:
 * if one of them failed, the other would be left with a damaged library. It belongs to one task, which also runs its init(). */
struct hosted;
typedef struct {
    uint32_t id, version; /* id 0: free */
    const module_entry_t *entry;
    uint32_t ram, ram_size;
    struct hosted *user;
    bool proven; /* or on trial: its task has to run with it first */
} library_t;
static library_t libraries[MAX_LIBRARIES];
static library_t *find_library(uint32_t id) {
    for (uint32_t i = 0; i < MAX_LIBRARIES; i++)
        if (libraries[i].id == id) return &libraries[i];
    return NULL;
}
static bool is_task(uint32_t id) { return id >= MODULE_ID_TASKS && id < MODULE_ID_TASKS_END; }
static bool is_library(uint32_t id) { return id >= MODULE_ID_LIBRARIES && id < MODULE_ID_TASKS; }

/* --- tasks from modules --- */
typedef struct hosted {
    uint32_t id, version; /* id 0: free */
    const module_entry_t *entry;
    task_module_t task; /* a copy, which the module cannot change */
    char name[16];
    os_task_t *handle;
    void *heap;
    library_t *library;
    volatile bool stop, slept, ended;
    volatile bool started;  /* init() has returned */
    volatile bool reported; /* it has called works() */
    bool on_trial;          /* until then: see settle() */
    uint32_t begin;
    volatile int result;    /* this */
    volatile uint32_t awake_from; /* when it goes on after its last sleep() */
    const char *volatile failed;  /* NULL: no. Its task has ended, or will as soon as it leaves a service */
    volatile uint32_t pc, lr;     /* of a fault */
    volatile uint32_t priority;   /* the one of the task, or a higher one while others wait for its mutex */
    volatile bool adjust;         /* that has changed */
    struct shared_mutex *waits_for; /* with mutexes_lock */
    uint32_t waits_since;
} hosted_t;
static hosted_t hosted[MAX_TASKS];

static hosted_t *find(uint32_t id) {
    for (uint32_t i = 0; i < MAX_TASKS; i++)
        if (hosted[i].id == id) return &hosted[i];
    return NULL;
}
static hosted_t *myself(void) {
    os_task_t *me = os_task_self();
    for (uint32_t i = 0; i < MAX_TASKS; i++)
        if (hosted[i].id && hosted[i].handle == me) return &hosted[i];
    return NULL;
}
/* Also called by the fault handler, with the module that pc is in. A task and its library run as one: a library on trial is to blame for
 * everything, and a proven one for nothing, because the task may have damaged it. */
void board_fault_in_module(uint32_t id, uint32_t version) {
    library_t *l = is_library(id) ? find_library(id) : NULL;
    hosted_t *h = l ? l->user : find(id);
    if (h && h->library) {
        bool task = h->library->proven;
        id = task ? h->id : h->library->id;
        version = task ? h->version : h->library->version;
    }
    count_crash(id, version);
}
static _Noreturn void die_of(const hosted_t *h, const char *why) {
    board_fault_in_module(h->id, h->version);
    die(why, h->name);
}
/* Something is wrong with this task. If possible, only that one ends: see bury(). */
static void fail(hosted_t *h, const char *why) {
#ifdef OS_PROTECTS
    if (!h->failed) h->failed = why;
    h->stop = true;
    if (!os_task_kill(h->handle)) os_wake(h->handle); /* os_called() ends it, or the next call here does */
#else
    die_of(h, why);
#endif
}
static bool dead(const hosted_t *h) { return h->failed && os_task_finished(h->handle); }
_Noreturn void os_failed(const char *why, os_task_t *task) {
    for (uint32_t i = 0; task && i < MAX_TASKS; i++)
        if (hosted[i].id && hosted[i].handle == task) die_of(&hosted[i], why);
    die(why, "app");
}
static bool task_sleep(uint32_t time) {
    hosted_t *h = myself();
    if (!h) die("sleep() from outside a task", "app");
    if (time > INT32_MAX / 2) time = INT32_MAX / 2; /* 12 days. check_all() adds busy_ms, and that must not overflow */
    h->awake_from = os_ms() + time;
    h->slept = true;
    if (h->stop) {
        os_sleep(1); /* one that goes on nevertheless must not take the CPU from the others */
    } else if (!time) {
        os_sleep(0);
    } else {
        os_wait(time); /* leave() wakes it */
    }
    return !h->stop;
}
static void task_led(unsigned index, bool on) {
#ifdef BOARD_HAS_LED
    board_led(index, on);
#else
    (void)index, (void)on;
#endif
}
/* May the calling task access this memory? If not, it is at fault. */
static bool may_use(const void *p, size_t size, bool write) {
#ifdef OS_PROTECTS
    if (write ? os_may_write(p, size) : os_may_read(p, size)) return true;
    hosted_t *h = myself();
    if (h && !h->failed) h->failed = "gives a bad pointer to a service";
    return false;
#else
    (void)p, (void)size, (void)write;
    return true;
#endif
}

/* --- queues --- */
#define SLICE_MS 50u /* a waiting task looks that often whether it shall end */
typedef struct {
    void *handle; /* NULL: free */
    uint32_t id, item_size, users; /* users: one bit for each entry of hosted[] */
} shared_queue_t;
static shared_queue_t queues[MAX_QUEUES];
static void *queues_lock;

static void queue_leave(shared_queue_t *q, uint32_t user) { /* with the lock */
    if (!q->handle || !(q->users & user)) return;
    q->users &= ~user;
    if (q->users) return;
    os_queue_destroy(q->handle);
    q->handle = NULL;
}
static bool is_queue(const shared_queue_t *q) { /* it comes from a module */
    for (uint32_t i = 0; i < MAX_QUEUES; i++)
        if (q == &queues[i]) return true;
    return false;
}
static uint32_t my_bit(void) {
    hosted_t *h = myself();
    return h ? 1u << (h - hosted) : 0;
}
static void *task_queue_open(uint32_t id, uint32_t item_size, uint32_t length) {
    uint32_t me = my_bit();
    if (!me || !item_size || !length || item_size > MAX_QUEUE_BYTES || length > MAX_QUEUE_BYTES / item_size) return NULL;
    shared_queue_t *q = NULL, *empty = NULL;
    os_mutex_lock(queues_lock);
    for (uint32_t i = 0; i < MAX_QUEUES; i++) {
        if (!queues[i].handle) empty = &queues[i];
        else if (queues[i].id == id) q = &queues[i];
    }
    if (q && q->item_size != item_size) {
        q = NULL;
    } else if (q) {
        q->users |= me;
    } else if (empty) {
        void *handle = os_queue_create(length, item_size);
        if (handle) *(q = empty) = (shared_queue_t){.handle = handle, .id = id, .item_size = item_size, .users = me};
    }
    os_mutex_unlock(queues_lock);
    return q;
}
static void task_queue_close(void *queue) {
    if (!is_queue(queue)) return;
    os_mutex_lock(queues_lock);
    queue_leave(queue, my_bit());
    os_mutex_unlock(queues_lock);
}
static bool transfer(shared_queue_t *q, const void *out, void *in, uint32_t time) {
    hosted_t *h = myself();
    if (!h || !is_queue(q) || !(q->users & my_bit()) || !may_use(out ? out : in, q->item_size, !out)) return false;
    bool done = false;
    for (uint32_t begin = os_ms();;) {
        uint32_t left = time == TASK_FOREVER ? SLICE_MS : time - (os_ms() - begin);
        if (time != TASK_FOREVER && os_ms() - begin >= time) left = 0;
        if (left > SLICE_MS) left = SLICE_MS;
        if (h->stop) left = 0;
        if (h->stop && in) break;
        if (left) h->awake_from = os_ms() + left, h->slept = true;
        done = out ? os_queue_send(q->handle, out, left) : os_queue_receive(q->handle, in, left);
        if (left) h->awake_from = os_ms(); /* perhaps earlier than planned */
        if (done || !left) break;
    }
    return done;
}

/* --- mutexes --- */
/* Not those of the RTOS: they could not be freed when their owner has failed, nor say so to the next one. */
typedef struct shared_mutex {
    uint32_t id, users; /* free without users, unless abandoned: whoever opens it next must know. That one is only forgotten if there is no other */
    hosted_t *owner;
    uint32_t since;     /* the owner has it */
    bool abandoned;
} shared_mutex_t;
static shared_mutex_t mutexes[MAX_MUTEXES];
static void *mutexes_lock; /* for all of this. Held only briefly */

static bool is_mutex(const shared_mutex_t *m) { /* it comes from a module */
    for (uint32_t i = 0; i < MAX_MUTEXES; i++)
        if (m == &mutexes[i]) return true;
    return false;
}
/* With the lock: whoever holds a mutex gets the priority of those who wait for it, also through several mutexes. Raising works at once. A task goes
 * back to its own priority when it leaves its current or next service: see follow_priority(). */
static void inherit(void) {
    uint32_t wanted[MAX_TASKS];
    for (uint32_t i = 0; i < MAX_TASKS; i++) wanted[i] = hosted[i].task.priority;
    for (bool more = true; more;) {
        more = false;
        for (uint32_t i = 0; i < MAX_TASKS; i++) {
            const hosted_t *h = &hosted[i];
            if (!h->id || h->failed || !h->waits_for || !h->waits_for->owner) continue;
            uint32_t *owner = &wanted[h->waits_for->owner - hosted];
            if (*owner < wanted[i]) *owner = wanted[i], more = true;
        }
    }
    for (uint32_t i = 0; i < MAX_TASKS; i++) {
        hosted_t *h = &hosted[i];
        if (!h->id || h->failed || h->ended || h->priority == wanted[i]) continue;
        bool up = wanted[i] > h->priority;
        h->priority = wanted[i];
        h->adjust = true;
        if (up) os_task_raise(h->handle, wanted[i]);
    }
}
/* At the end of a service, when the task holds no mutex of the RTOS: with those, the RTOS changes priorities itself. */
static void follow_priority(hosted_t *h) {
    while (h->adjust) {
        h->adjust = false;
        os_task_priority(h->priority);
    }
}
static void pass_on(shared_mutex_t *m, bool abandoned) { /* with the lock */
    hosted_t *next = NULL;
    for (uint32_t i = 0; i < MAX_TASKS; i++) {
        hosted_t *h = &hosted[i];
        if (!h->id || h->failed || h->waits_for != m) continue;
        if (!next || h->priority > next->priority || (h->priority == next->priority && (int32_t)(h->waits_since - next->waits_since) < 0)) next = h;
    }
    m->abandoned = abandoned;
    m->owner = next;
    m->since = os_ms();
    if (next) {
        next->waits_for = NULL;
        os_wake(next->handle);
    }
    inherit();
}
static void abandon_mutexes(const hosted_t *h) { /* with the lock */
    for (uint32_t i = 0; i < MAX_MUTEXES; i++)
        if (mutexes[i].owner == h) pass_on(&mutexes[i], true);
}
static void *task_mutex_open(uint32_t id) {
    uint32_t me = my_bit();
    shared_mutex_t *m = NULL;
    os_mutex_lock(mutexes_lock);
    for (uint32_t i = 0; i < MAX_MUTEXES; i++)
        if ((mutexes[i].users || mutexes[i].abandoned) && mutexes[i].id == id) m = &mutexes[i];
    for (uint32_t i = 0; !m && i < MAX_MUTEXES; i++)
        if (!mutexes[i].users && !mutexes[i].abandoned) *(m = &mutexes[i]) = (shared_mutex_t){.id = id};
    for (uint32_t i = 0; !m && i < MAX_MUTEXES; i++)
        if (!mutexes[i].users) *(m = &mutexes[i]) = (shared_mutex_t){.id = id};
    if (m) m->users |= me;
    os_mutex_unlock(mutexes_lock);
    return m;
}
static void task_mutex_unlock(shared_mutex_t *m, bool close) {
    hosted_t *h = myself();
    if (!is_mutex(m)) return;
    os_mutex_lock(mutexes_lock);
    if (m->owner == h) pass_on(m, false);
    if (close) m->users &= ~my_bit();
    os_mutex_unlock(mutexes_lock);
}
static bool task_mutex_lock(shared_mutex_t *m, uint32_t time) {
    hosted_t *h = myself();
    if (!is_mutex(m)) return false;
    uint32_t begin = os_ms();
    os_mutex_lock(mutexes_lock);
    bool mine = (m->users & my_bit()) && !m->owner;
    if (mine) {
        m->owner = h, m->since = begin;
    } else if ((m->users & my_bit()) && m->owner != h && time && !h->stop) {
        h->waits_for = m, h->waits_since = begin;
        inherit();
    }
    bool waiting = h->waits_for;
    os_mutex_unlock(mutexes_lock);
    if (!waiting) return mine;
    while (waiting) {
        uint32_t passed = os_ms() - begin, left = time == TASK_FOREVER ? SLICE_MS : passed < time ? time - passed : 0;
        if (left > SLICE_MS) left = SLICE_MS;
        if (h->stop) left = 0;
        if (left) {
            h->awake_from = os_ms() + left, h->slept = true;
            os_wait(left); /* pass_on() wakes it */
            h->awake_from = os_ms();
        }
        os_mutex_lock(mutexes_lock);
        if (h->waits_for && !left) {
            h->waits_for = NULL;
            inherit();
        }
        waiting = h->waits_for;
        mine = m->owner == h;
        os_mutex_unlock(mutexes_lock);
    }
    if (mine) os_wait(0); /* it may have been woken after it had stopped waiting: that must not shorten the next sleep() */
    return mine;
}
static bool task_mutex_abandoned(const shared_mutex_t *m) { return is_mutex(m) && (m->users & my_bit()) && m->abandoned; }

/* --- devices, for one task at a time --- */
static void *devices;
static bool task_temperature(int32_t *milli_celsius) {
    if (!may_use(milli_celsius, sizeof *milli_celsius, true)) return false;
#ifdef BOARD_HAS_TEMPERATURE
    os_mutex_lock(devices);
    bool ok = board_temperature(milli_celsius);
    os_mutex_unlock(devices);
    return ok;
#elif defined BOARD_SIMULATED
    *milli_celsius = 20000 + (int32_t)(os_ms() / 100 % 100) * 50;
    return true;
#else
    (void)milli_celsius;
    return false;
#endif
}
#ifdef BOARD_HAS_LCD
static uint16_t *frame;
#endif
static bool display_size(int *width, int *height) {
#ifdef HAS_DISPLAY
    *width = LCD_WIDTH, *height = LCD_HEIGHT;
    return true;
#elif defined BOARD_SIMULATED /* so that the drawing code runs */
    *width = 320, *height = 240;
    return true;
#else
    (void)width, (void)height;
    return false;
#endif
}
static bool task_display(int *width, int *height) {
    return may_use(width, sizeof *width, true) && may_use(height, sizeof *height, true) && display_size(width, height);
}
static void task_draw(int x, int y, int w, int h, const uint16_t *p) {
    int width, height;
    if (!display_size(&width, &height) || x < 0 || y < 0 || w <= 0 || h <= 0 || w > width - x || h > height - y) return;
    if (!may_use(p, (size_t)w * (size_t)h * 2, false)) return;
    os_mutex_lock(devices);
#if defined BOARD_HAS_LCD_MEMORY
    lcd_draw(x, y, w, h, p);
#elif defined BOARD_HAS_LCD
    for (; frame && h > 0; h--, y++, p += w) memcpy(frame + y * LCD_WIDTH + x, p, (size_t)w * 2);
#else
    (void)p;
#endif
    os_mutex_unlock(devices);
}

/* The Ethernet port. Frames are copied, so the controller never touches the memory of a task. */
#define FRAME_SIZE 1514u /* include/task_module.h */
#ifdef BOARD_HAS_ETHERNET
_Static_assert(ETH_FRAME == FRAME_SIZE, "modules rely on it");
#endif
static hosted_t *ethernet_user;
static bool task_ethernet(uint8_t *address) {
    if (!may_use(address, 6, true)) return false;
#ifdef BOARD_HAS_ETHERNET
    static uint8_t mac[6];
    static bool ready;
    hosted_t *h = myself();
    os_mutex_lock(devices);
    bool ok = !ethernet_user || ethernet_user == h;
    if (ok && !ready) ok = ready = eth_init(mac);
    if (ok) ethernet_user = h;
    os_mutex_unlock(devices);
    if (ok) memcpy(address, mac, sizeof mac);
    return ok;
#else
    return false;
#endif
}
static bool has_ethernet(void) { return ethernet_user && ethernet_user == myself(); }
static bool task_cable(void) {
#ifdef BOARD_HAS_ETHERNET
    return has_ethernet() && eth_link();
#else
    return has_ethernet();
#endif
}
static bool task_frame_send(const void *frame, uint32_t size) {
    bool allowed = size && size <= FRAME_SIZE && may_use(frame, size, false);
#ifdef BOARD_HAS_ETHERNET
    return allowed && has_ethernet() && eth_transmit(frame, size);
#else
    return allowed && false;
#endif
}
static uint32_t task_frame_receive(void *frame) {
    bool allowed = may_use(frame, FRAME_SIZE, true);
#ifdef BOARD_HAS_ETHERNET
    return allowed && has_ethernet() ? eth_receive(frame) : 0;
#else
    return allowed && 0;
#endif
}

/* --- core services --- */
static bool printable(char c) { return (uint8_t)c >= 32 && c != 127; }
static void task_log(const char *m) {
    hosted_t *h = myself();
    if (!h) return;
    os_mutex_lock(console);
    /* The text could have no end: take it in pieces that cannot cross the border of a memory region. And it must stay in its line: the
     * lines that begin with @ are for tools/update.py, and no module may invent one. */
    kprintf("%s: ", h->name);
    for (uint32_t n = 0, more = 1; more && n < 256;) {
        char part[33];
        uint32_t size = 32 - (uintptr_t)(m + n) % 32, i;
        if (!may_use(m + n, size, false)) break;
        for (i = 0; i < size && m[n + i]; i++) part[i] = printable(m[n + i]) ? m[n + i] : ' ';
        part[i] = 0;
        kprintf("%s", part);
        more = i == size;
        n += size;
    }
    kprintf("\n");
    os_mutex_unlock(console);
}
static int task_entropy(void *buf, size_t len) {
#ifdef BOARD_HAS_TRNG
    if (!may_use(buf, len, true)) return -1;
    for (uint8_t *p = buf; len;) {
        size_t n = len < 32 ? len : 32;
        os_mutex_lock(devices); /* several tasks may ask. Not a critical section: the driver may wait for an interrupt */
        bool ok = board_entropy(p, n);
        os_mutex_unlock(devices);
        if (!ok) return -1;
        p += n, len -= n;
    }
    return 0;
#elif defined BOARD_SIMULATED /* NOT random: only so that modules which need random numbers can be tested in QEMU */
    static uint32_t state = 1;
    if (!may_use(buf, len, true)) return -1;
    for (size_t i = 0; i < len; i++) ((uint8_t *)buf)[i] = (uint8_t)((state = state * 1664525 + 1013904223) >> 24);
    return 0;
#else
    (void)buf, (void)len;
    return -1;
#endif
}

/* --- from a task into the firmware --- */
/* Every service is a number here, and the modules get small functions that pass it on. With OS_PROTECTS, these run without
 * privileges: they must not touch any variable of the firmware. */
enum { STARTED, ENDED, HEAP, LIBRARY, LOG, UPTIME, ENTROPY, FIND, SLEEP, LED, OPEN, CLOSE, SEND, RECEIVE, TEMPERATURE, DRAW, DISPLAY,
       ETHERNET, CABLE, FRAME_SEND, FRAME_RECEIVE, WORKS, MUTEX_OPEN, MUTEX_CLOSE, MUTEX_LOCK, MUTEX_UNLOCK, MUTEX_ABANDONED };

uintptr_t os_called(uint32_t what, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uintptr_t e);
uintptr_t os_called(uint32_t what, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uintptr_t e) {
    hosted_t *h = myself();
    uintptr_t r = 0;
    if (!h) die("a service was called from outside a task", "app");
    if (!h->failed) switch (what) {
    case STARTED:
        h->result = (int)a;
        if (b && !h->failed) h->failed = "init() of its library reports an error";
        h->started = true;
        h->awake_from = os_ms();
        if (h->result) os_task_finish(); /* module_enter() deletes it */
        break;
    case ENDED:
        if (!h->started) { /* not from us, then: module_enter() would wait for STARTED for ever */
            h->failed = "ends before it has started";
            break;
        }
        os_mutex_lock(mutexes_lock);
        abandon_mutexes(h);
        os_mutex_unlock(mutexes_lock);
        h->ended = true;
        os_task_finish(); /* leave() deletes it, so that its memory is free at once */
    case HEAP: r = (uintptr_t)h->heap; break;
    case LIBRARY: r = h->library ? (uintptr_t)h->library->entry : 0; break;
    case LOG: task_log((const char *)a); break;
    case UPTIME: r = os_ms(); break;
    case ENTROPY: r = (uintptr_t)task_entropy((void *)a, b); break;
    case FIND: r = h->library && h->library->id == a ? (uintptr_t)module_find(a, b) : 0; break; /* no other would work */
    case SLEEP: r = task_sleep(a); break;
    case LED: task_led(a, b); break;
    case OPEN: r = (uintptr_t)task_queue_open(a, b, c); break;
    case CLOSE: task_queue_close((void *)a); break;
    case SEND: r = transfer((shared_queue_t *)a, (const void *)b, NULL, c); break;
    case RECEIVE: r = transfer((shared_queue_t *)a, NULL, (void *)b, c); break;
    case TEMPERATURE: r = task_temperature((int32_t *)a); break;
    case DRAW: task_draw((int)a, (int)b, (int)c, (int)d, (const uint16_t *)e); break;
    case DISPLAY: r = task_display((int *)a, (int *)b); break;
    case ETHERNET: r = task_ethernet((uint8_t *)a); break;
    case CABLE: r = task_cable(); break;
    case FRAME_SEND: r = task_frame_send((const void *)a, b); break;
    case FRAME_RECEIVE: r = task_frame_receive((void *)a); break;
    case WORKS: h->reported = true; break;
    case MUTEX_OPEN: r = (uintptr_t)task_mutex_open(a); break;
    case MUTEX_CLOSE: task_mutex_unlock((shared_mutex_t *)a, true); break;
    case MUTEX_LOCK: r = task_mutex_lock((shared_mutex_t *)a, b); break;
    case MUTEX_UNLOCK: task_mutex_unlock((shared_mutex_t *)a, false); break;
    case MUTEX_ABANDONED: r = task_mutex_abandoned((const shared_mutex_t *)a); break;
    default: h->failed = "calls a service that does not exist";
    }
    if (h->failed) os_task_finish(); /* it holds nothing of the firmware now. check_mutexes() frees the shared mutexes */
    follow_priority(h);
    return r;
}
#ifdef OS_PROTECTS
#define call os_call
#else
#define call os_called /* the same, directly */
#endif
#define P(p) ((uintptr_t)(p))
static bool do_sleep(uint32_t ms) { return call(SLEEP, ms, 0, 0, 0, 0); }
static void do_led(unsigned index, bool on) { call(LED, index, on, 0, 0, 0); }
static void *do_open(uint32_t id, uint32_t size, uint32_t length) { return (void *)call(OPEN, id, size, length, 0, 0); }
static void do_close(void *q) { call(CLOSE, P(q), 0, 0, 0, 0); }
static bool do_send(void *q, const void *item, uint32_t ms) { return call(SEND, P(q), P(item), ms, 0, 0); }
static bool do_receive(void *q, void *item, uint32_t ms) { return call(RECEIVE, P(q), P(item), ms, 0, 0); }
static bool do_temperature(int32_t *t) { return call(TEMPERATURE, P(t), 0, 0, 0, 0); }
static void do_draw(int x, int y, int w, int h, const uint16_t *p) { call(DRAW, (uintptr_t)x, (uintptr_t)y, (uintptr_t)w, (uintptr_t)h, P(p)); }
static bool do_display(int *w, int *h) { return call(DISPLAY, P(w), P(h), 0, 0, 0); }
static bool do_ethernet(uint8_t mac[6]) { return call(ETHERNET, P(mac), 0, 0, 0, 0); }
static bool do_cable(void) { return call(CABLE, 0, 0, 0, 0, 0); }
static bool do_frame_send(const void *frame, uint32_t size) { return call(FRAME_SEND, P(frame), size, 0, 0, 0); }
static uint32_t do_frame_receive(void *frame) { return call(FRAME_RECEIVE, P(frame), 0, 0, 0, 0); }
static void do_works(void) { call(WORKS, 0, 0, 0, 0, 0); }
static void *do_mutex_open(uint32_t id) { return (void *)call(MUTEX_OPEN, id, 0, 0, 0, 0); }
static void do_mutex_close(void *m) { call(MUTEX_CLOSE, P(m), 0, 0, 0, 0); }
static bool do_mutex_lock(void *m, uint32_t ms) { return call(MUTEX_LOCK, P(m), ms, 0, 0, 0); }
static void do_mutex_unlock(void *m) { call(MUTEX_UNLOCK, P(m), 0, 0, 0, 0); }
static bool do_mutex_abandoned(void *m) { return call(MUTEX_ABANDONED, P(m), 0, 0, 0, 0); }
static const task_services_t services = {
    .size = sizeof services, .sleep = do_sleep, .led = do_led,
    .queue_open = do_open, .queue_close = do_close, .queue_send = do_send, .queue_receive = do_receive,
    .temperature = do_temperature, .draw = do_draw, .display = do_display,
    .ethernet = do_ethernet, .cable = do_cable, .frame_send = do_frame_send, .frame_receive = do_frame_receive,
    .works = do_works,
    .mutex_open = do_mutex_open, .mutex_close = do_mutex_close, .mutex_lock = do_mutex_lock, .mutex_unlock = do_mutex_unlock,
    .mutex_abandoned = do_mutex_abandoned,
};

static void do_log(const char *m) { call(LOG, P(m), 0, 0, 0, 0); }
#ifdef OS_PROTECTS
static void *do_calloc(size_t n, size_t size) {
    void *heap = (void *)call(HEAP, 0, 0, 0, 0, 0);
    return heap ? os_pool_calloc(heap, n, size) : NULL;
}
static void do_free(void *p) { if (p) os_pool_free((void *)call(HEAP, 0, 0, 0, 0, 0), p); }
#else
#define do_calloc os_calloc
#define do_free   os_free
#endif
/* Nobody but its own task ever calls into a module or its library, so there is nothing to lock out. */
static void *do_mutex_create(void) { return (void *)&services; }
static void do_nothing(void *mutex) { (void)mutex; }
static uint32_t do_uptime(void) { return call(UPTIME, 0, 0, 0, 0, 0); }
/* There is no clock. The date of this firmware (2026-12-26) at least refuses certificates that had expired by then. */
static int64_t do_time(void) { return 1798243200; }
static int do_entropy(void *buf, size_t len) { return (int)call(ENTROPY, P(buf), len, 0, 0, 0); }
static const void *do_find(uint32_t id, uint32_t version) { return (const void *)call(FIND, id, version, 0, 0, 0); }
static const core_api_t api = {
    .size = sizeof api, .log = do_log, .calloc = do_calloc, .free = do_free,
    .mutex_create = do_mutex_create, .mutex_destroy = do_nothing, .mutex_lock = do_nothing, .mutex_unlock = do_nothing,
    .uptime_ms = do_uptime, .unix_time = do_time, .entropy = do_entropy, .find_module = do_find,
};
/* The whole life of a module. */
static void body(void *arg) {
    const module_entry_t *entry = arg, *library = (const module_entry_t *)call(LIBRARY, 0, 0, 0, 0, 0);
    int r = library ? library->init(&api) : 0;
    if (r) call(STARTED, (uintptr_t)r, 1, 0, 0, 0); /* does not return */
    call(STARTED, (uintptr_t)entry->init(&api), 0, 0, 0, 0);
    ((const task_module_t *)entry->exports)->run(&services);
    entry->deinit();
    if (library) library->deinit();
    call(ENDED, 0, 0, 0, 0, 0);
}
/* A library is tried out alone, before a task gets it. */
static void rehearsal(void *arg) {
    const module_entry_t *entry = arg;
    call(STARTED, (uintptr_t)entry->init(&api), 0, 0, 0, 0);
    entry->deinit();
    call(ENDED, 0, 0, 0, 0, 0);
}

/* --- the host --- */
/* A task with a higher priority that keeps this one from running. NULL: none. */
static hosted_t *blocker(const hosted_t *h) {
    hosted_t *found = NULL;
    for (uint32_t i = 0; os_task_ready(h->handle) && i < MAX_TASKS; i++) {
        hosted_t *k = &hosted[i];
        if (k->id && !k->failed && k->priority > (found ? found->priority : h->priority) && os_task_ready(k->handle)) found = k;
    }
    return found;
}
/* Does it wait for another task's mutex? Not if that one, perhaps through others, waits for this one: a deadlock. With the lock */
static bool waits_for_other(const hosted_t *h) {
    const hosted_t *at = h;
    for (uint32_t i = 0; i < MAX_TASKS && at->waits_for && at->waits_for->owner; i++) {
        at = at->waits_for->owner;
        if (at == h) return false;
    }
    return at != h;
}
/* Frees the mutexes of tasks that have failed, and finds those that hold one for too long. That also ends a deadlock. */
static void check_mutexes(void) {
    static uint32_t last;
    uint32_t now = os_ms(), passed = now - last;
    hosted_t *guilty = NULL;
    last = now;
    os_mutex_lock(mutexes_lock);
    for (uint32_t i = 0; i < MAX_MUTEXES; i++) {
        shared_mutex_t *m = &mutexes[i];
        const hosted_t *h = m->owner;
        if (!h) continue;
        if (h->failed) {
            if (dead(h)) pass_on(m, true);
        } else if (waits_for_other(h) || blocker(h)) {
            m->since += passed; /* not its fault. The other one has a limit, too */
        } else if (!guilty && (int32_t)(now - m->since - h->task.busy_ms) > 0) {
            guilty = m->owner;
        }
    }
    for (uint32_t i = 0; guilty && i < MAX_MUTEXES; i++) mutexes[i].since = now; /* the others may have had to wait for it */
    os_mutex_unlock(mutexes_lock);
    if (guilty) fail(guilty, "holds a mutex for too long");
}
static void check_all(void) {
    for (uint32_t i = 0; i < MAX_TASKS; i++) {
        hosted_t *h = &hosted[i];
        if (!h->id || h->ended) continue;
        if (h->failed) {
            if (!dead(h)) fail(h, h->failed); /* it was inside a service */
            continue;
        }
        if ((int32_t)(os_ms() - h->awake_from - h->task.busy_ms) <= 0) continue;
        /* If it could run, but does not get to it, then one with a higher priority is to blame. */
        hosted_t *other = blocker(h);
        fail(other ? other : h, "hangs");
        for (uint32_t k = 0; k < MAX_TASKS; k++) /* the others had to wait for it */
            if (hosted[k].id && (int32_t)(os_ms() - hosted[k].awake_from) > 0) hosted[k].awake_from = os_ms();
    }
    check_mutexes();
}
/* The caller holds the console. */
static void wait_ms(uint32_t time) {
    console_unlock();
    for (uint32_t begin = os_ms(); os_ms() - begin < time;) {
        board_watchdog_feed();
        check_all();
        os_sleep(1);
    }
    console_lock();
}
/* Gives back everything of a task that has ended. */
static void release(hosted_t *h) {
    os_mutex_lock(queues_lock);
    for (uint32_t i = 0; i < MAX_QUEUES; i++) queue_leave(&queues[i], 1u << (h - hosted));
    os_mutex_unlock(queues_lock);
    os_mutex_lock(mutexes_lock);
    abandon_mutexes(h);
    for (uint32_t i = 0; i < MAX_MUTEXES; i++) mutexes[i].users &= ~(1u << (h - hosted));
    os_mutex_unlock(mutexes_lock);
    os_task_delete(h->handle);
    os_free(h->heap);
    if (h->library) h->library->user = NULL;
    if (ethernet_user == h) ethernet_user = NULL;
    h->id = 0;
}
static library_t *suspect; /* a library on trial, with which a task has failed */
/* The same for one that failed. The caller holds the console. */
static void bury(hosted_t *h) {
    uint32_t id = h->id, version, offset;
    kprintf("app: %s: %s, stopped", h->name, h->failed);
    if (h->pc) kprintf(" (pc %x lr %x)", h->pc, h->lr);
    kprintf("\n");
    if (h->pc && (module_at(h->pc, &id, &version, &offset))) kprintf("app: pc is in module %u v%u, offset %x\n", id, version, offset);
    else if (h->pc && module_at(h->lr & ~1u, &id, &version, &offset)) kprintf("app: lr is in module %u v%u, offset %x\n", id, version, offset);
    else if (h->pc) kprintf("app: pc is in the firmware, so the cause was probably just before\n"); /* late: see os_call() */
    if (crash_last() && crash_last()->task == h->handle) crash_print(); /* not if it hangs, for example, or if yet another task has crashed since */
    board_fault_in_module(h->id, h->version);
    if (h->library && !h->library->proven) suspect = h->library;
    id = h->id;
    release(h);
    if (module_running_version(id, &version) && !module_stop(id)) die("cannot be stopped", "app");
}
#ifdef OS_PROTECTS
void os_task_faulted(os_task_t *task, const char *why, uint32_t pc, uint32_t lr) {
    for (uint32_t i = 0; i < MAX_TASKS; i++) {
        if (!hosted[i].id || hosted[i].handle != task) continue;
        hosted[i].pc = pc, hosted[i].lr = lr;
        if (!hosted[i].failed) hosted[i].failed = why;
    }
}
#endif

/* Reads what a module says about itself. It may be wrong, even if the module is signed. */
static bool describe(hosted_t *h, const module_place_t *at) {
    uint32_t t = (uint32_t)at->entry->exports, least = offsetof(task_module_t, heap), n = 0;
    if (t % 4 || t < at->image || t - at->image > at->image_size || at->image_size - (t - at->image) < least) return false;
    uint32_t size = ((const task_module_t *)t)->size, room = at->image_size - (t - at->image);
    if (size < least || size > room) return false;
    memcpy(&h->task, (const void *)t, size < sizeof h->task ? size : sizeof h->task);
    for (uint32_t from = (uint32_t)h->task.name - at->image; n < sizeof h->name - 1 && from + n < at->image_size && h->task.name[n]; n++)
        if (!printable(h->name[n] = h->task.name[n])) return false;
    const task_module_t *d = &h->task;
    return n && d->services <= sizeof services && d->stack >= 512 && d->stack <= 16384 && d->priority >= 1 && d->priority <= 3 &&
           d->busy_ms <= 60000 && d->proof_ms <= MAX_PROOF_MS && (!d->heap || (d->heap >= 256 && d->heap <= 32768));
}
/* The library that this task needs, if any. */
static module_init_t claim(hosted_t *h, const module_place_t *at) {
    if (!at->need_count) return MODULE_HEALTHY;
    library_t *l = find_library(at->needs[0]);
    if (at->need_count > 1 || !l) {
        kprintf("app: module %u v%u needs %s\n", at->id, at->version, l ? "more than one library" : "something that is not a library");
        return MODULE_NOT_NOW;
    }
    if (l->user) {
        kprintf("app: module %u v%u has to wait: library %u belongs to the task %s\n", at->id, at->version, l->id, l->user->name);
        return MODULE_NOT_NOW;
    }
    module_reset_variables(l->id);
    l->user = h, h->library = l;
    return MODULE_HEALTHY;
}
/* For the loader: the module's first code already runs in its own task. */
module_init_t module_enter(const module_place_t *at, const core_api_t *core) {
    uint32_t failures = crashes(at->id, at->version);
    if (failures >= MAX_CRASHES) {
        kprintf("app: module %u v%u failed %u times, left out until the next power-on\n", at->id, at->version, failures);
        return MODULE_LEFT_OUT;
    }
    hosted_t *h = find(0);
    library_t *l = is_library(at->id) ? find_library(0) : NULL;
    if (!h || core != &api || (!l && !is_task(at->id))) {
        kprintf("app: no room for module %u\n", at->id);
        return MODULE_LEFT_OUT;
    }
    *h = (hosted_t){.entry = at->entry, .version = at->version, .awake_from = os_ms()};
    if (l) {
        if (at->need_count) {
            kprintf("app: library %u v%u needs another one, which is not possible here\n", at->id, at->version);
            return MODULE_NOT_NOW;
        }
        h->task = (task_module_t){.stack = 4096, .priority = 3, .busy_ms = 2000, .heap = 4096};
        memcpy(h->name, "library", 8);
    } else if (!describe(h, at)) {
        kprintf("app: wrong task description\n");
        return MODULE_CONTAINED;
    }
    h->priority = h->task.priority;
    void (*life)(void *) = l ? rehearsal : body;
    bool ok;
#ifdef OS_PROTECTS
    if (at->ram_size && (at->ram_size != os_region_size(at->ram_size) || at->ram % os_region_align(at->ram_size))) {
        kprintf("app: module %u was installed by a firmware without memory protection: remove it, then send it again\n", at->id);
        return MODULE_LEFT_OUT;
    }
    if (!l && claim(h, at) != MODULE_HEALTHY) return MODULE_NOT_NOW;
    os_memory_t memory[OS_MAX_MEMORY] = {{(void *)at->ram, at->ram_size}};
    if (h->library) memory[2] = (os_memory_t){(void *)h->library->ram, h->library->ram_size};
    if (h->task.heap) {
        uint32_t size = os_region_size(h->task.heap); /* at least OS_POOL_MIN: see describe() */
        h->heap = os_aligned_alloc(os_region_align(size), size);
        if (h->heap) os_pool_init(h->heap, size);
        memory[1] = (os_memory_t){h->heap, size};
    }
    h->id = at->id;
    ok = (h->heap || !h->task.heap) &&
         os_task_create_confined(&h->handle, life, (void *)h->entry, h->name, h->task.stack, h->task.priority, memory);
#else
    if (!l && claim(h, at) != MODULE_HEALTHY) return MODULE_NOT_NOW;
    h->id = at->id;
    ok = os_task_create(&h->handle, life, (void *)h->entry, h->name, h->task.stack, h->task.priority);
#endif
    if (!ok) {
        kprintf("app: no memory for the task %s\n", h->name);
        os_free(h->heap);
        if (h->library) h->library->user = NULL;
        h->id = 0;
        return l ? MODULE_LEFT_OUT : MODULE_NOT_NOW; /* not its fault. An older version may need less */
    }
    while (!(l ? h->ended : h->started) && !dead(h) && !h->result) wait_ms(1);
    if (l && h->ended) {
        while (!os_task_finished(h->handle)) wait_ms(1);
        release(h);
        *l = (library_t){.id = at->id, .version = at->version, .entry = at->entry, .ram = at->ram, .ram_size = at->ram_size};
        return MODULE_HEALTHY;
    }
    if (!l && h->started && !h->result) return MODULE_HEALTHY; /* or it fails later */
#ifdef OS_PROTECTS
    if (!h->failed) h->failed = "init() reports an error";
    while (!dead(h)) wait_ms(1);
    bury(h);
    return MODULE_CONTAINED;
#else
    return MODULE_BROKEN;
#endif
}
/* A new version of a library, if there is an older one to go back to, stays on trial until its task has worked with it. */
static bool start_library(uint32_t id) {
    if (!module_start(id, &api)) return false;
    library_t *l = find_library(id);
    l->proven = !module_on_trial(id);
    if (l->proven) module_confirm(id);
    else module_lend(id);
    kprintf("app: library %u v%u is ready%s\n", id, l->version, l->proven ? "" : ", on trial");
    return true;
}
static bool stop_library(uint32_t id) { /* true if it does not run (any more) */
    library_t *l = find_library(id);
    if (!l) return true;
    if (l->user || !module_stop(id)) return false;
    l->id = 0;
    return true;
}
/* After a failure of the task with a library on trial: the library's next attempt, or its older version. */
static bool change_suspect(void) {
    uint32_t id = suspect ? suspect->id : 0;
    suspect = NULL;
    if (!id) return false;
    kprintf("app: that counts against library %u, which is on trial\n", id);
    if (!stop_library(id)) die("cannot be stopped", "app");
    return start_library(id);
}
/* This version of the task has shown that it works, and with it the library. */
static void accept(hosted_t *h) {
    h->on_trial = false;
    if (h->library && !h->library->proven) {
        h->library->proven = true;
        module_confirm(h->library->id);
        kprintf("app: library %u v%u works\n", h->library->id, h->library->version);
    }
    module_confirm(h->id);
    kprintf("app: task %s runs, priority %u, %u bytes of its stack unused, heap free: %u\n", h->name, h->task.priority,
            os_task_stack_unused(h->handle), os_heap_free());
}
/* True if it runs. It may still be on trial then. */
static bool start(uint32_t id) {
    for (;;) {
        suspect = NULL;
        if (!find(0)) return false;
        if (!module_start(id, &api)) {
            if (change_suspect()) continue;
            return false;
        }
        hosted_t *h = find(id);
        /* A crash or a hang until then leads back to the version before. */
        h->begin = os_ms();
        while (os_ms() - h->begin < PROOF_MS && !h->failed) wait_ms(1);
        h->slept = false; /* and it must still be alive then: asleep, or on time with its next sleep() */
        while (!h->slept && !h->ended && !h->failed && (int32_t)(os_ms() - h->awake_from) >= 0) wait_ms(1);
        if (!h->failed) {
            h->on_trial = h->task.proof_ms && !h->reported && (module_on_trial(id) || (h->library && !h->library->proven));
            if (h->on_trial) kprintf("app: task %s has %u ms to report success\n", h->name, h->task.proof_ms);
            else accept(h);
            return true;
        }
        while (!dead(h)) wait_ms(1);
        bury(h); /* the loader decides what is next: once more, or the version before */
        change_suspect();
    }
}
/* The task ends by itself: deleted from outside, it could leave a mutex locked and memory allocated. Only if it does not, and
 * its memory is protected, it is stopped. */
static bool leave(uint32_t id) {
    hosted_t *h = find(id);
    if (!id || !h) return true;
    uint32_t begin = os_ms();
    h->stop = true;
    os_wake(h->handle);
    while (!h->ended && !dead(h)) {
        if (os_ms() - begin > h->task.busy_ms + 1000) fail(h, "does not end");
        wait_ms(1);
    }
    while (!os_task_finished(h->handle)) wait_ms(1);
    if (h->failed) {
        bury(h);
        return true;
    }
    kprintf("app: task %s ended after %u ms\n", h->name, os_ms() - begin);
#ifdef OS_PROTECTS
    kprintf("app: %u bytes of its stack unused, and %u of the one for services\n", os_task_stack_unused(h->handle), os_call_stack_unused(h->handle));
#endif
    release(h);
    return module_stop(id);
}
/* Installed tasks that do not run: perhaps they can now. Then libraries that no task could test. */
static void start_others(void) {
    for (uint32_t id = 0; module_next(&id);)
        if (is_task(id) && !find(id)) start(id);
    for (uint32_t i = 0; i < MAX_LIBRARIES; i++) {
        if (!libraries[i].id || libraries[i].proven || libraries[i].user) continue;
        libraries[i].proven = true;
        module_confirm(libraries[i].id);
    }
}
/* After a reset, the tasks at once instead of one after the other, each of which takes PROOF_MS. But if one of them then resets the device, it
 * may be unclear which. So only those that are settled: after an interrupted start none of them is, and start_others() takes them one by one. */
static void start_together(void) {
    for (uint32_t i = 0; i < MAX_LIBRARIES; i++)
        if (libraries[i].id && !libraries[i].proven) return; /* its task is on trial with it */
    bool any = false;
    for (uint32_t id = 0; module_next(&id);)
        if (is_task(id) && module_is_settled(id) && find(0)) any |= module_start(id, &api) != NULL;
    if (!any) return;
    for (uint32_t begin = os_ms(); os_ms() - begin < PROOF_MS;) wait_ms(1);
    for (uint32_t i = 0; i < MAX_TASKS; i++) hosted[i].slept = false;
    for (uint32_t i = 0; i < MAX_TASKS; i++) {
        hosted_t *h = &hosted[i];
        while (h->id && !h->slept && !h->ended && !h->failed && (int32_t)(os_ms() - h->awake_from) >= 0) wait_ms(1);
        if (h->id && !h->failed) accept(h); /* the others: see revive() */
    }
}
/* Tasks that failed long after their start get another chance. The caller holds the console. */
static void revive(void) {
    for (uint32_t i = 0; i < MAX_TASKS; i++) {
        uint32_t id = hosted[i].id;
        if (!id || !dead(&hosted[i])) continue;
        bury(&hosted[i]);
        change_suspect();
        if (!start(id)) start_others(); /* one of them may have waited for its library */
    }
}
static void service_display(void) {
#ifdef BOARD_HAS_LCD_MEMORY
    os_mutex_lock(devices);
    lcd_service();
    os_mutex_unlock(devices);
#endif
}
/* Waits until every task on trial has reported success, or gives up its new version. This comes after start_others(), because a task may need
 * the others for that, and before anything else is installed. The caller holds the console. */
static void settle(void) {
    for (bool waiting = true; waiting;) {
        waiting = false;
        revive(); /* also the others: they may be needed */
        for (uint32_t i = 0; i < MAX_TASKS; i++) {
            hosted_t *h = &hosted[i];
            uint32_t id = h->id;
            if (!id || !h->on_trial) continue;
            waiting = true;
            if (h->failed) continue; /* revive() takes care of it */
            if (h->reported) {
                accept(h);
            } else if (h->ended || os_ms() - h->begin >= h->task.proof_ms) {
                kprintf("app: %s: %s\n", h->name, h->ended ? "ended without success" : "has not reported success in time");
                suspect = h->library && !h->library->proven ? h->library : NULL;
                if (!leave(id)) die("cannot be stopped", "app"); /* in an orderly way: it has done no harm */
                change_suspect();
                if (!start(id)) start_others();
            }
        }
        if (!waiting) return;
        service_display();
        wait_ms(1);
    }
}
static uint32_t incoming;
static bool is_used(uint32_t id) {
    incoming = 0;
    if (!(is_task(id) && (find(id) || find(0))) && !(is_library(id) && (find_library(id) || find_library(0)))) return false;
    incoming = id;
    return true;
}
static void ready(void) {
    module_prepare(); /* pauses everything now, if at all, and not during an installation */
    for (uint32_t i = 0; i < MAX_TASKS; i++) /* on some chips that took longer than a task may be busy */
        if (hosted[i].id && (int32_t)(os_ms() - hosted[i].awake_from) > 0) hosted[i].awake_from = os_ms();
    for (uint32_t i = 0; i < MAX_MUTEXES; i++) mutexes[i].since = os_ms();
    kprintf("@ready\n");
}
static void install(void) {
    install_result_t r = module_stream_end();
    if (r != INSTALL_OK) {
        kprintf(r == INSTALL_NONE ? "@refused not newer\n" : incoming ? "@refused\n" : "@refused module not used here\n");
        return;
    }
    kprintf("@installed\n");
    library_t *l = is_library(incoming) ? find_library(incoming) : NULL;
    if (!leave(l && l->user ? l->user->id : incoming)) die("cannot be stopped", "app");
    if (is_task(incoming)) {
        start(incoming);
    } else {
        if (!stop_library(incoming)) die("cannot be stopped", "app");
        start_library(incoming);
    }
    start_others();
    settle();
    ready();
}
static bool remove_module(uint32_t id) {
    library_t *l = is_library(id) ? find_library(id) : NULL;
    if (l && l->user) {
        kprintf("app: library %u belongs to the task %s: remove that first\n", id, l->user->name);
        return false;
    }
    if (!(is_library(id) ? stop_library(id) : leave(id))) return false;
    bool removed = module_remove(id);
    start_others(); /* if it could not be removed, also this one */
    return removed;
}

static void host_task(void *arg) {
    static update_t update;
    uint32_t last = 0;
    (void)arg;
    console_lock();
    registry_load(1);
    if (trouble.magic != TROUBLE_MAGIC) {
        for (uint32_t i = 0; i < MAX_TROUBLE; i++) trouble.of[i].id = trouble.of[i].crashes = 0;
        trouble.magic = TROUBLE_MAGIC;
    }
    for (uint32_t id = 0; module_next(&id);)
        if (is_library(id)) start_library(id);
    start_together();
    start_others();
    settle();
    update_init_direct(&update, is_used); /* packages go straight into a slot */
    update.remove = remove_module;
    ready();
    console_unlock();
    for (;;) {
        board_watchdog_feed();
        check_all();
        service_display();
        int c = board_getc();
        if (c < 0) {
            if (!update.total || os_ms() - last > 3000) { /* not while a package arrives */
                console_lock();
                settle();
                console_unlock();
            }
            os_sleep(1);
            continue;
        }
        last = os_ms();
        console_lock();
        update_event_t event = update_feed(&update, (uint8_t)c);
        if (event == UPDATE_COMPLETE) install();
        if (event == UPDATE_QUERY) {
            for (uint32_t i = 0; i < MAX_TASKS; i++) {
                if (hosted[i].id && !hosted[i].failed) kprintf("@module %u %u %s\n", hosted[i].id, hosted[i].version, module_contents(hosted[i].id));
            }
            for (uint32_t i = 0; i < MAX_LIBRARIES; i++)
                if (libraries[i].id) kprintf("@module %u %u %s\n", libraries[i].id, libraries[i].version, module_contents(libraries[i].id));
            kprintf("@end\n");
        }
        console_unlock();
    }
}

int main(void) {
    board_init();
    kprintf("\n--- boot ---\n");
    board_watchdog_start();
    console = os_mutex_create();
    queues_lock = os_mutex_create();
    mutexes_lock = os_mutex_create();
    devices = os_mutex_create();
#if defined BOARD_HAS_LCD_MEMORY
    lcd_init();
#elif defined BOARD_HAS_LCD
    frame = lcd_init_rgb565();
#endif
    if (!console || !queues_lock || !mutexes_lock || !devices) board_exit(false);
    os_start(host_task, NULL, "host", 4096, HOST_PRIO);
}
