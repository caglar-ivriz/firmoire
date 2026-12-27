/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Receives updates while other FreeRTOS tasks keep using the mbedTLS module: a client and
 * a server exchange data over TLS without a break. Speaks the same protocol as
 * firmware/live (tools/update.py). A new version replaces the old one without a restart;
 * the TLS traffic only stops, between two connections, if mbedTLS itself is replaced. */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "stream_buffer.h"
#include "board.h"
#include "counter_module.h"
#include "firmoire_loader.h"
#include "firmoire_update.h"
#include "mbedtls_module.h"
#include "../baremetal/certs.h"

#define HOST         "server.firmoire.test"
#define TIME_OK      1798761600 /* 2027-01-01, inside the certificates' validity */
#define TRAFFIC      8000u      /* bytes in each direction per connection */
#define IO_TIMEOUT   pdMS_TO_TICKS(10000)
#define IO_FAILED    (-1000)
#define PRIO_WORK    1
#define TLS_STACK    4096u /* bytes */
#define UPDATE_STACK 4096u

/* Only the update task prints, except for messages from modules. It holds the console
 * while the loader or the receiver may print. */
static SemaphoreHandle_t console;
static void console_lock(void) { xSemaphoreTake(console, portMAX_DELAY); }
static void console_unlock(void) { xSemaphoreGive(console); }

static _Noreturn void die(const char *why) {
    taskDISABLE_INTERRUPTS();
    kprintf("\napp: %s, resetting\n", why);
    board_reset(); /* counts as a failed start if a module is not confirmed yet */
}
_Noreturn void assert_failed(const char *file, int line) {
    taskDISABLE_INTERRUPTS();
    kprintf("\nassert %s:%d", file, line);
    die("assertion failed");
}
void vApplicationStackOverflowHook(TaskHandle_t t, char *name) {
    (void)t;
    die(name);
}
void vApplicationMallocFailedHook(void) { die("out of heap"); }

static volatile uint32_t ms;
void vApplicationTickHook(void) {
    static uint32_t ticks;
    if (++ticks < configTICK_RATE_HZ / 1000u) return;
    ticks = 0;
    ms++;
}

/* --- core services --- */
static void log_msg(const char *m) {
    bool mine = xSemaphoreGetMutexHolder(console) == xTaskGetCurrentTaskHandle();
    if (!mine) console_lock();
    kprintf("module: %s\n", m);
    if (!mine) console_unlock();
}
static void *api_calloc(size_t n, size_t size) { return n && size ? pvPortCalloc(n, size) : NULL; }
static void *mutex_create(void) { return xSemaphoreCreateMutex(); }
static void mutex_destroy(void *m) { vSemaphoreDelete(m); }
static void mutex_lock(void *m) { xSemaphoreTake(m, portMAX_DELAY); }
static void mutex_unlock(void *m) { xSemaphoreGive(m); }
static uint32_t uptime_ms(void) { return ms; }
static int64_t unix_time(void) { return TIME_OK; }
static int entropy(void *buf, size_t len) { /* calls never overlap: the module holds its mutex */
#ifdef BOARD_HAS_TRNG
    return board_entropy(buf, len) ? 0 : -1;
#else
    static uint32_t x = 1; /* TEST ONLY: predictable */
    for (uint8_t *p = buf; len--;) *p++ = (uint8_t)((x = x * 1664525u + 1013904223u) >> 24);
    return 0;
#endif
}
static const core_api_t api = {
    .size = sizeof api, .log = log_msg, .calloc = api_calloc, .free = vPortFree,
    .mutex_create = mutex_create, .mutex_destroy = mutex_destroy,
    .mutex_lock = mutex_lock, .mutex_unlock = mutex_unlock,
    .uptime_ms = uptime_ms, .unix_time = unix_time, .entropy = entropy,
    .find_module = module_find,
};

/* --- TLS traffic --- */
static const mbedtls_api_t *tls;
static tls_config_t *server_cfg, *client_cfg;
typedef struct { StreamBufferHandle_t tx, rx; } pipe_end_t;
static pipe_end_t client_end, server_end;
static SemaphoreHandle_t server_go, server_done, traffic_idle;
static volatile bool stop_traffic;
static volatile uint32_t connections, errors, last_progress;

static int pipe_send(void *ctx, const unsigned char *buf, size_t len) {
    size_t n = xStreamBufferSend(((pipe_end_t *)ctx)->tx, buf, len, IO_TIMEOUT);
    if (n) last_progress = ms;
    return n || !len ? (int)n : IO_FAILED;
}
static int pipe_recv(void *ctx, unsigned char *buf, size_t len) {
    /* It can return nothing long before the time is over: if a sender is interrupted between its data and the wake-up, and the
     * receiver takes the data meanwhile, the wake-up ends the next wait. */
    TimeOut_t begin;
    TickType_t left = IO_TIMEOUT;
    size_t n;
    vTaskSetTimeOutState(&begin);
    do n = xStreamBufferReceive(((pipe_end_t *)ctx)->rx, buf, len, left);
    while (!n && len && xTaskCheckForTimeOut(&begin, &left) == pdFALSE);
    return n || !len ? (int)n : IO_FAILED;
}
static bool again(int r) { return r == TLS_WANT_READ || r == TLS_WANT_WRITE; }
static uint8_t pattern(uint32_t i, uint32_t seed) { return (uint8_t)(i * 31u + (i >> 8) + seed); }

static bool send_all(tls_session_t *s, uint32_t seed) {
    uint8_t out[200];
    for (uint32_t sent = 0; sent < TRAFFIC;) {
        uint32_t n = TRAFFIC - sent < sizeof out ? TRAFFIC - sent : sizeof out;
        for (uint32_t i = 0; i < n; i++) out[i] = pattern(sent + i, seed);
        for (uint32_t done = 0; done < n;) {
            int r = tls->write(s, out + done, n - done);
            if (r > 0) done += (uint32_t)r;
            else if (!again(r)) return false;
        }
        sent += n;
    }
    return true;
}
static bool receive_all(tls_session_t *s, uint32_t seed) {
    uint8_t in[200];
    for (uint32_t got = 0; got < TRAFFIC;) {
        int r = tls->read(s, in, TRAFFIC - got < sizeof in ? TRAFFIC - got : sizeof in);
        if (r <= 0 && !again(r)) return false;
        for (int i = 0; i < r; i++, got++)
            if (in[i] != pattern(got, seed)) return false;
    }
    return true;
}
static bool send_close(tls_session_t *s) {
    int r;
    do r = tls->close_notify(s); while (again(r));
    return r == 0;
}
static bool peer_closed(tls_session_t *s) {
    uint8_t b;
    int r;
    do r = tls->read(s, &b, 1); while (again(r));
    return r == TLS_CLOSE_NOTIFY;
}
static bool connection(bool client, uint32_t seed) {
    int r;
    tls_session_t *s = tls->session_new(client ? client_cfg : server_cfg, client ? HOST : NULL, pipe_send,
                                        pipe_recv, client ? &client_end : &server_end, &r);
    if (!s) return false;
    do r = tls->handshake(s); while (again(r));
    bool ok = r == 0 && tls->verify_flags(s) == 0;
    if (client) ok = ok && send_all(s, seed) && receive_all(s, seed + 1) && send_close(s) && peer_closed(s);
    else ok = ok && receive_all(s, seed) && send_all(s, seed + 1) && peer_closed(s) && send_close(s);
    tls->session_free(s);
    return ok;
}
static void count_error(void) {
    taskENTER_CRITICAL();
    errors++;
    taskEXIT_CRITICAL();
}
static void server_task(void *arg) {
    (void)arg;
    for (uint32_t seed = 0;; seed++) {
        xSemaphoreTake(server_go, portMAX_DELAY);
        if (!connection(false, seed)) count_error();
        xSemaphoreGive(server_done);
    }
}
static void client_task(void *arg) {
    (void)arg;
    for (uint32_t seed = 0; !stop_traffic; seed++) {
        xStreamBufferReset(client_end.tx); /* leftovers of a failed connection */
        xStreamBufferReset(client_end.rx);
        xSemaphoreGive(server_go);
        bool ok = connection(true, seed);
        xSemaphoreTake(server_done, portMAX_DELAY);
        if (ok) connections++;
        else count_error();
    }
    xSemaphoreGive(traffic_idle);
    vTaskSuspend(NULL);
}

/* --- longest time in which no task ran --- */
static volatile uint32_t longest_pause; /* us */
#ifndef BOARD_SIMULATED
#define DWT_CTRL (*(volatile uint32_t *)0xE0001000u)
#define DWT_CYCCNT (*(volatile uint32_t *)0xE0001004u)
static void cycles_init(void) {
    *(volatile uint32_t *)0xE000EDFCu |= 1u << 24;
    *(volatile uint32_t *)0xE0001FB0u = 0xC5ACCE55u;
    DWT_CTRL |= 1;
}
/* Highest priority, every millisecond. The tick cannot measure this, because it stands
 * still as well. */
static void pulse_task(void *arg) {
    (void)arg;
    for (uint32_t last = DWT_CYCCNT;;) {
        vTaskDelay(configTICK_RATE_HZ / 1000);
        uint32_t now = DWT_CYCCNT, us = (now - last) / (CPU_HZ / 1000000u);
        if (us > longest_pause) longest_pause = us;
        last = now;
    }
}
#endif

/* --- modules --- */
static bool counter_works(const void *exports) {
    const counter_api_t *c = exports;
    int sum = c->apply(COUNTER_ADD, 5);
    kprintf("app: %s: add 5 = %d\n", c->name(), sum);
    return sum > 0;
}
static void start_task(TaskFunction_t code, const char *name, uint32_t stack, UBaseType_t prio, TaskHandle_t *h) {
    if (xTaskCreate(code, name, stack / sizeof(StackType_t), NULL, prio, h) != pdPASS) die("no memory for a task");
}
static TaskHandle_t client_handle, server_handle;
static size_t heap_without_tls;
/* The first TLS connection is the self-test. */
static bool mbedtls_works(const void *exports) {
    tls_config_params_t server = {.size = sizeof server, .role = TLS_SERVER, .cert = server_der,
                                  .cert_len = sizeof server_der, .key = server_key_der,
                                  .key_len = sizeof server_key_der};
    tls_config_params_t client = {.size = sizeof client, .role = TLS_CLIENT, .ca = ca_der, .ca_len = sizeof ca_der};
    uint8_t h[32];
    int err;
    tls = exports;
    if (tls->sha256("abc", 3, h) || h[0] != 0xba || h[31] != 0xad) return false;
    kprintf("app: %s: sha256 done\n", tls->version());
    if (!(server_cfg = tls->config_new(&server, &err)) || !(client_cfg = tls->config_new(&client, &err))) return false;
    StreamBufferHandle_t up = xStreamBufferCreate(1024, 1), down = xStreamBufferCreate(1024, 1);
    client_end = (pipe_end_t){up, down};
    server_end = (pipe_end_t){down, up};
    server_go = xSemaphoreCreateBinary();
    server_done = xSemaphoreCreateBinary();
    traffic_idle = xSemaphoreCreateBinary();
    last_progress = ms;
    connections = errors = 0;
    stop_traffic = false;
    start_task(server_task, "server", TLS_STACK, PRIO_WORK, &server_handle);
    start_task(client_task, "client", TLS_STACK, PRIO_WORK, &client_handle);
    while (!connections && !errors) { /* the watchdog ends this if the module hangs */
        if (ms - last_progress < 3000) board_watchdog_feed();
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return !errors;
}
/* Gives back everything that belongs to the module. */
static bool mbedtls_leave(void) {
    stop_traffic = true; /* the current connection ends properly */
    if (xSemaphoreTake(traffic_idle, pdMS_TO_TICKS(5000)) != pdTRUE || errors) return false;
    kprintf("app: traffic ended properly\n");
    vTaskDelete(client_handle); /* suspended */
    vTaskDelete(server_handle); /* waits for server_go */
    vSemaphoreDelete(server_go);
    vSemaphoreDelete(server_done);
    vSemaphoreDelete(traffic_idle);
    vStreamBufferDelete(client_end.tx);
    vStreamBufferDelete(client_end.rx);
    tls->config_free(server_cfg);
    tls->config_free(client_cfg);
    tls = NULL;
    return true;
}
static bool counter_leave(void) { return true; }

static const struct {
    uint32_t id;
    bool (*works)(const void *exports);
    bool (*leave)(void);
} modules[] = {
    {MODULE_ID_COUNTER, counter_works, counter_leave},
    {MODULE_ID_MBEDTLS, mbedtls_works, mbedtls_leave},
};
#define MODULES (sizeof modules / sizeof modules[0])

/* --- update task --- */
static uint32_t transfer_start, transfer_connections;

static void report(void) {
    if (!tls) return;
    kprintf("app: traffic during the update: %u connections, %u errors since the start, %u ms\n",
            connections - transfer_connections, errors, ms - transfer_start);
#ifndef BOARD_SIMULATED
    kprintf("app: longest pause of all tasks: %u us\n", longest_pause);
#endif
    kprintf("app: unused stack: client %u, server %u, update %u; unused heap: %u\n",
            (uint32_t)(uxTaskGetStackHighWaterMark(client_handle) * sizeof(StackType_t)),
            (uint32_t)(uxTaskGetStackHighWaterMark(server_handle) * sizeof(StackType_t)),
            (uint32_t)(uxTaskGetStackHighWaterMark(NULL) * sizeof(StackType_t)),
            (uint32_t)xPortGetMinimumEverFreeHeapSize());
}
static void start(uint32_t i) {
    if (modules[i].id == MODULE_ID_MBEDTLS) heap_without_tls = xPortGetFreeHeapSize();
    const module_entry_t *m = module_start(modules[i].id, &api);
    if (!m) return;
    if (!modules[i].works(m->exports)) die("a module failed its self-test");
    module_confirm(modules[i].id);
}
static void ready(void) {
    module_prepare(); /* pauses everything now, if at all, and not during an installation */
    kprintf("@ready\n");
}
static void replace(uint32_t i) {
    uint32_t version, begin = ms;
    if (module_running_version(modules[i].id, &version)) {
        if (!modules[i].leave() || !module_stop(modules[i].id)) die("cannot stop the module");
        if (modules[i].id == MODULE_ID_MBEDTLS && xPortGetFreeHeapSize() != heap_without_tls) die("the module leaks");
    }
    start(i);
    kprintf("app: replaced without a restart, %u ms\n", ms - begin);
    ready();
}
static uint32_t incoming; /* index in modules[] */
static bool is_used(uint32_t id) { /* others would occupy a slot for nothing */
    for (incoming = 0; incoming < MODULES; incoming++)
        if (modules[incoming].id == id) return true;
    return false;
}
static void install(void) {
    install_result_t r = module_stream_end();
    report();
    if (r == INSTALL_OK) {
        kprintf("@installed\n");
        replace(incoming);
    } else if (r == INSTALL_REJECTED && incoming == MODULES) {
        kprintf("@refused module not used here\n");
    } else {
        kprintf(r == INSTALL_NONE ? "@refused not newer\n" : "@refused\n");
    }
}
static void update_task(void *arg) {
    static update_t update;
    (void)arg;
    console_lock();
    registry_load(1);
    for (uint32_t i = 0; i < MODULES; i++) start(i);
    update_init_direct(&update, is_used); /* packages go straight into a slot */
    ready();
    console_unlock();
    for (;;) {
        if (!tls || ms - last_progress < 3000) board_watchdog_feed();
        int c = board_getc();
        if (c < 0) {
            vTaskDelay(configTICK_RATE_HZ / 1000);
            continue;
        }
        console_lock();
        bool busy = update.total != 0;
        update_event_t event = update_feed(&update, (uint8_t)c);
        if (!busy && update.total) {
            incoming = 0;
            transfer_start = ms;
            transfer_connections = connections;
            longest_pause = 0;
        }
        if (event == UPDATE_COMPLETE) install();
        if (event == UPDATE_QUERY) {
            for (uint32_t i = 0; i < MODULES; i++) {
                uint32_t version;
                if (module_running_version(modules[i].id, &version)) kprintf("@module %u %u %s\n", modules[i].id, version, module_contents(modules[i].id));
            }
            kprintf("@end\n");
        }
        console_unlock();
    }
}

int main(void) {
    board_init();
    kprintf("\n--- boot ---\n");
    board_watchdog_start();
    console = xSemaphoreCreateMutex();
#ifndef BOARD_SIMULATED
    cycles_init();
    start_task(pulse_task, "pulse", 512, configMAX_PRIORITIES - 1, NULL);
#endif
    start_task(update_task, "update", UPDATE_STACK, PRIO_WORK, NULL);
    vTaskStartScheduler();
    board_exit(false); /* only without heap for the idle task */
}
