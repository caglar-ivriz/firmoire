/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* FreeRTOS user of the mbedTLS module: two concurrent TLS client/server pairs
 * that share their configs, next to two crypto tasks.
 *
 * All loader calls are made by the supervisor task, not before the scheduler:
 *  - firmoire_loader.h wants them in one context, and module_confirm() must follow
 *    a self-test, which here needs several tasks and blocking I/O;
 *  - the tick runs, so uptime_ms() is real from init() on;
 *  - before the scheduler starts, FreeRTOS critical sections leave interrupts
 *    masked, so any mutex or malloc call from init() would mask them too.
 * No other application task exists until the module has started. */
#include <stdlib.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "stream_buffer.h"
#include "board.h"
#include "firmoire_loader.h"
#include "mbedtls_module.h"
#include "../baremetal/certs.h"

_Static_assert(configCPU_CLOCK_HZ == CPU_HZ, "tick rate");

#define HOST         "server.firmoire.test"
#define TIME_OK      1798761600 /* 2027-01-01, inside the certificates' validity */
#ifndef ROUNDS
#define ROUNDS       30         /* each with new configs, to repeat their first use */
#endif
#define CONNECTIONS  2          /* per pair and round */
#define PAIRS        2
#define UPLOAD       6000u
#define DOWNLOAD     9000u
#define PIPE_SIZE    1024u      /* smaller than a record: senders must block */
#define TASK_STACK   4096u      /* bytes */
#define IO_TIMEOUT   pdMS_TO_TICKS(10000)
#define IO_FAILED    (-1000)

/* --- failures and output --- */
static SemaphoreHandle_t console;
static uint32_t checks, failures;
/* kprintf is not task-safe and has no va_list version, hence a macro. */
#define say(...) do { xSemaphoreTake(console, portMAX_DELAY); kprintf(__VA_ARGS__); \
                      xSemaphoreGive(console); } while (0)

static bool check(bool ok, const char *what) {
    taskENTER_CRITICAL();
    checks++;
    if (!ok) failures++;
    taskEXIT_CRITICAL();
    if (!ok) say("FAIL: %s (%s)\n", what, pcTaskGetName(NULL));
    return ok;
}

/* These may run in an exception or a critical section: no locks. */
_Noreturn void assert_failed(const char *file, int line) {
    taskDISABLE_INTERRUPTS();
    kprintf("\nFAIL: assert %s:%d\n", file, line);
    board_exit(false);
}
void vApplicationStackOverflowHook(TaskHandle_t t, char *name) {
    (void)t;
    taskDISABLE_INTERRUPTS();
    kprintf("\nFAIL: stack overflow in %s\n", name);
    board_exit(false);
}
void vApplicationMallocFailedHook(void) {
    taskDISABLE_INTERRUPTS();
    kprintf("\nFAIL: out of heap\n");
    board_exit(false);
}

/* --- evidence of preemption --- */
enum { T_OTHER, T_SERVER0, T_CLIENT0, T_SERVER1, T_CLIENT1, T_CRYPTO_HI, T_CRYPTO_EQ, T_COUNT };
static uint32_t switches, preempted[T_COUNT]; /* in module code, for another task */
static uint32_t suspended_mask, suspended_max; /* tasks now stopped at a module instruction */
static uint32_t out_task;
static bool out_in_module;

void trace_out(const volatile uint32_t *sp, uint32_t task) {
#if __ARM_ARCH >= 8 /* PSPLIM, EXC_RETURN, r4-r11, then s16-s31 if the task used the FPU */
    uint32_t pc = sp[10 + (sp[1] & 0x10 ? 0 : 16) + 6];
#elif defined __riscv
    uint32_t pc = sp[0];
#elif defined(__ARM_FP) /* ARM_CM7 port: r4-r11, EXC_RETURN, then s16-s31 if the task used the FPU */
    uint32_t pc = sp[9 + (sp[8] & 0x10 ? 0 : 16) + 6];
#else
    uint32_t pc = sp[8 + 6]; /* r4-r11, then r0-r3 r12 lr pc */
#endif
    out_task = task;
    out_in_module = pc - SLOT_ADDR < SLOT_SIZE * SLOT_COUNT;
}
void trace_in(uint32_t task) {
    if (task == out_task) return;
    switches++;
    if (out_in_module) {
        preempted[out_task]++;
        suspended_mask |= 1u << out_task;
        uint32_t n = (uint32_t)__builtin_popcount(suspended_mask);
        if (n > suspended_max) suspended_max = n;
    }
    suspended_mask &= ~(1u << task);
}

/* --- core services --- */
static volatile uint32_t ms;
void vApplicationTickHook(void) { /* counts ms itself: tick/10 would wrap too early */
    static uint32_t ticks;
    if (++ticks == configTICK_RATE_HZ / 1000u) {
        ticks = 0;
        ms++;
    }
}
static uint32_t uptime_ms(void) { return ms; }
static int64_t unix_time(void) { return TIME_OK; }

typedef struct {
    SemaphoreHandle_t handle;
    uint32_t locks, contended; /* protected by the mutex itself */
} mutex_t;
static mutex_t *mutexes[16]; /* in creation order, for the report */
static uint32_t live_mutexes, peak_mutexes, created_mutexes;

static void *mutex_create(void) {
    mutex_t *m = pvPortCalloc(1, sizeof *m);
    if (!m) return NULL;
    m->handle = xSemaphoreCreateMutex();
    if (!m->handle) {
        vPortFree(m);
        return NULL;
    }
    taskENTER_CRITICAL();
    created_mutexes++;
    if (++live_mutexes > peak_mutexes) peak_mutexes = live_mutexes;
    for (size_t i = 0; i < sizeof mutexes / sizeof *mutexes; i++)
        if (!mutexes[i]) { mutexes[i] = m; break; }
    taskEXIT_CRITICAL();
    return m;
}
static void mutex_destroy(void *p) {
    mutex_t *m = p;
    taskENTER_CRITICAL();
    live_mutexes--;
    for (size_t i = 0; i < sizeof mutexes / sizeof *mutexes; i++)
        if (mutexes[i] == m) mutexes[i] = NULL;
    taskEXIT_CRITICAL();
    vSemaphoreDelete(m->handle);
    vPortFree(m);
}

/* The module's static RAM (its random generator) may only change while the mutex
 * that init() created is held; others exist briefly during handshakes. Compared
 * with the state at the last unlock, this finds a write outside the lock even
 * when it does no visible harm. Assumes one module with its RAM at MODRAM_ADDR. */
static const mutex_t *state_mutex;
static uint32_t state_words, state_sum, state_checks; /* 0 words: not watching yet */
static uint32_t state_checksum(void) {
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < state_words; i++) h = (h ^ ((const uint32_t *)MODRAM_ADDR)[i]) * 16777619u;
    return h;
}
static void state_verify(const mutex_t *m) {
    if (!state_words || m != state_mutex) return;
    state_checks++;
    if (state_checksum() != state_sum) {
        kprintf("\nFAIL: module state changed outside the lock, check %u\n", state_checks);
        board_exit(false);
    }
}

static void mutex_lock(void *p) {
    mutex_t *m = p;
#ifndef NEGATIVE_CONTROL_NO_LOCKS /* defined: this test is expected to fail */
    configASSERT(xSemaphoreGetMutexHolder(m->handle) != xTaskGetCurrentTaskHandle());
    bool contended = xSemaphoreTake(m->handle, 0) != pdTRUE;
    if (contended) configASSERT(xSemaphoreTake(m->handle, portMAX_DELAY) == pdTRUE);
    m->locks++;
    m->contended += contended;
#endif
    state_verify(m);
}
static void mutex_unlock(void *p) {
    if (p == state_mutex) state_sum = state_checksum();
#ifndef NEGATIVE_CONTROL_NO_LOCKS
    configASSERT(xSemaphoreGive(((mutex_t *)p)->handle) == pdTRUE);
#else
    (void)p;
#endif
}

/* Without a hardware generator: TEST ONLY, NOT SECURE: a PRNG stirred with SysTick. A product must use a
 * hardware TRNG here. The critical section makes it safe for several tasks. */
static uint32_t entropy_calls;
static int get_entropy(void *buf, size_t len) {
    static uint32_t x = 0x1234567u;
    uint8_t *p = buf;
#ifdef BOARD_HAS_TRNG /* calls never overlap: the module holds its mutex */
    entropy_calls++;
    return board_entropy(buf, len) ? 0 : -1;
#endif
    taskENTER_CRITICAL();
    entropy_calls++;
    x += board_tick_left() + ms * 2654435761u;
    while (len--) {
        x += 0x9E3779B9u;
        uint32_t z = (x ^ (x >> 16)) * 0x85EBCA6Bu;
        *p++ = (uint8_t)(z >> 24);
    }
    taskEXIT_CRITICAL();
    return 0;
}

static void log_msg(const char *m) { say("module: %s\n", m); }

/* The heap blocks behind the shared configs. If no task ever modifies them,
 * sharing them cannot race. crypto-hi compares them while it interrupts TLS. */
static struct { const uint32_t *p; size_t words; } shared[96];
static uint32_t shared_blocks, shared_bytes, shared_sum, shared_samples;
static bool record_blocks; /* only the supervisor allocates while this is set */
static uint32_t shared_checksum(void) {
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < shared_blocks; i++)
        for (size_t w = 0; w < shared[i].words; w++) h = (h ^ shared[i].p[w]) * 16777619u;
    return h;
}

static void *api_calloc(size_t n, size_t size) {
    if (!n || !size) return NULL; /* would run the malloc-failed hook */
    void *p = pvPortCalloc(n, size);
    if (record_blocks && p) {
        configASSERT(shared_blocks < sizeof shared / sizeof *shared);
        shared[shared_blocks].p = p;
        shared[shared_blocks++].words = n * size / 4; /* a last partial word is not watched */
        shared_bytes += n * size / 4 * 4;
    }
    return p;
}
static void api_free(void *p) {
    if (record_blocks && p) /* parsing scratch, not part of the config */
        for (uint32_t i = 0; i < shared_blocks; i++)
            if (shared[i].p == p) {
                shared_bytes -= shared[i].words * 4;
                shared[i] = shared[--shared_blocks];
                break;
            }
    vPortFree(p);
}

static const core_api_t core_api = {
    .size = sizeof core_api, .log = log_msg, .calloc = api_calloc, .free = api_free,
    .mutex_create = mutex_create, .mutex_destroy = mutex_destroy,
    .mutex_lock = mutex_lock, .mutex_unlock = mutex_unlock,
    .uptime_ms = uptime_ms, .unix_time = unix_time, .entropy = get_entropy,
    .find_module = module_find,
};

static const mbedtls_api_t *tls;

/* --- every random value of a round, to find repeats after a DRBG race --- */
#ifndef MAX_RANDOMS
#define MAX_RANDOMS 40000u
#endif
static uint64_t randoms[MAX_RANDOMS];
static uint32_t random_count, random_total;
static void remember(const uint8_t *p) {
    uint64_t v;
    memcpy(&v, p, sizeof v);
    taskENTER_CRITICAL();
    if (random_count < MAX_RANDOMS) randoms[random_count] = v;
    random_count++;
    taskEXIT_CRITICAL();
}
static int compare_u64(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}
static void check_randoms(void) {
    uint32_t repeats = 0;
    uint32_t n = random_count < MAX_RANDOMS ? random_count : MAX_RANDOMS; /* the first ones */
    qsort(randoms, n, sizeof *randoms, compare_u64);
    for (uint32_t i = 1; i < n; i++) repeats += randoms[i] == randoms[i - 1];
    if (!check(repeats == 0, "random values are unique")) say("  %u of %u repeated\n", repeats, n);
    random_total += n;
    random_count = 0;
}

/* --- transport: one stream buffer per direction --- */
typedef struct { StreamBufferHandle_t tx, rx; } pipe_end_t;

static int pipe_send(void *ctx, const unsigned char *buf, size_t len) {
    /* ClientHello and ServerHello: 4 bytes that may be the time, then 28 random ones. */
    if (len >= 43 && buf[0] == 22 && (buf[5] == 1 || buf[5] == 2)) remember(buf + 15);
    size_t n = xStreamBufferSend(((pipe_end_t *)ctx)->tx, buf, len, IO_TIMEOUT);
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

/* --- TLS tasks --- */
typedef struct {
    const char *name;
    uint32_t number;
    UBaseType_t priority;
    TaskFunction_t code;
    pipe_end_t end;
    TaskHandle_t handle;
    SemaphoreHandle_t go;
} worker_t;

static SemaphoreHandle_t done;
static tls_config_t *server_cfg, *client_cfg, *wrong_ca_cfg; /* set before each round */
static unsigned connections_per_round;
static bool reject_pair1; /* its client does not trust the server */
static uint32_t connected[T_COUNT], rejected[T_COUNT];

static bool again(int r) { return r == TLS_WANT_READ || r == TLS_WANT_WRITE; }
static uint8_t pattern(size_t i, unsigned seed) { return (uint8_t)(i * 31u + (i >> 8) + seed); }

static bool send_all(tls_session_t *s, size_t len, unsigned seed) {
    uint8_t *data = pvPortMalloc(len);
    size_t sent = 0;
    int r = 0;
    for (size_t i = 0; i < len; i++) data[i] = pattern(i, seed);
    while (sent < len) {
        r = tls->write(s, data + sent, len - sent);
        if (r > 0) sent += (size_t)r;
        else if (!again(r)) break;
    }
    vPortFree(data);
    if (sent != len) say("  write: %d\n", r);
    return sent == len;
}
static bool receive_all(tls_session_t *s, size_t len, unsigned seed) {
    uint8_t in[256];
    size_t got = 0;
    while (got < len) {
        int r = tls->read(s, in, len - got < sizeof in ? len - got : sizeof in);
        if (r < 0 && !again(r)) {
            say("  read: %d after %u bytes\n", r, (uint32_t)got);
            return false;
        }
        for (int i = 0; i < r; i++, got++)
            if (in[i] != pattern(got, seed)) return false;
    }
    return true;
}
static bool closed_by_peer(tls_session_t *s) {
    uint8_t b;
    int r;
    do r = tls->read(s, &b, 1); while (again(r));
    return r == TLS_CLOSE_NOTIFY;
}
static bool send_close(tls_session_t *s) {
    int r;
    do r = tls->close_notify(s); while (again(r));
    return r == 0;
}

static void connection(const worker_t *w, unsigned seed) {
    bool client = w->number == T_CLIENT0 || w->number == T_CLIENT1;
    bool reject = reject_pair1 && w->number >= T_SERVER1;
    const tls_config_t *cfg = !client ? server_cfg : reject ? wrong_ca_cfg : client_cfg;
    int r;
    tls_session_t *s = tls->session_new(cfg, client ? HOST : NULL, pipe_send, pipe_recv,
                                        (void *)&w->end, &r);
    if (!check(s != NULL, "session_new")) return;
    do r = tls->handshake(s); while (again(r));
    if (reject) {
        check(client ? r == TLS_CERT_REJECTED && tls->verify_flags(s) == TLS_CERT_NOT_TRUSTED
                     : r < 0 && r != IO_FAILED, "wrong CA rejected");
        rejected[w->number]++;
    } else if (check(r == 0, "handshake")) {
        check(tls->verify_flags(s) == 0, "verify_flags");
        if (client) {
            check(send_all(s, UPLOAD, seed), "upload");
            check(receive_all(s, DOWNLOAD, seed + 1), "download");
            check(send_close(s), "client close");
            check(closed_by_peer(s), "client sees the close");
        } else {
            check(receive_all(s, UPLOAD, seed), "upload received");
            check(send_all(s, DOWNLOAD, seed + 1), "download sent");
            check(closed_by_peer(s), "server sees the close");
            check(send_close(s), "server close");
        }
        connected[w->number]++;
    } else say("  handshake: %d\n", r);
    tls->session_free(s);
}

static void tls_task(void *arg) {
    const worker_t *w = arg;
    for (unsigned seed = w->number / 3 * 100;;) { /* the same for both ends, not both pairs */
        xSemaphoreTake(w->go, portMAX_DELAY);
        for (unsigned i = 0; i < connections_per_round; i++) connection(w, seed += 2);
        xSemaphoreGive(done);
    }
}

/* --- crypto tasks --- */
static volatile bool stop_crypto;
static uint32_t crypto_loops[T_COUNT];

static void crypto_once(uint32_t loop) {
    static const uint8_t digest[32] = { /* SHA-256 of "abc", FIPS 180-4 */
        0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea, 0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
        0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c, 0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad};
    static const uint8_t cipher[16] = { /* GCM specification, test case 2: all-zero input */
        0x03, 0x88, 0xda, 0xce, 0x60, 0xb6, 0xa3, 0x92, 0xf3, 0x28, 0xc2, 0xb9, 0x71, 0xb2, 0xfe, 0x78};
    static const uint8_t cipher_tag[16] = {
        0xab, 0x6e, 0x47, 0xd4, 0x2c, 0xec, 0x13, 0xbd, 0xf5, 0x3a, 0x67, 0xb2, 0x12, 0x57, 0xbd, 0xdf};
    uint8_t key[32] = {0}, iv[12] = {0}, a[200] = {0}, b[200], tag[16], h[32];

    check(tls->sha256("abc", 3, h) == 0 && !memcmp(h, digest, 32), "sha256");
    check(tls->gcm_encrypt(key, 128, iv, 12, NULL, 0, a, 16, b, tag) == 0 &&
          !memcmp(b, cipher, 16) && !memcmp(tag, cipher_tag, 16), "gcm known answer");

    for (int i = 0; i < 4; i++) {
        check(tls->random(key, 32) == 0, "random");
        remember(key);
    }
    for (size_t i = 0; i < sizeof a; i++) a[i] = pattern(i, loop);
    check(tls->gcm_encrypt(key, 256, iv, 12, h, 32, a, sizeof a, b, tag) == 0 &&
          memcmp(a, b, sizeof a), "gcm encrypt");
    check(tls->gcm_decrypt(key, 256, iv, 12, h, 32, b, sizeof b, b, tag) == 0 &&
          !memcmp(a, b, sizeof a), "gcm round trip");
    tag[loop % 16] ^= 1;
    check(tls->gcm_decrypt(key, 256, iv, 12, h, 32, a, sizeof a, b, tag) == TLS_AUTH_FAILED,
          "gcm wrong tag");
}
static void crypto_task(void *arg) {
    const worker_t *w = arg;
    for (;;) {
        xSemaphoreTake(w->go, portMAX_DELAY);
        do {
            TickType_t start = xTaskGetTickCount();
            crypto_once(crypto_loops[w->number]++);
            if (w->number == T_CRYPTO_HI) {
                check(shared_checksum() == shared_sum, "shared configs are never modified");
                shared_samples++;
            }
            /* Above the TLS tasks: sleep at least half the time, then interrupt them. */
            if (w->number == T_CRYPTO_HI) vTaskDelay(1 + xTaskGetTickCount() - start);
        } while (!stop_crypto);
        xSemaphoreGive(done);
    }
}

/* --- supervisor --- */
#define PRIO_TLS 2
static worker_t workers[] = {
    {.name = "server0", .number = T_SERVER0, .priority = PRIO_TLS, .code = tls_task},
    {.name = "client0", .number = T_CLIENT0, .priority = PRIO_TLS, .code = tls_task},
    {.name = "server1", .number = T_SERVER1, .priority = PRIO_TLS, .code = tls_task},
    {.name = "client1", .number = T_CLIENT1, .priority = PRIO_TLS, .code = tls_task},
    {.name = "crypto-hi", .number = T_CRYPTO_HI, .priority = PRIO_TLS + 1, .code = crypto_task},
    {.name = "crypto-eq", .number = T_CRYPTO_EQ, .priority = PRIO_TLS, .code = crypto_task},
};
#define WORKERS (sizeof workers / sizeof *workers)
static StreamBufferHandle_t pipes[PAIRS][2];

static void wait_done(unsigned n) {
    while (n--)
        if (xSemaphoreTake(done, pdMS_TO_TICKS(60000)) != pdTRUE) {
            say("FAIL: a task is stuck\n");
            board_exit(false);
        }
}

static tls_config_t *new_config(tls_role_t role, const void *ca, size_t ca_len) {
    tls_config_params_t p = {.size = sizeof p, .role = role, .ca = ca, .ca_len = ca_len};
    if (role == TLS_SERVER) {
        p.cert = server_der; p.cert_len = sizeof server_der;
        p.key = server_key_der; p.key_len = sizeof server_key_der;
    }
    int err = 0;
    tls_config_t *c = tls->config_new(&p, &err);
    if (!check(c != NULL, "config_new")) {
        say("  error %d\n", err);
        board_exit(false);
    }
    return c;
}

static void run_round(unsigned connections) {
    connections_per_round = connections;
    shared_blocks = shared_bytes = 0;
    record_blocks = true;
    server_cfg = new_config(TLS_SERVER, NULL, 0);
    client_cfg = new_config(TLS_CLIENT, ca_der, sizeof ca_der);
    wrong_ca_cfg = new_config(TLS_CLIENT, other_ca_pem, sizeof other_ca_pem);
    record_blocks = false;
    shared_sum = shared_checksum();
    for (unsigned p = 0; p < PAIRS; p++)
        for (unsigned d = 0; d < 2; d++) xStreamBufferReset(pipes[p][d]);
    stop_crypto = false;
    /* The supervisor's priority is higher, so that all start together. */
    for (size_t i = 0; i < WORKERS; i++) xSemaphoreGive(workers[i].go);
    /* The TLS tasks finish first; crypto runs as long as they do. */
    wait_done(PAIRS * 2);
    stop_crypto = true;
    wait_done(2);
    check(shared_checksum() == shared_sum, "shared configs are unchanged after a round");
    check_randoms();
    tls->config_free(server_cfg);
    tls->config_free(client_cfg);
    tls->config_free(wrong_ca_cfg);
}

static void create_workers(void) {
    for (unsigned p = 0; p < PAIRS; p++) {
        for (unsigned d = 0; d < 2; d++) pipes[p][d] = xStreamBufferCreate(PIPE_SIZE, 1);
        workers[2 * p].end = (pipe_end_t){pipes[p][0], pipes[p][1]};
        workers[2 * p + 1].end = (pipe_end_t){pipes[p][1], pipes[p][0]};
    }
    for (size_t i = 0; i < WORKERS; i++) {
        worker_t *w = &workers[i];
        w->go = xSemaphoreCreateBinary();
        configASSERT(xTaskCreate(w->code, w->name, TASK_STACK / sizeof(StackType_t), w,
                                 w->priority, &w->handle) == pdPASS);
        vTaskSetTaskNumber(w->handle, w->number);
    }
}
static void delete_workers(void) { /* all are waiting for go */
    for (size_t i = 0; i < WORKERS; i++) {
        vTaskDelete(workers[i].handle);
        vSemaphoreDelete(workers[i].go);
    }
    for (unsigned p = 0; p < PAIRS; p++)
        for (unsigned d = 0; d < 2; d++) vStreamBufferDelete(pipes[p][d]);
}

static uint32_t report_stack(const char *name, TaskHandle_t t) {
    uint32_t left = (uint32_t)uxTaskGetStackHighWaterMark(t) * sizeof(StackType_t);
    say("stack %s: peak %u of %u bytes\n", name, TASK_STACK - left, TASK_STACK);
    check(left >= 512, "stack margin");
    return left;
}

/* The main stack now only serves exceptions. */
extern uint32_t _heap_end[], _estack[];
#define PAINT 0xC5C5C5C5u
static uint32_t main_stack_peak(void) {
    const uint32_t *p = _heap_end;
    while (p < _estack && *p == PAINT) p++;
    return (uint32_t)((uintptr_t)_estack - (uintptr_t)p);
}

static void supervisor(void *arg) {
    (void)arg;
    size_t heap_start = xPortGetFreeHeapSize();

    registry_load(1);
    if (module_install(STAGING_ADDR) == INSTALL_OK) board_reset();
    const module_entry_t *m = module_start(MODULE_ID_MBEDTLS, &core_api);
    if (!check(m != NULL, "module start")) board_exit(false);
    tls = m->exports;
    if (!check(tls->size >= sizeof *tls, "module API size")) board_exit(false);
    say("%s, module keeps %u heap bytes, %u mutexes\n", tls->version(),
        (uint32_t)(heap_start - xPortGetFreeHeapSize()), live_mutexes);

    configASSERT(live_mutexes == 1); /* else state_verify() needs another look */
    state_mutex = mutexes[0];
    /* Known exception: the first config_new() fills a constant table in module
     * RAM without the lock. Here only this task ever calls it, so do that first. */
    tls->config_free(new_config(TLS_CLIENT, ca_der, sizeof ca_der));
    state_words = ((const module_header_t *)STAGING_ADDR)->ram_size / 4;
    state_sum = state_checksum();

    /* The self-test is the first use of the module, and already concurrent. */
    done = xSemaphoreCreateCounting(WORKERS, 0);
    create_workers();
    run_round(1);
    if (failures) board_exit(false); /* not confirmed: a new version gets rolled back */
    module_confirm(MODULE_ID_MBEDTLS);
    say("self-test: done, module confirmed\n");

    size_t round_heap = xPortGetFreeHeapSize();
    uint32_t t0 = ms;
    for (unsigned i = 0; i < ROUNDS; i++) {
        run_round(CONNECTIONS);
        check(xPortGetFreeHeapSize() == round_heap, "no heap leak after a round");
#ifndef BOARD_SIMULATED
        say("round %u: %u ms, heap %u free now, %u at the lowest\n", i + 1, ms - t0,
            (unsigned)xPortGetFreeHeapSize(), (unsigned)xPortGetMinimumEverFreeHeapSize());
#endif
    }
    say("stress: %u rounds in %u ms of ticks\n", ROUNDS, ms - t0);
    reject_pair1 = true; /* a failing pair must not disturb the other one */
    run_round(1);
    reject_pair1 = false;
    check(xPortGetFreeHeapSize() == round_heap, "no heap leak after a rejection");
    check(rejected[T_SERVER1] == 1 && rejected[T_CLIENT1] == 1, "rejection seen on both sides");

    uint32_t total = 0;
    for (unsigned p = 0; p < PAIRS; p++) {
        uint32_t n = connected[T_CLIENT0 + 2 * p];
        check(n == connected[T_SERVER0 + 2 * p] && n == 1 + ROUNDS * CONNECTIONS + (p == 0),
              "connection count");
        total += n;
    }
    say("connections: %u, each %u bytes up and %u down\n", total, UPLOAD, DOWNLOAD);
    say("crypto loops: %u higher priority, %u same priority; entropy calls: %u\n",
        crypto_loops[T_CRYPTO_HI], crypto_loops[T_CRYPTO_EQ], entropy_calls);
#ifdef BOARD_HAS_TRNG
    say("random generator restarted %u times, last status %x\n", board_entropy_restarts, board_entropy_status);
#endif

    uint32_t in_module = 0;
    for (unsigned i = 1; i < T_COUNT; i++) {
        in_module += preempted[i];
        /* Only the blocked supervisor is above crypto-hi: that task preempts, the others get preempted. */
        check((preempted[i] > 0) == (i != T_CRYPTO_HI), "task was preempted inside the module");
    }
    say("preemption: %u task switches, %u inside module code, up to %u tasks suspended there at once\n",
        switches, in_module, suspended_max);
    say("  per task:");
    for (unsigned i = 1; i < T_COUNT; i++) say(" %u", preempted[i]);
    say("\n");
    check(suspended_max >= 3, "several tasks inside the module at once");
    uint32_t contended = 0;
    for (size_t i = 0; i < sizeof mutexes / sizeof *mutexes; i++)
        if (mutexes[i]) {
            say("mutex %u: %u locks, %u contended\n", (uint32_t)i, mutexes[i]->locks, mutexes[i]->contended);
            contended += mutexes[i]->contended;
        }
    say("mutexes: %u created, up to %u at once\n", created_mutexes, peak_mutexes);
    check(contended > 0, "a module mutex was contended");
    say("random: %u values, none repeated within its round\n", random_total);
    say("shared configs: %u bytes in %u blocks, sampled %u times, never modified\n",
        shared_bytes, shared_blocks, shared_samples);

    for (size_t i = 0; i < WORKERS; i++) report_stack(workers[i].name, workers[i].handle);
    report_stack("supervisor", NULL);
    say("stack exceptions (main stack): peak %u bytes\n", main_stack_peak());

    say("module state: %u bytes, unchanged between unlock and lock in %u checks\n",
        state_words * 4, state_checks);
    state_words = 0;

    delete_workers();
    vSemaphoreDelete(done);
    m->deinit();
    HeapStats_t h;
    vPortGetHeapStats(&h);
    say("heap: peak %u of %u bytes with kernel objects and stacks\n",
        (uint32_t)(configTOTAL_HEAP_SIZE - h.xMinimumEverFreeBytesRemaining), configTOTAL_HEAP_SIZE);
    say("heap after deinit: %d bytes leaked, %u mutexes left\n",
        (int)(heap_start - h.xAvailableHeapSpaceInBytes), live_mutexes);
    check(h.xAvailableHeapSpaceInBytes == heap_start && live_mutexes == 0, "everything released");

    say("freertos: %u checks, %u failed\n", checks, failures);
    board_exit(failures == 0);
}

int main(void) {
    for (volatile uint32_t *p = _heap_end; p < (uint32_t *)__builtin_frame_address(0) - 32; p++) *p = PAINT;
    board_init();
    kprintf("--- boot ---\n");
    console = xSemaphoreCreateMutex();
    configASSERT(console);
    configASSERT(xTaskCreate(supervisor, "supervisor", TASK_STACK / sizeof(StackType_t), NULL,
                             PRIO_TLS + 2, NULL) == pdPASS);
    vTaskStartScheduler();
    board_exit(false); /* only without heap for the idle task */
}
