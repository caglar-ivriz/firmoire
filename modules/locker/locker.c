/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Tasks that share mutexes, for tests/tasks.py --mutexes. The Makefile builds several from this: LOCKER_*. */
#include "firmoire_abi.h"
#include "task_module.h"

enum { MUTEX_X = 1, MUTEX_Y };
enum { NONE, CRASH, KEEP, SPIN, RETURN, THIEF, HOG, MEASURE }; /* what is special about it */
#ifndef KIND
#define KIND NONE
#endif
#ifndef FIRST
#define FIRST MUTEX_X
#endif
#ifndef SECOND /* locked while it has the first */
#define SECOND 0
#endif
#ifndef INSIDE_MS /* sleeps while it has them */
#define INSIDE_MS 50
#endif
#ifndef WORK_MS /* before that, works without a pause */
#define WORK_MS 0
#endif
#ifndef PIECES /* so often */
#define PIECES 1
#endif
#ifndef OUTSIDE_MS
#define OUTSIDE_MS 30
#endif
#ifndef WAIT_MS
#define WAIT_MS TASK_FOREVER
#endif
#ifndef PRIORITY
#define PRIORITY 2
#endif
#ifndef BUSY_MS
#define BUSY_MS 1000
#endif
static const core_api_t *core;

static void number(const char *what, uint32_t n) {
    char text[40], digits[10];
    int k = 0, i = 0;
    do digits[k++] = (char)('0' + n % 10); while (n /= 10);
    while (what[i]) text[i] = what[i], i++;
    while (k) text[i++] = digits[--k];
    text[i] = 0;
    core->log(text);
}
static void work(uint32_t ms) {
    for (uint32_t begin = core->uptime_ms(); core->uptime_ms() - begin < ms;) {}
}
static void run(const task_services_t *os) {
    void *x = os->mutex_open(FIRST), *y = SECOND ? os->mutex_open(SECOND) : NULL;
    uint32_t longest = 0;
    if (!x || (SECOND && !y)) {
        core->log("no mutex");
        return;
    }
    for (uint32_t round = 1;; round++) {
        if (KIND == HOG) {
            work(WORK_MS);
            if (round % 5 == 0) core->log("still here");
        } else if (KIND == THIEF) { /* without ever having locked it */
            os->mutex_unlock(x);
            os->mutex_close(x);
            x = os->mutex_open(FIRST);
            if (round % 50 == 0) core->log("still here");
        } else {
            uint32_t begin = core->uptime_ms();
            if (os->mutex_lock(x, WAIT_MS)) {
                uint32_t waited = core->uptime_ms() - begin;
                if (waited > longest) longest = waited;
                if (os->mutex_abandoned(x)) core->log("abandoned");
                if (KIND != MEASURE) core->log("in");
                if (KIND == RETURN && round == 40) return;
                if (KIND == CRASH && round == 1) __builtin_trap();
                if (KIND == SPIN && round == 1) for (;;) {}
                if (KIND == KEEP && round == 1) while (os->sleep(10)) {}
                for (int i = 0; i < PIECES; i++) {
                    work(WORK_MS);
                    if (INSIDE_MS) os->sleep(INSIDE_MS);
                }
                if (SECOND && os->mutex_lock(y, WAIT_MS)) {
                    core->log("in both");
                    os->mutex_unlock(y);
                }
                if (KIND != MEASURE) core->log("out");
                os->mutex_unlock(x);
                if (KIND == MEASURE && round % 20 == 0) number("longest wait ", longest), longest = 0;
            } else {
                core->log("had to give up");
            }
        }
        if (!os->sleep(OUTSIDE_MS)) break;
    }
    os->mutex_close(x);
    core->log("ends");
}
static int init(const core_api_t *api) {
    core = api;
    return 0;
}
static void deinit(void) {}
static const task_module_t exports = {
    .size = sizeof exports, .services = sizeof(task_services_t), .name = NAME, .stack = 1024, .priority = PRIORITY, .busy_ms = BUSY_MS, .run = run,
};
const module_entry_t module_entry = { init, deinit, &exports };
