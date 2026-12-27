/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* The task that has the network: Ethernet, and TCP/IP from the library module lwIP. Another task gets a TCP connection through two
 * queues (include/stream_queue.h). It sees only what passes through: with TLS, nothing readable. */
#include <stddef.h>
#include <string.h>
#include "firmoire_abi.h"
#include "task_module.h"
#include "lwip_module.h"
#include "stream_queue.h"

#ifndef NET_ADDRESS /* "": by DHCP */
#define NET_ADDRESS ""
#define NET_MASK    ""
#endif
#define ASK_PORT 4343 /* tools/update_server.py */
#define QUESTION "firmoire update server?"
#define ANSWER   "firmoire update server " /* and its port */
#define PATIENCE 15000u /* ms, for an own address, to find the server, and until it accepts the connection */

extern const module_need_t module_needs[];
const module_need_t module_needs[] = {{MODULE_ID_LWIP, 1}, {0, 0}};
static const core_api_t *core;
static const lwip_api_t *net;
static const task_services_t *os;
static void *requests, *answers;

static uint32_t frame[(1514 + 3) / 4];
static stream_t in, out;       /* one message each way that is not finished */
static bool in_waits, out_waits;
static uint32_t in_done;       /* bytes of it that lwIP has */

static uint16_t connection;    /* 0: none */
static net_socket_t *tcp, *finder;
static bool accepted;
static char host[64];
static uint16_t port;
#ifndef PROOF_MS /* until something has come through a connection */
#define PROOF_MS 20000u
#endif
#define UNUSED_MS (PROOF_MS / 2) /* if nobody wants a connection until then, an address has to be enough */
static bool wanted, proven;
static uint32_t since, asked;  /* waiting for an address or the server */

static bool transmit(const void *data, size_t size) { return os->frame_send(data, (uint32_t)size); }
static uint32_t number(const char **s) {
    uint32_t n = 0;
    while (**s >= '0' && **s <= '9') n = n * 10 + (uint32_t)(*(*s)++ - '0');
    return n;
}
static uint32_t address(const char *s) { /* "192.168.7.50", "": 0 */
    uint32_t ip = 0;
    for (int i = 0; i < 4 && *s; i++, s += *s == '.') ip |= (number(&s) & 255) << 8 * i;
    return ip;
}
static void address_text(char out[16], uint32_t ip) {
    for (int i = 0; i < 4; i++) {
        uint32_t b = ip >> 8 * i & 255;
        if (b >= 100) *out++ = (char)('0' + b / 100);
        if (b >= 10) *out++ = (char)('0' + b / 10 % 10);
        *out++ = (char)('0' + b % 10);
        *out++ = i < 3 ? '.' : 0;
    }
}
static void say_address(const char *what, uint32_t ip) {
    char s[48];
    size_t n = strlen(what);
    memcpy(s, what, n);
    address_text(s + n, ip);
    core->log(s);
}

static void answer(uint8_t kind) { /* only when nothing waits */
    out.connection = connection, out.kind = kind, out.size = 0;
    out_waits = true;
}
static void hang_up(void) {
    if (tcp) net->close(tcp);
    if (finder) net->close(finder);
    tcp = finder = NULL;
    accepted = false;
    connection = 0;
}
static void give_up(void) {
    answer(STREAM_FAILED);
    hang_up();
}
static void open(const stream_t *m) {
    size_t n = m->size > 2 ? m->size - 2u : 0;
    hang_up();
    connection = m->connection;
    if (n > sizeof host - 1) n = 0;
    memcpy(host, m->data + 2, n);
    host[n] = 0;
    port = (uint16_t)(m->data[0] | m->data[1] << 8);
    since = core->uptime_ms();
    asked = since - 1000;
}
/* From the request to a connection. Whoever answers the broadcast: TLS decides whether it is the right server. */
static void connect(void) {
    uint32_t now = core->uptime_ms();
    if (tcp && (accepted = net->send(tcp, "", 0) != NET_AGAIN)) return; /* recv() reports it if it failed */
    if (now - since > PATIENCE) { /* until then, everything in the queue has to wait, also the next STREAM_OPEN */
        core->log(tcp ? "the server does not accept the connection" : net->address() ? "no update server answers" : "no IP address");
        give_up();
        return;
    }
    if (tcp || !net->address()) return;
    if (!*host) {
        char text[40];
        uint32_t from;
        uint16_t from_port;
        if (!finder && !(finder = net->udp_open(0))) return;
        if (now - asked >= 1000) {
            asked = now;
            net->udp_send(finder, 0xFFFFFFFFu, ASK_PORT, QUESTION, sizeof QUESTION - 1);
        }
        int n = net->udp_recv(finder, &from, &from_port, text, sizeof text - 1);
        if (n < 0 || (size_t)n >= sizeof text) return;
        text[n] = 0;
        if (strncmp(text, ANSWER, sizeof ANSWER - 1)) return;
        const char *digits = text + sizeof ANSWER - 1;
        port = (uint16_t)number(&digits);
        address_text(host, from);
        net->close(finder);
        finder = NULL;
        say_address("update server found at ", from);
    }
    tcp = net->tcp_connect(host, port);
    if (!tcp) give_up();
}
/* The next request, or the rest of one. False: nothing can be done now. */
static bool work_on_request(void) {
    if (!in_waits) {
        if (!os->queue_receive(requests, &in, 0)) return false;
        in_waits = true, in_done = 0;
        if (in.size > STREAM_DATA_SIZE || !in.connection) in.kind = 0;
    }
    if (in.kind == STREAM_OPEN) {
        wanted = true;
        open(&in);
    } else if (in.connection != connection) {
        if (in.kind == STREAM_DATA) { /* perhaps of a connection before this task was replaced */
            if (out_waits) return false;
            out.connection = in.connection, out.kind = STREAM_FAILED, out.size = 0;
            out_waits = true;
        }
    } else if (in.kind == STREAM_CLOSE) {
        hang_up();
    } else if (in.kind == STREAM_DATA) {
        if (!tcp) return false;
        int n = net->send(tcp, in.data + in_done, in.size - in_done);
        if (n == NET_AGAIN) return false;
        if (n < 0) n = (int)(in.size - in_done); /* recv() reports it, after the data that came before */
        in_done += (uint32_t)n;
        if (in_done < in.size) return true;
    }
    in_waits = false;
    return true;
}
static bool work_on_answer(void) {
    if (!out_waits) {
        if (!tcp) return false;
        int n = net->recv(tcp, out.data, sizeof out.data);
        if (n == NET_AGAIN) return false;
        out.connection = connection, out.size = n > 0 ? (uint8_t)n : 0;
        out.kind = n > 0 ? STREAM_DATA : n ? STREAM_FAILED : STREAM_CLOSE;
        out_waits = true;
        if (n > 0 && !proven) os->works(), proven = true;
        if (n <= 0) hang_up();
    }
    if (!os->queue_send(answers, &out, 0)) return false;
    out_waits = false;
    return true;
}
static void run(const task_services_t *services) {
    static net_config_t config = {.size = sizeof config, .hostname = "firmoire", .transmit = transmit};
    os = services;
    requests = os->queue_open(QUEUE_TO_NETWORK, sizeof(stream_t), STREAM_LENGTH);
    answers = os->queue_open(QUEUE_FROM_NETWORK, sizeof(stream_t), STREAM_LENGTH);
    config.address = address(NET_ADDRESS), config.mask = address(NET_MASK);
    if (!requests || !answers || !os->ethernet(config.mac) || net->start(&config)) {
        core->log("no Ethernet, or no queues");
        return;
    }
    core->log(net->version());
    answer(STREAM_FAILED); /* connection 0: whatever was open is gone */
    bool cable = false;
    uint32_t looked = core->uptime_ms() - 200, own = 0;
    uint32_t begin = core->uptime_ms();
#ifdef CRASHES_LATE /* only if the device has been running for a while, so not again after a restart */
    if (begin > 10000) __builtin_trap();
#endif
    while (os->sleep(1)) {
        if (core->uptime_ms() - looked >= 200) {
            looked = core->uptime_ms();
            bool now = os->cable();
            if (now != cable) {
                net->link(cable = now);
                core->log(cable ? "cable connected" : "cable disconnected");
            }
            if (net->address() != own && (own = net->address())) say_address("own address ", own);
        }
        uint32_t size;
        for (int i = 0; i < 8 && (size = os->frame_receive(frame)); i++) {
#ifndef DEAF
            net->receive(frame, size);
#endif
        }
        net->poll();
        if (!proven && !wanted && own && core->uptime_ms() - begin > UNUSED_MS) os->works(), proven = true;
        if (connection && !accepted && !out_waits) connect();
        for (int i = 0; i < 8 && work_on_request(); i++) {}
        for (int i = 0; i < 8 && work_on_answer(); i++) {}
#ifdef CRASH_AFTER
        if (core->uptime_ms() - begin > CRASH_AFTER) __builtin_trap();
#endif
    }
    hang_up();
    net->poll();
    answer(STREAM_FAILED); /* so that the other task need not wait for it */
    os->queue_send(answers, &out, 0);
}
static int init(const core_api_t *api) {
    core = api;
    net = core->find_module(MODULE_ID_LWIP, 1);
    return net ? 0 : -1;
}
static void deinit(void) {}
static const task_module_t exports = {
    .size = sizeof exports, .services = offsetof(task_services_t, mutex_open), .name = "wire", .stack = 2048, .priority = 3, .busy_ms = 1000, .run = run,
    .heap = 16384, .proof_ms = PROOF_MS,
};
const module_entry_t module_entry = { init, deinit, &exports };
