/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* A task that computes all the time, at the lowest priority: the others still run on time. */
#include "firmoire_abi.h"
#include "task_module.h"

static const core_api_t *core;

static bool is_prime(uint32_t n) {
    for (uint32_t d = 3; d * d <= n; d += 2)
        if (n % d == 0) return false;
    return true;
}
static void print(uint32_t found, uint32_t below) {
    char s[48], digits[10];
    uint32_t at = 0, values[] = {found, below};
    const char *words[] = {" primes below ", ""};
    for (int i = 0; i < 2; i++) {
        uint32_t n = 0, v = values[i];
        do digits[n++] = (char)('0' + v % 10); while (v /= 10);
        while (n) s[at++] = digits[--n];
        for (const char *w = words[i]; *w; w++) s[at++] = *w;
    }
    s[at] = 0;
    core->log(s);
}
static void run(const task_services_t *os) {
    uint32_t found = 1, last = core->uptime_ms();
    for (uint32_t n = 3;; n += 2) {
        found += is_prime(n);
        if (n % 128 != 1) continue;
        if (n > 10000000) n = 1, found = 1; /* again from the beginning */
        if (!os->sleep(0)) return;
        if (core->uptime_ms() - last < 3000) continue;
        last = core->uptime_ms();
        print(found, n + 1);
    }
}
static int init(const core_api_t *api) {
    core = api;
    return 0;
}
static void deinit(void) {}
static const task_module_t exports = {
    .size = sizeof exports, .services = offsetof(task_services_t, queue_open), .name = "primes", .stack = 1024, .priority = 1, .busy_ms = 1000, .run = run,
};
const module_entry_t module_entry = { init, deinit, &exports };
