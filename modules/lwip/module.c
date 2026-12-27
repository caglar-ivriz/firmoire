/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* lwIP as a module: see lwip_module.h. */
#include <string.h>
#include "lwip/dhcp.h"
#include "lwip/dns.h"
#include "lwip/etharp.h"
#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/tcp.h"
#include "lwip/timeouts.h"
#include "lwip/udp.h"
#include "netif/ethernet.h"
#include "firmoire_abi.h"
#include "lwip_module.h"

static const core_api_t *core;

/* --- memory: remembers every block, so that deinit() can give back all of it --- */
typedef struct block { struct block *next, *prev; } block_t; /* 8 bytes keep the alignment */
static block_t blocks = {&blocks, &blocks};
void *module_calloc(size_t n, size_t size) {
    if (size && n > (SIZE_MAX - sizeof(block_t)) / size) return NULL;
    block_t *b = core->calloc(1, sizeof *b + n * size);
    if (!b) return NULL;
    b->next = blocks.next;
    b->prev = &blocks;
    b->next->prev = blocks.next = b;
    return b + 1;
}
void *module_malloc(size_t size) { return module_calloc(1, size); }
void module_free(void *p) {
    if (!p) return;
    block_t *b = (block_t *)p - 1;
    b->next->prev = b->prev;
    b->prev->next = b->next;
    core->free(b);
}

/* --- what lwIP needs --- */
_Noreturn void module_assert(const char *message) {
    core->log(message);
    __builtin_trap();
}
uint32_t module_random(void) {
    uint32_t r;
    if (core->entropy(&r, sizeof r)) module_assert("lwip: no random numbers");
    return r;
}
u32_t sys_now(void) { return core->uptime_ms(); }

/* --- network interface --- */
static struct netif netif;
static bool (*transmit)(const void *frame, size_t len);
static err_t output(struct netif *n, struct pbuf *p) {
    static uint8_t frame[1514];
    (void)n;
    if (p->tot_len > sizeof frame) return ERR_BUF;
    pbuf_copy_partial(p, frame, p->tot_len, 0);
#ifdef BROKEN_TCP /* a faulty version, for tests: no TCP segment gets out */
    if (p->tot_len > 23 && frame[12] == 8 && frame[13] == 0 && frame[23] == 6) return ERR_OK;
#endif
    return transmit(frame, p->tot_len) ? ERR_OK : ERR_IF;
}
static err_t setup(struct netif *n) {
    n->name[0] = 'e';
    n->name[1] = 'n';
    n->mtu = 1500;
    n->hwaddr_len = 6;
    n->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET;
    n->output = etharp_output;
    n->linkoutput = output;
    return ERR_OK;
}
static int start(const net_config_t *c) {
    if (transmit || c->size < sizeof *c) return NET_FAILED;
    ip4_addr_t address = {c->address}, mask = {c->mask}, gateway = {c->gateway};
    transmit = c->transmit;
    memcpy(netif.hwaddr, c->mac, 6);
    if (!netif_add(&netif, &address, &mask, &gateway, NULL, setup, ethernet_input)) return NET_FAILED;
    netif_set_hostname(&netif, c->hostname);
    netif_set_default(&netif);
    netif_set_up(&netif);
    if (c->address) {
        ip_addr_t dns = IPADDR4_INIT(c->dns);
        dns_setserver(0, &dns);
    } else if (dhcp_start(&netif) != ERR_OK) {
        return NET_FAILED;
    }
    return 0;
}
static void link(bool up) {
    if (up) netif_set_link_up(&netif);
    else netif_set_link_down(&netif);
}
static void receive(const void *frame, size_t len) {
    if (!transmit || len > 1514) return;
    struct pbuf *p = pbuf_alloc(PBUF_RAW, (u16_t)len, PBUF_RAM);
    if (!p) return; /* like a lost frame */
    pbuf_take(p, frame, (u16_t)len);
    if (netif.input(p, &netif) != ERR_OK) pbuf_free(p);
}
static void poll(void) { sys_check_timeouts(); }
static uint32_t address(void) { return netif_is_link_up(&netif) ? netif_ip4_addr(&netif)->addr : 0; }
static uint32_t gateway(void) { return netif_ip4_gw(&netif)->addr; }

/* --- sockets --- */
struct net_socket {
    struct net_socket *next;
    struct tcp_pcb *tcp; /* NULL: gone, or a UDP socket */
    struct udp_pcb *udp;
    struct pbuf *data;   /* received, not read yet */
    size_t offset;       /* already read from its first buffer */
    uint16_t port, from_port;
    uint32_t from;
    bool connected, ended, failed;
};
static net_socket_t *sockets;
static net_socket_t *socket_new(void) {
    net_socket_t *s = module_calloc(1, sizeof *s);
    if (!s) return NULL;
    s->next = sockets;
    sockets = s;
    return s;
}
static bool exists(const net_socket_t *s) {
    for (const net_socket_t *i = sockets; i; i = i->next)
        if (i == s) return true;
    return false;
}

static err_t on_data(void *arg, struct tcp_pcb *tcp, struct pbuf *p, err_t err) {
    net_socket_t *s = arg;
    (void)tcp, (void)err;
    if (!p) s->ended = true;
    else if (s->data) pbuf_cat(s->data, p);
    else s->data = p;
    return ERR_OK;
}
static err_t on_connected(void *arg, struct tcp_pcb *tcp, err_t err) {
    (void)tcp, (void)err;
    ((net_socket_t *)arg)->connected = true;
    return ERR_OK;
}
static void on_error(void *arg, err_t err) { /* lwIP has already freed it */
    net_socket_t *s = arg;
    (void)err;
    s->tcp = NULL;
    s->failed = true;
}
static void tcp_open(net_socket_t *s, const ip_addr_t *ip) {
    if (!ip || !s->tcp || tcp_connect(s->tcp, ip, s->port, on_connected) != ERR_OK) s->failed = true;
}
static void on_name(const char *name, const ip_addr_t *ip, void *arg) {
    (void)name;
    if (exists(arg)) tcp_open(arg, ip); /* may be closed by now */
}
static net_socket_t *connect_to(const char *host, uint16_t port) {
    net_socket_t *s = socket_new();
    if (!s) return NULL;
    s->port = port;
    s->tcp = tcp_new();
    if (!s->tcp) {
        s->failed = true;
        return s;
    }
    tcp_arg(s->tcp, s);
    tcp_recv(s->tcp, on_data);
    tcp_err(s->tcp, on_error);
    ip_addr_t ip;
    err_t r = dns_gethostbyname(host, &ip, on_name, s);
    if (r == ERR_OK) tcp_open(s, &ip);
    else if (r != ERR_INPROGRESS) s->failed = true;
    return s;
}
static int send(net_socket_t *s, const void *data, size_t len) {
    if (s->failed) return NET_FAILED;
    if (!s->connected) return NET_AGAIN;
    if (!len) return 0;
    if (len > tcp_sndbuf(s->tcp)) len = tcp_sndbuf(s->tcp);
    err_t r = len ? tcp_write(s->tcp, data, (u16_t)len, TCP_WRITE_FLAG_COPY) : ERR_MEM;
    tcp_output(s->tcp);
    return r == ERR_OK ? (int)len : r == ERR_MEM ? NET_AGAIN : NET_FAILED;
}
static size_t take(net_socket_t *s, uint8_t *buf, size_t len) {
    size_t done = 0;
    while (s->data && done < len) {
        struct pbuf *p = s->data;
        size_t n = p->len - s->offset < len - done ? p->len - s->offset : len - done;
        memcpy(buf + done, (const uint8_t *)p->payload + s->offset, n);
        done += n;
        s->offset += n;
        if (s->offset < p->len) break;
        s->offset = 0;
        s->data = p->next;
        if (p->next) pbuf_ref(p->next);
        pbuf_free(p);
    }
    return done;
}
static int recv(net_socket_t *s, void *buf, size_t len) {
    if (!len) return 0;
    size_t n = take(s, buf, len > 0x7FFF ? 0x7FFF : len);
    if (n && s->tcp) tcp_recved(s->tcp, (u16_t)n);
    return n ? (int)n : s->ended ? 0 : s->failed ? NET_FAILED : NET_AGAIN;
}
static void close(net_socket_t *s) {
    if (!s || !exists(s)) return;
    for (net_socket_t **i = &sockets; *i; i = &(*i)->next)
        if (*i == s) { *i = s->next; break; }
    if (s->data) pbuf_free(s->data);
    if (s->udp) udp_remove(s->udp);
    if (s->tcp) {
        tcp_arg(s->tcp, NULL);
        tcp_recv(s->tcp, NULL);
        tcp_err(s->tcp, NULL);
        if (tcp_close(s->tcp) != ERR_OK) tcp_abort(s->tcp);
    }
    module_free(s);
}

static void on_datagram(void *arg, struct udp_pcb *udp, struct pbuf *p, const ip_addr_t *from, u16_t port) {
    net_socket_t *s = arg;
    (void)udp;
    if (s->data) pbuf_free(s->data);
    s->data = p;
    s->offset = 0;
    s->from = ip_2_ip4(from)->addr;
    s->from_port = port;
}
static net_socket_t *udp_open(uint16_t port) {
    net_socket_t *s = socket_new();
    if (!s) return NULL;
    s->udp = udp_new();
    if (!s->udp || udp_bind(s->udp, IP_ANY_TYPE, port) != ERR_OK) {
        close(s);
        return NULL;
    }
    ip_set_option(s->udp, SOF_BROADCAST);
    udp_recv(s->udp, on_datagram, s);
    return s;
}
static int udp_transmit(net_socket_t *s, uint32_t to, uint16_t port, const void *data, size_t len) {
    ip_addr_t ip = IPADDR4_INIT(to);
    struct pbuf *p = len <= 1472 ? pbuf_alloc(PBUF_TRANSPORT, (u16_t)len, PBUF_RAM) : NULL;
    if (!p) return NET_FAILED;
    pbuf_take(p, data, (u16_t)len);
    err_t r = udp_sendto(s->udp, p, &ip, port);
    pbuf_free(p);
    return r == ERR_OK ? 0 : NET_FAILED;
}
static int udp_receive(net_socket_t *s, uint32_t *from, uint16_t *port, void *buf, size_t len) {
    if (!s->data) return NET_AGAIN;
    *from = s->from;
    *port = s->from_port;
    int n = (int)take(s, buf, len);
    if (s->data) pbuf_free(s->data);
    s->data = NULL;
    s->offset = 0;
    return n;
}

/* --- entry --- */
static const char *version(void) { return "lwIP " LWIP_VERSION_STRING; }
static int init(const core_api_t *api) {
    core = api;
    module_random(); /* fails here rather than later */
    lwip_init();
    return 0;
}
static void deinit(void) {
    while (sockets) {
        if (sockets->tcp) { /* tells the other side at once */
            struct tcp_pcb *tcp = sockets->tcp;
            sockets->tcp = NULL;
            tcp_arg(tcp, NULL);
            tcp_err(tcp, NULL);
            tcp_abort(tcp);
        }
        close(sockets);
    }
    while (blocks.next != &blocks) module_free(blocks.next + 1);
}
static const lwip_api_t exports = {
    sizeof exports, version, start, link, receive, poll, address, gateway,
    connect_to, send, recv, close, udp_open, udp_transmit, udp_receive,
};
MODULE_CONTAINS("lwIP " LWIP_VERSION_STRING)
const module_entry_t module_entry = { init, deinit, &exports };
