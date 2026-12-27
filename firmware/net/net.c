/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include <stdlib.h>
#include <string.h>
#include "board.h"
#include "../../port/common/eth.h"
#include "net.h"
#include "../baremetal/certs.h"

#define HOST       "server.firmoire.test" /* in the server's certificate */
#define ASK_PORT   4343                    /* "where is the update server?" */
#define QUESTION   "firmoire update server?"
#define ANSWER     "firmoire update server " /* and its TCP port */
#ifdef BOARD_SIMULATED
#define PATIENCE   5000u                   /* ms without progress */
#else
#define PATIENCE   10000u
#endif

uint32_t uptime_ms(void);

static const lwip_api_t *net;
static const mbedtls_api_t *tls;
static tls_config_t *config;
static const char *problem = "";
static bool link;

static bool fail(const char *why) {
    problem = why;
    return false;
}
const char *net_problem(void) { return problem; }
bool net_link(void) { return link; }
uint32_t net_address(void) { return net ? net->address() : 0; }

void net_pump(void) {
    static uint32_t frame[(ETH_FRAME + 3) / 4];
    static uint32_t looked;
    size_t len;
    board_watchdog_feed();
    if (!net) return;
    if (uptime_ms() - looked >= 200) {
        looked = uptime_ms();
        bool up = eth_link();
        if (up != link) {
            net->link(link = up);
            kprintf("net: cable %s\n", up ? "connected" : "disconnected");
        }
    }
    for (int i = 0; i < 8 && (len = eth_receive(frame)); i++) net->receive(frame, len);
    net->poll();
}

static uint32_t parse(const char *s) { /* "192.168.7.50"; "": 0 */
    uint32_t ip = 0;
    for (int i = 0; i < 4 && *s; i++) {
        ip |= strtoul(s, (char **)&s, 10) << 8 * i;
        if (*s == '.') s++;
    }
    return ip;
}
static uint8_t mac[6];
bool net_start(const lwip_api_t *api) {
    static bool ready;
    if (!ready && !(ready = eth_init(mac))) return fail("no Ethernet hardware");
    net_config_t c = {.size = sizeof c, .hostname = "firmoire", .transmit = eth_transmit,
                      .address = parse(NET_ADDRESS), .mask = parse(NET_MASK)};
    memcpy(c.mac, mac, 6);
    if (api->start(&c)) return fail("lwIP does not start");
    net = api;
    link = false;
    return true;
}
void net_stop(void) { net = NULL; }

bool net_tls_start(const mbedtls_api_t *api) {
    tls_config_params_t c = {.size = sizeof c, .role = TLS_CLIENT, .ca = ca_der, .ca_len = sizeof ca_der};
    tls = api;
    config = tls->config_new(&c, NULL);
    return config != NULL;
}
void net_tls_stop(void) {
    if (tls) tls->config_free(config);
    tls = NULL;
}

/* --- a connection to the server --- */
static uint32_t server;     /* address, 0: not known */
static uint16_t server_port;
static net_socket_t *tcp;
static tls_session_t *session;
static uint32_t progress;   /* time of the last one */

static bool waiting(void) {
    net_pump();
    return link && uptime_ms() - progress < PATIENCE;
}
static int tls_send(void *ctx, const unsigned char *buf, size_t len) {
    (void)ctx;
    int r = net->send(tcp, buf, len);
    if (r > 0) progress = uptime_ms();
    return r == NET_AGAIN ? TLS_WANT_WRITE : r;
}
static int tls_recv(void *ctx, unsigned char *buf, size_t len) {
    (void)ctx;
    int r = net->recv(tcp, buf, len);
    if (r > 0) progress = uptime_ms();
    return r == NET_AGAIN ? TLS_WANT_READ : r;
}
static bool again(int r) { return (r == TLS_WANT_READ || r == TLS_WANT_WRITE) && waiting(); }

/* The certificate decides whether it is the right server, so anybody may answer. */
static bool find_server(void) {
    net_socket_t *s = net->udp_open(0);
    char text[40];
    uint32_t from;
    uint16_t port;
    if (!s) return fail("no memory");
    server = 0;
    for (uint32_t start = uptime_ms(), asked = start - 1000; !server && uptime_ms() - start < 3000 && link; net_pump()) {
        if (uptime_ms() - asked >= 1000) {
            asked = uptime_ms();
#ifdef BOARD_SIMULATED /* QEMU: the host is the gateway; tests/net.py puts the port into memory */
            net->udp_send(s, net->gateway(), (uint16_t)*(volatile uint32_t *)STAGING_ADDR, QUESTION, sizeof QUESTION - 1);
#else
            net->udp_send(s, 0xFFFFFFFFu, ASK_PORT, QUESTION, sizeof QUESTION - 1);
#endif
        }
        int n = net->udp_recv(s, &from, &port, text, sizeof text - 1);
        if (n < 0 || (size_t)n >= sizeof text) continue;
        text[n] = 0;
        if (strncmp(text, ANSWER, sizeof ANSWER - 1)) continue;
        server = from;
        server_port = (uint16_t)atoi(text + sizeof ANSWER - 1);
        kprintf("net: update server at %u.%u.%u.%u port %u\n", from & 255, from >> 8 & 255, from >> 16 & 255, from >> 24, server_port);
    }
    net->close(s);
    return server || fail("no update server answers");
}
static void hang_up(void) {
    if (session) tls->session_free(session);
    if (tcp) net->close(tcp);
    session = NULL;
    tcp = NULL;
}
static bool lost(const char *why) {
    server = 0; /* it may have moved */
    return fail(link ? why : LINK_DOWN_REASON);
}
static bool dial(void) {
    char host[16], *p = host;
    if (!net) return fail("no lwIP");
    if (!link) return fail(LINK_DOWN_REASON);
    if (!net->address()) return fail("no IP address yet");
    if (!server && !find_server()) return false;
    for (int i = 0; i < 4; i++) {
        uint32_t b = server >> 8 * i & 255;
        if (b >= 100) *p++ = (char)('0' + b / 100);
        if (b >= 10) *p++ = (char)('0' + b / 10 % 10);
        *p++ = (char)('0' + b % 10);
        *p++ = i < 3 ? '.' : 0;
    }
    int r;
    progress = uptime_ms();
    tcp = net->tcp_connect(host, server_port);
    if (!tcp) return fail("no memory");
    while ((r = net->send(tcp, "", 0)) == NET_AGAIN && waiting()) {}
    if (r) return lost("the update server does not accept the connection");
    if (!tls) return true;
    session = tls->session_new(config, HOST, tls_send, tls_recv, NULL, &r);
    if (!session) return fail("no memory for TLS");
    do r = tls->handshake(session); while (again(r));
    if (r == TLS_CERT_REJECTED) kprintf("net: certificate rejected, flags %x\n", tls->verify_flags(session));
    return !r || lost("TLS handshake failed");
}

/* --- HTTP --- */
static bool starts_with(const char *line, const char *what) { /* ignores upper and lower case of the line */
    for (; *what; line++, what++)
        if ((*line >= 'A' && *line <= 'Z' ? *line + 32 : *line) != *what) return false;
    return true;
}
static bool get(const char *path, bool (*sink)(const uint8_t *data, uint32_t len, uint32_t total)) {
    static uint8_t buf[1024];
    static const char *const end = " HTTP/1.1\r\nHost: " HOST "\r\nConnection: close\r\n\r\n";
    size_t n = strlen(path), used = 0;
    if (n + strlen(end) + 5 > sizeof buf) return fail("path too long");
    memcpy(buf, "GET ", 4);
    memcpy(buf + 4, path, n);
    strcpy((char *)buf + 4 + n, end);
    n = strlen((char *)buf);
    int r;
    for (size_t sent = 0; sent < n; sent += (size_t)r) {
        do r = tls->write(session, buf + sent, n - sent); while (again(r));
        if (r <= 0) return lost("sending failed");
    }

    /* Header, line by line */
    uint32_t total = 0;
    bool sized = false, ok = false;
    for (int line = 0;; line++) {
        for (used = 0;; used++) {
            if (used == sizeof buf - 1) return fail("bad answer from the server");
            do r = tls->read(session, buf + used, 1); while (again(r));
            if (r <= 0) return lost("no answer from the server");
            if (buf[used] == '\n') break;
        }
        while (used && buf[used - 1] == '\r') used--;
        buf[used] = 0;
        const char *text = (const char *)buf;
        if (!line) ok = starts_with(text, "http/1.") && !strncmp(text + 8, " 200", 4);
        else if (!used) break;
        else if (starts_with(text, "content-length:")) {
            total = strtoul(text + 15, NULL, 10);
            sized = true;
        }
    }
    if (!ok || !sized) return fail("the server does not have it");
    for (uint32_t done = 0; done < total; done += (uint32_t)r) {
        do r = tls->read(session, buf, total - done < sizeof buf ? total - done : sizeof buf); while (again(r));
        if (r <= 0) return lost("the download broke off");
        if (!sink(buf, (uint32_t)r, total)) return fail("refused");
        net_pump();
    }
    return true;
}
bool net_fetch(const char *path, bool (*sink)(const uint8_t *data, uint32_t len, uint32_t total)) {
    bool ok = dial() && get(path, sink);
    hang_up();
    return ok;
}

/* The list: lines with "module version from path", see tools/update_server.py */
static char line[96];
static uint32_t line_len;
static void (*report)(const offer_t *offer);
static bool take_list(const uint8_t *data, uint32_t len, uint32_t total) {
    (void)total;
    for (; len; len--, data++) {
        if (*data != '\n') {
            if (line_len < sizeof line) line[line_len] = (char)*data;
            line_len++;
            continue;
        }
        offer_t o;
        char *p = line;
        if (line_len < sizeof line) {
            line[line_len] = 0;
            o.id = strtoul(p, &p, 10);
            o.version = strtoul(p, &p, 10);
            o.from = strtoul(p, &p, 10);
            if (*p == ' ' && p[1] == '/' && strlen(p + 1) < sizeof o.path) {
                strcpy(o.path, p + 1);
                report(&o);
            }
        }
        line_len = 0;
    }
    return true;
}
bool net_check(void (*wanted)(const offer_t *offer)) {
    line_len = 0;
    report = wanted;
    bool ok = dial() && (!tls || get("/modules.txt", take_list));
    hang_up();
    return ok;
}
