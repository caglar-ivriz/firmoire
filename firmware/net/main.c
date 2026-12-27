/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Updates its modules over Ethernet, among them the TCP/IP library and the TLS library that the
 * download itself uses. Without these two modules it still accepts packages over the
 * serial port (tools/update.py), which is how they get onto a new device.
 *
 * A new version of either library takes over without a restart, but is only confirmed after it has
 * reached the update server. Otherwise the device could lose the way to its next update. If
 * that fails, the device restarts and ends up with the old version again. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "board.h"
#include "counter_module.h"
#include "net.h"
#include "firmoire_loader.h"
#include "firmoire_update.h"
#include "ui.h"

#define TIME_OK      1798761600 /* 2027-01-01: a product needs a real clock to check certificates */
/* TRIAL_TIME: ms with a cable for reaching the server */
#ifdef BOARD_SIMULATED
#define TRIAL_TIME   12000u
#define CHECK_EVERY  2000u      /* ms */
#else
#define TRIAL_TIME   40000u
#define CHECK_EVERY  15000u
#endif

/* --- time --- */
#define SYST ((volatile uint32_t *)0xE000E010u)
static volatile uint32_t ms;
void SysTick_Handler(void);
void SysTick_Handler(void) { ms++; }
uint32_t uptime_ms(void);
uint32_t uptime_ms(void) { return ms; }

/* --- core services --- */
static void log_msg(const char *m) { kprintf("module: %s\n", m); }
static void *mutex_create(void) { return (void *)1; }
static void mutex_noop(void *m) { (void)m; }
static int64_t unix_time(void) { return TIME_OK; }
static int entropy(void *buf, size_t len) {
#ifdef BOARD_HAS_TRNG
    return board_entropy(buf, len) ? 0 : -1;
#else
    static uint32_t x = 1; /* TEST ONLY: predictable */
    for (uint8_t *p = buf; len--;) *p++ = (uint8_t)((x = (x + ms) * 1664525u + 1013904223u) >> 24);
    return 0;
#endif
}
static int lwip_blocks; /* must be 0 after it was stopped */
static void *lwip_calloc(size_t n, size_t size) {
    void *p = calloc(n, size);
    lwip_blocks += p != NULL;
    return p;
}
static void lwip_free(void *p) {
    lwip_blocks -= p != NULL;
    free(p);
}
#define SERVICES(calloc_, free_) { \
    .size = sizeof(core_api_t), .log = log_msg, .calloc = calloc_, .free = free_, \
    .mutex_create = mutex_create, .mutex_destroy = mutex_noop, \
    .mutex_lock = mutex_noop, .mutex_unlock = mutex_noop, \
    .uptime_ms = uptime_ms, .unix_time = unix_time, .entropy = entropy, \
    .find_module = module_find, \
}
static const core_api_t api = SERVICES(calloc, free), lwip_core = SERVICES(lwip_calloc, lwip_free);

/* --- modules --- */
static bool counter_works(const void *exports) {
    const counter_api_t *c = exports;
    return c->apply(COUNTER_ADD, 5) > 0;
}
static bool mbedtls_works(const void *exports) {
    const mbedtls_api_t *tls = exports;
    uint8_t h[32];
    return tls->size >= sizeof *tls && !tls->sha256("abc", 3, h) && h[0] == 0xba && h[31] == 0xad && net_tls_start(tls);
}
static bool lwip_works(const void *exports) {
    const lwip_api_t *net = exports;
    if (net->size < sizeof *net || !net_start(net)) return false;
    kprintf("app: %s\n", net->version());
    return true;
}
static void nothing(void) {}
static struct {
    uint32_t id;
    const char *name;
    const core_api_t *core;
    bool (*works)(const void *exports);
    void (*leave)(void);
    uint32_t refused; /* version not to download again */
} modules[] = {
    {MODULE_ID_LWIP, "lwIP", &lwip_core, lwip_works, net_stop, 0},
    {MODULE_ID_MBEDTLS, "mbedTLS", &api, mbedtls_works, net_tls_stop, 0},
    {MODULE_ID_COUNTER, "counter", &api, counter_works, nothing, 0},
};
#define MODULES (sizeof modules / sizeof modules[0])

static uint32_t version_of(uint32_t i) {
    uint32_t v;
    return module_running_version(modules[i].id, &v) ? v : 0;
}
static uint32_t index_of(uint32_t id) { /* MODULES: not used here */
    uint32_t i = 0;
    while (i < MODULES && modules[i].id != id) i++;
    return i;
}
static uint32_t incoming; /* index of the module that arrives */
static bool is_used(uint32_t id) { return (incoming = index_of(id)) < MODULES; } /* others would occupy a slot for nothing */

/* The last installed package, to tell after a restart what became of it. */
#define ATTEMPT_MAGIC 0xA77E3948u
static __attribute__((section(".noinit"))) struct { uint32_t magic, index, version; } attempt;

static uint32_t trial_time; /* ms with a cable since a version on trial started */
static bool on_trial;
static uint32_t trial(void) { /* index of the module, or MODULES */
    uint32_t i = 0;
    while (i < MODULES && !module_on_trial(modules[i].id)) i++;
    return i;
}
static void show_attempt(void) {
    char text[48];
    if (attempt.magic != ATTEMPT_MAGIC || !attempt.version || attempt.index >= MODULES || trial() < MODULES) return;
    bool good = version_of(attempt.index) == attempt.version;
    snprintf(text, sizeof text, "%s v%u %s", modules[attempt.index].name, (unsigned)attempt.version, good ? "installed" : "failed");
    ui_message(good ? UI_GOOD : UI_WARN, text, good ? "It works, and is confirmed." : "Went back to the version before.");
    if (!good) modules[attempt.index].refused = attempt.version;
}
static void start(uint32_t i) {
    const module_entry_t *m = module_start(modules[i].id, modules[i].core);
    if (m && !modules[i].works(m->exports)) {
        kprintf("app: %s fails its self-test, resetting\n", modules[i].name);
        board_reset(); /* counts as a failed start */
    }
    bool wait = m && modules[i].id != MODULE_ID_COUNTER && module_on_trial(modules[i].id);
    if (m && !wait) module_confirm(modules[i].id);
    if (wait) {
        kprintf("app: %s v%u must reach the update server before it is confirmed\n", modules[i].name, version_of(i));
        trial_time = 0;
    }
    ui_module(i, modules[i].name, module_contents(modules[i].id), version_of(i), !m ? "not installed" : wait ? "on trial" : "running");
}
static void replace(uint32_t i) {
    uint32_t begin = ms;
    if (version_of(i)) {
        modules[i].leave();
        if (!module_stop(modules[i].id)) board_reset();
        if (modules[i].id == MODULE_ID_LWIP && lwip_blocks) {
            kprintf("app: lwIP has left %d memory blocks, resetting\n", lwip_blocks);
            board_reset();
        }
    }
    start(i);
    kprintf("app: replaced without a restart, %u ms\n", ms - begin);
}
static void ready(void) {
    show_attempt();
    module_prepare(); /* erases now, not during a download */
    kprintf("@ready\n");
}
/* Ends an installation from either side. version 0: not known */
static bool finish(uint32_t i, uint32_t version) {
    ui_message(UI_BUSY, "Checking the signature", modules[i].name);
    install_result_t r = module_stream_end();
    if (r != INSTALL_OK) return false;
    kprintf("@installed\n");
    attempt.magic = ATTEMPT_MAGIC;
    attempt.index = i;
    attempt.version = version;
    replace(i);
    attempt.version = version_of(i); /* if it still runs, it is this one */
    if (trial() == MODULES) ready();
    return true;
}

/* --- over Ethernet --- */
static offer_t best;     /* what to fetch next */
static void consider(const offer_t *o) {
    uint32_t i = index_of(o->id);
    if (i == MODULES || o->version <= version_of(i) || o->version == modules[i].refused) return;
    if (o->from && o->from != version_of(i)) return;
    if (!best.id || (o->id == best.id && o->from)) best = *o; /* one at a time, a difference if possible */
}
static delta_t delta;
static uint32_t received, shown;
static bool to_slot(void *ctx, const uint8_t *data, uint32_t len) {
    (void)ctx;
    return module_stream_write(data, len);
}
static bool take(const uint8_t *data, uint32_t len, uint32_t total) {
    if (!received) module_stream_begin(is_used);
    received += len;
    if (received * 100ull / total != shown) ui_progress(shown = (uint32_t)(received * 100ull / total));
    if (!best.from) return module_stream_write(data, len);
    delta_feed(&delta, data, len);
    return delta.state < DELTA_BAD;
}
static void update_over_net(void) {
    uint32_t i = index_of(best.id), begin = ms;
    char text[48];
    kprintf("net: fetching %s\n", best.path);
    snprintf(text, sizeof text, "%s v%u", modules[i].name, (unsigned)best.version);
    ui_message(UI_BUSY, text, "Arriving over Ethernet. The running modules keep working.");
    received = shown = 0;
    delta_init(&delta, to_slot, NULL);
    bool fetched = net_fetch(best.path, take), refused = !fetched && !strcmp(net_problem(), "refused");
    kprintf("net: %u bytes, %u ms%s%s\n", received, ms - begin, fetched ? "" : ", ", fetched ? "" : net_problem());
    if (fetched && best.from && !delta_done(&delta)) refused = true, fetched = false;
    if (fetched && finish(i, best.version)) return;
    if (!fetched) module_stream_begin(is_used); /* forgets the unfinished package */
    if (!fetched && !refused) return;           /* next time */
    kprintf("net: %s v%u refused\n", modules[i].name, best.version);
    ui_message(UI_WARN, "Update refused", "Damaged, not signed with the right key, or failed before.");
    modules[i].refused = best.version;
}
static void check(void) {
    static const char *last = "not checked yet";
    best.id = 0;
    bool ok = net_check(consider);
    const char *now = ok ? "" : net_problem();
    if (now != last && *now) kprintf("net: %s\n", now);
    char text[60];
    uint32_t ip = net_address();
    snprintf(text, sizeof text, "%u.%u.%u.%u  %s", (unsigned)(ip & 255), (unsigned)(ip >> 8 & 255), (unsigned)(ip >> 16 & 255),
             (unsigned)(ip >> 24), ok ? "Connected to the update server" : now);
    if (now != last || (ok && on_trial)) ui_network(text);
    if (ok && now != last) kprintf("net: in touch with the update server\n");
    last = now;
    if (!ok) return;
    uint32_t i = trial();
    if (i < MODULES) {
        module_confirm(modules[i].id);
        kprintf("app: %s v%u has reached the update server: confirmed\n", modules[i].name, version_of(i));
        ui_module(i, modules[i].name, module_contents(modules[i].id), version_of(i), "running");
        ready();
    }
    if (best.id) update_over_net();
}

/* --- over the serial port --- */
static void serial(update_t *u, uint8_t byte) {
    switch (update_feed(u, byte)) {
    case UPDATE_NONE:
        break;
    case UPDATE_QUERY:
        for (uint32_t i = 0; i < MODULES; i++)
            if (version_of(i)) kprintf("@module %u %u %s\n", modules[i].id, version_of(i), module_contents(modules[i].id));
        kprintf("@end\n");
        break;
    case UPDATE_COMPLETE:
        if (incoming == MODULES) {
            (void)module_stream_end();
            kprintf("@refused module not used here\n");
        } else if (!finish(incoming, 0)) {
            kprintf("@refused\n");
        }
    }
}

int main(void) {
    static update_t update;
    board_init();
    kprintf("\n--- boot ---\n");
    SYST[1] = CPU_HZ / 1000 - 1;
    SYST[2] = 0;
    SYST[0] = 7;
    board_watchdog_start();
    registry_load(1);
    ui_init();
    ui_network("Looking for the network");
    ui_message(UI_INFO, "Ready for updates", "Over Ethernet, or with tools/update.py");
    /* The counter first: the other two may need a while to prove themselves. */
    for (uint32_t i = MODULES; i-- > 0;) start(i);
    update_init_direct(&update, is_used);
    if (trial() == MODULES) ready();
    uint32_t checked = ms, last = ms;
    for (;;) {
        net_pump();
        int c = board_getc();
        if (c >= 0) serial(&update, (uint8_t)c);
        uint32_t passed = ms - last;
        last = ms;
        on_trial = trial() < MODULES;
        if (on_trial && net_link() && (trial_time += passed) > TRIAL_TIME) {
            kprintf("app: %s v%u does not reach the update server, resetting\n", modules[trial()].name, version_of(trial()));
            board_reset(); /* not confirmed: a failed start */
        }
        /* A package arriving over the serial port goes first. */
        if (!version_of(0) || update.total || ms - checked < (on_trial ? 1000 : CHECK_EVERY)) continue;
        check();
        checked = ms;
    }
}
