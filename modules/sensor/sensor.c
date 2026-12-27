/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* A task that measures the temperature of the chip and puts it into a queue. It does not know who reads it. */
#include <stddef.h>
#include "firmoire_abi.h"
#include "task_module.h"
#include "samples_queue.h"

#ifndef PERIOD_MS
#define PERIOD_MS 250
#endif
static const core_api_t *core;
static sample_t sample;

static void run(const task_services_t *os) {
    void *q = os->queue_open(QUEUE_SAMPLES, sizeof sample, QUEUE_SAMPLES_LENGTH);
    if (!q) {
        core->log("no queue");
        return;
    }
    bool full = false;
    while (os->sleep(PERIOD_MS)) {
        if (!os->temperature(&sample.milli_celsius)) continue;
        sample.number++;
        bool sent = os->queue_send(q, &sample, 0);
        if (!sent) sample.number--;
        if (!sent && !full) core->log("the queue is full: nobody reads it");
        full = !sent;
    }
    os->queue_close(q);
}
static int init(const core_api_t *api) {
    core = api;
    return 0;
}
static void deinit(void) {}
static const task_module_t exports = {
    .size = sizeof exports, .services = offsetof(task_services_t, draw), .name = "sensor", .stack = 1024, .priority = 3,
    .busy_ms = 1000, .run = run,
};
const module_entry_t module_entry = { init, deinit, &exports };
