/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* A task that fetches files with HTTPS. TLS comes from the library module mbedTLS, the connection from another task, through queues: this
 * one has no access to the network, and that one never sees keys or contents. Works with tools/update_server.py. */
#include <stddef.h>
#include <string.h>
#include "firmoire_abi.h"
#include "task_module.h"
#include "mbedtls_module.h"
#include "stream_queue.h"
#include "certs.h" /* only for tests */

#ifndef HOST
#define HOST "server.firmoire.test" /* in the certificate of the server */
#endif
#ifndef PROOF_MS /* until it has fetched a file */
#define PROOF_MS 20000u
#endif
#ifndef SERVER /* address and port. "": ask by broadcast */
#define SERVER ""
#define SERVER_PORT 0
#endif
#define PATIENCE 20000u /* ms without progress */
#define PAUSE    2000u  /* between two files */
#define BLOCK    512u

extern const module_need_t module_needs[];
const module_need_t module_needs[] = {{MODULE_ID_MBEDTLS, 1}, {0, 0}};
static const core_api_t *core;
static const mbedtls_api_t *tls;
static const task_services_t *os;
static void *requests, *answers;

/* --- the connection --- */
static stream_t in;
static uint32_t in_used;
static uint16_t connection;
static bool ended, broken;
static uint32_t progress; /* time of the last one */

static bool post(uint8_t kind, const void *data, size_t size, uint32_t wait) {
    stream_t m = {.connection = connection, .kind = kind, .size = (uint8_t)size};
    if (size) memcpy(m.data, data, size);
    return os->queue_send(requests, &m, wait);
}
static int to_network(void *ctx, const unsigned char *data, size_t size) { /* mbedTLS calls this and the next one */
    (void)ctx;
    if (size > STREAM_DATA_SIZE) size = STREAM_DATA_SIZE;
    if (broken) return -1;
    if (!post(STREAM_DATA, data, size, 0)) return TLS_WANT_WRITE;
    progress = core->uptime_ms();
    return (int)size;
}
static bool take(uint32_t wait) { /* the next message, if the last one is used up */
    if (in_used < in.size || ended || broken) return true;
    in.size = 0, in_used = 0;
    if (!os->queue_receive(answers, &in, wait)) return false;
    bool all = in.kind == STREAM_FAILED && !in.connection;
    if (in.size > STREAM_DATA_SIZE || (in.connection != connection && !all)) in.size = 0; /* old, or nonsense */
    else if (in.kind == STREAM_CLOSE) in.size = 0, ended = true;
    else if (in.kind == STREAM_FAILED) in.size = 0, broken = true;
    else if (in.kind != STREAM_DATA) in.size = 0;
    else progress = core->uptime_ms();
    return true;
}
static int from_network(void *ctx, unsigned char *data, size_t size) {
    (void)ctx;
    take(0);
    size_t n = in.size - in_used;
    if (!n) return broken ? -1 : ended ? 0 : TLS_WANT_READ;
    if (n > size) n = size;
    memcpy(data, in.data + in_used, n);
    in_used += n;
    return (int)n;
}
static bool again(int r) { /* waits a little, and says whether to go on */
    if (r != TLS_WANT_READ && r != TLS_WANT_WRITE) return false;
    if (r == TLS_WANT_READ) take(20);
    return os->sleep(r == TLS_WANT_WRITE) && core->uptime_ms() - progress < PATIENCE;
}

/* --- HTTPS --- */
static char next[64]; /* the first file that the list names */
static uint32_t total, received;
static uint8_t hash[32], block[32 + BLOCK]; /* hash = SHA-256(hash, next 512 bytes), and so on: the library has no function for pieces */

static const char *get(const tls_config_t *config, tls_session_t **s, const char *path) {
    static const char *const end = " HTTP/1.1\r\nHost: " HOST "\r\nConnection: close\r\n\r\n";
    static char text[256];
    int r;
    *s = tls->session_new(config, HOST, to_network, from_network, NULL, NULL);
    if (!*s) return "no memory for TLS";
    do r = tls->handshake(*s); while (again(r));
    if (r == TLS_CERT_REJECTED) return "the certificate of the server is rejected";
    if (r) return broken ? "no connection" : "TLS handshake failed";

    size_t n = strlen(path);
    memcpy(text, "GET ", 4);
    memcpy(text + 4, path, n);
    strcpy(text + 4 + n, end);
    n = strlen(text);
    for (size_t sent = 0; sent < n; sent += (size_t)r) {
        do r = tls->write(*s, text + sent, n - sent); while (again(r));
        if (r <= 0) return "sending failed";
    }
    bool ok = false, sized = false;
    for (int line = 0;; line++) {
        for (n = 0;; n++) {
            if (n == sizeof text - 1) return "a strange answer";
            do r = tls->read(*s, text + n, 1); while (again(r));
            if (r <= 0) return "no answer";
            if (text[n] == '\n') break;
        }
        while (n && text[n - 1] == '\r') n--;
        text[n] = 0;
        if (!line) ok = !strncmp(text, "HTTP/1.", 7) && !strncmp(text + 8, " 200", 4);
        else if (!n) break;
        else if (!strncmp(text, "Content-Length: ", 16)) {
            sized = true;
            for (const char *p = text + 16; *p >= '0' && *p <= '9'; p++) total = total * 10 + (uint32_t)(*p - '0');
        }
    }
    if (!ok || !sized) return "the server does not have it";
    bool list = !strcmp(path, "/modules.txt");
    uint32_t at = 0, spaces = 0, name = 0;
    while (received < total) {
        do r = tls->read(*s, block + 32 + at, BLOCK - at < total - received ? BLOCK - at : total - received); while (again(r));
        if (r <= 0) return "the transfer broke off";
        for (int i = 0; list && i < r; i++) { /* "module version from path" */
            char c = (char)block[32 + at + (uint32_t)i];
            if (c == '\n') list = false;
            else if (c == ' ') spaces++;
            else if (spaces == 3 && name < sizeof next - 1) next[name++] = c, next[name] = 0;
        }
        at += (uint32_t)r, received += (uint32_t)r;
        if (at < BLOCK && received < total) continue;
        memcpy(block, hash, 32);
        tls->sha256(block, 32 + at, hash);
        at = 0;
    }
    while (again(tls->close_notify(*s))) {}
    return NULL;
}
static void fetch(const tls_config_t *config, const char *path) {
    static const uint8_t to[] = {SERVER_PORT & 255, SERVER_PORT >> 8};
    uint8_t request[2 + sizeof SERVER];
    tls_session_t *s = NULL;
    memcpy(request, to, 2);
    memcpy(request + 2, SERVER, sizeof SERVER - 1);
    if (!++connection) connection = 1;
    ended = broken = false;
    in.size = 0, in_used = 0, total = received = 0;
    memset(hash, 0, sizeof hash);
    progress = core->uptime_ms();
    while (os->queue_receive(answers, &in, 0)) in.size = 0; /* leftovers of the last connection */
    const char *wrong = post(STREAM_OPEN, request, 2 + sizeof SERVER - 1, 5000) ? get(config, &s, path) : "nobody takes care of the network";
    tls->session_free(s);
    post(STREAM_CLOSE, NULL, 0, 1000);
    if (!os->sleep(0)) return;
    if (wrong) {
        core->log(wrong);
        return;
    }
    char text[128], digits[10];
    size_t n = strlen(path), k = 0;
    memcpy(text, path, n);
    memcpy(text + n, ": ", 2);
    n += 2;
    do digits[k++] = (char)('0' + total % 10); while (total /= 10);
    while (k) text[n++] = digits[--k];
    memcpy(text + n, " bytes, ", 8);
    n += 8;
    for (int i = 0; i < 16; i++) text[n++] = "0123456789abcdef"[hash[i / 2] >> (i % 2 ? 0 : 4) & 15];
    text[n] = 0;
    core->log(text);
    os->works();
}
static void run(const task_services_t *services) {
    os = services;
    requests = os->queue_open(QUEUE_TO_NETWORK, sizeof(stream_t), STREAM_LENGTH);
    answers = os->queue_open(QUEUE_FROM_NETWORK, sizeof(stream_t), STREAM_LENGTH);
    tls_config_params_t params = {.size = sizeof params, .role = TLS_CLIENT, .ca = ca_der, .ca_len = sizeof ca_der};
    tls_config_t *config = tls->config_new(&params, NULL);
    if (!requests || !answers || !config || tls->random(&connection, sizeof connection)) {
        core->log("no queues or no memory");
        tls->config_free(config);
        return;
    }
#ifdef TALKS_NONSENSE
    for (uint32_t i = 0; i < 200 && os->sleep(2); i++) {
        stream_t m;
        tls->random(&m, sizeof m);
        if (i % 4) m.kind %= 6;
        if (i % 3) m.connection = connection;
        os->queue_send(requests, &m, 0);
    }
    core->log("has sent nonsense");
    __builtin_trap();
#endif
    while (os->sleep(PAUSE)) {
        fetch(config, "/modules.txt");
        if (*next && os->sleep(0)) fetch(config, next);
        *next = 0;
    }
    tls->config_free(config);
}
static int init(const core_api_t *api) {
    core = api;
    tls = core->find_module(MODULE_ID_MBEDTLS, 1);
    return tls ? 0 : -1;
}
static void deinit(void) {}
static const task_module_t exports = {
    .size = sizeof exports, .services = offsetof(task_services_t, mutex_open), .name = "fetch", .stack = 4096, .priority = 1, .busy_ms = 10000,
    .run = run, .heap = 32768, .proof_ms = PROOF_MS,
};
const module_entry_t module_entry = { init, deinit, &exports };
