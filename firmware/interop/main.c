/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* TLS against other implementations (QEMU only). tests/interop.py sends orders over
 * the console and carries the TLS byte stream on UART1. */
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include "board.h"
#include "firmoire_loader.h"
#include "mbedtls_module.h"

#define REG(a) (*(volatile uint32_t *)(a))

/* Order: 'O', then this struct, then host (with NUL), ca, cert, key. */
typedef struct {
    uint32_t role;  /* tls_role_t */
    uint32_t bytes; /* client: send this many and expect them back. A server echoes. */
    uint32_t time;
    uint32_t marker; /* precedes this connection's bytes on UART1 */
    uint32_t host_len, ca_len, cert_len, key_len;
} order_t;
static order_t order;
static uint8_t text[4][4096];
/* The script reports the end of the stream with 'E' and the number of bytes sent, because
 * that message can overtake the last ones. */
static uint32_t received, stream_end;

static volatile uint32_t ms;
void SysTick_Handler(void);
void SysTick_Handler(void) { ms++; }
static uint32_t uptime_ms(void) { return ms; }
static int64_t unix_time(void) { return order.time; }
static void log_msg(const char *m) { kprintf("module: %s\n", m); }
static void *mutex_create(void) { return (void *)1; }
static void mutex_noop(void *m) { (void)m; }
static int entropy(void *buf, size_t len) { /* TEST ONLY: predictable */
    static uint32_t x = 1;
    for (uint8_t *p = buf; len--; p++) {
        x = x * 1664525u + 1013904223u + ms;
        *p = (uint8_t)(x >> 24);
    }
    return 0;
}
static const core_api_t api = {
    .size = sizeof api, .log = log_msg, .calloc = calloc, .free = free,
    .mutex_create = mutex_create, .mutex_destroy = mutex_noop, .mutex_lock = mutex_noop, .mutex_unlock = mutex_noop,
    .uptime_ms = uptime_ms, .unix_time = unix_time, .entropy = entropy,
    .find_module = module_find,
};

static void console_read(void *buf, uint32_t len) {
    for (uint8_t *p = buf; len;) {
        int c = board_getc();
        if (c >= 0) *p++ = (uint8_t)c, len--;
    }
}
static int net_send(void *ctx, const unsigned char *buf, size_t len) {
    (void)ctx;
    for (size_t i = 0; i < len; i++) {
        while (REG(UART1 + 4) & 1) {}
        REG(UART1) = buf[i];
    }
    return (int)len;
}
static int net_recv(void *ctx, unsigned char *buf, size_t len) {
    (void)ctx;
    size_t n = 0;
    while (n < len && (REG(UART1 + 4) & 2)) buf[n++] = (uint8_t)REG(UART1);
    received += n;
    if (n) return (int)n;
    if (board_getc() == 'E') console_read(&stream_end, sizeof stream_end);
    return received >= stream_end ? 0 : TLS_WANT_READ;
}
static bool again(int r) { return r == TLS_WANT_READ || r == TLS_WANT_WRITE; }
static uint8_t pattern(uint32_t i) { return (uint8_t)(i * 31 + (i >> 8)); }

static const mbedtls_api_t *tls;

/* Returns the result that ended the connection; *echoed: bytes that made the round trip. */
static int talk(tls_session_t *s, uint32_t *echoed) {
    static uint8_t out[3000], in[5000];
    uint32_t sent = 0;
    int r;
    if (order.role == TLS_SERVER) {
        for (;;) {
            do r = tls->read(s, in, sizeof in); while (again(r));
            if (r < 0) return r;
            for (int done = 0, w; done < r; done += w) {
                do w = tls->write(s, in + done, (size_t)(r - done)); while (again(w));
                if (w < 0) return w;
            }
            *echoed += (uint32_t)r;
        }
    }
    while (*echoed < order.bytes) {
        uint32_t n = order.bytes - sent;
        if (n > sizeof out) n = sizeof out;
        for (uint32_t i = 0; i < n; i++) out[i] = pattern(sent + i);
        for (uint32_t done = 0; done < n; done += (uint32_t)r) {
            do r = tls->write(s, out + done, n - done); while (again(r));
            if (r < 0) return r;
        }
        sent += n;
        while (*echoed < sent) {
            do r = tls->read(s, in, sizeof in); while (again(r));
            if (r < 0) return r;
            for (int i = 0; i < r; i++, ++*echoed)
                if (in[i] != pattern(*echoed)) return -1; /* wrong data got through */
        }
    }
    return 0;
}

static void run_order(void) {
    received = 0, stream_end = UINT32_MAX;
    console_read(&order, sizeof order);
    uint32_t len[4] = {order.host_len, order.ca_len, order.cert_len, order.key_len};
    for (int i = 0; i < 4; i++) {
        if (len[i] > sizeof text[i]) board_exit(false);
        console_read(text[i], len[i]);
    }
    for (uint32_t last = ~order.marker; last != order.marker;) /* skip leftovers of the last connection */
        if (REG(UART1 + 4) & 2) last = last >> 8 | REG(UART1) << 24;
    net_send(NULL, (const unsigned char *)&order.marker, sizeof order.marker); /* the script skips, too */
    kprintf("@start\n");

    size_t heap = mallinfo().uordblks;
    int error = 0, handshake = 0, result = 0;
    uint32_t flags = 0, echoed = 0;
    tls_config_params_t p = {.size = sizeof p, .role = (tls_role_t)order.role};
    if (len[1]) p.ca = text[1], p.ca_len = len[1];
    if (len[2]) p.cert = text[2], p.cert_len = len[2];
    if (len[3]) p.key = text[3], p.key_len = len[3];
    tls_config_t *c = tls->config_new(&p, &error);
    tls_session_t *s = c ? tls->session_new(c, order.role == TLS_CLIENT ? (char *)text[0] : NULL, net_send, net_recv, NULL, &error) : NULL;
    if (s) {
        do handshake = tls->handshake(s); while (again(handshake));
        flags = tls->verify_flags(s);
        if (!handshake) {
            result = talk(s, &echoed);
            int r;
            do r = tls->close_notify(s); while (again(r));
        }
    }
    tls->session_free(s);
    tls->config_free(c);
    /* Codes are negative or zero, but kprintf has no signed hex. */
    kprintf("@done setup %u handshake %u flags %u result %u echoed %u leaked %d\n", (uint32_t)-error,
            (uint32_t)-handshake, flags, (uint32_t)-result, echoed, (int)(mallinfo().uordblks - heap));
}

int main(void) {
    board_init();
    REG(UART1 + 0x10) = 16;
    REG(UART1 + 0x08) = 3;
    REG(0xE000E014) = CPU_HZ / 1000 - 1;
    REG(0xE000E018) = 0;
    REG(0xE000E010) = 7;
    registry_load(1);
    if (module_install(STAGING_ADDR) == INSTALL_OK) board_reset();
    const module_entry_t *m = module_start(MODULE_ID_MBEDTLS, &api);
    if (!m) board_exit(false);
    module_confirm(MODULE_ID_MBEDTLS);
    tls = m->exports;
    kprintf("@ready\n");
    for (;;) {
        int c = board_getc();
        if (c == 'O') run_order();
        if (c == 'E') console_read(&stream_end, sizeof stream_end); /* came after the end */
    }
}
