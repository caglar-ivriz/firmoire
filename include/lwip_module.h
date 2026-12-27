/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* API of the lwIP module: IPv4 with DHCP, DNS, TCP and UDP over one Ethernet port. Firmware needs
 * no lwIP headers. The Ethernet driver stays in the firmware (port/common/eth.h).
 *
 * Not for several tasks: call everything from one task, never from an ISR. No call waits.
 * The firmware passes received frames to receive() and calls poll() at least every 100 ms.
 *
 * IP addresses are uint32_t with the first byte lowest: 10.0.2.2 is 0x0202000A.
 * deinit() ends all connections and gives back all memory. All sockets are invalid then.
 * Heap: about 2 KB, plus up to 6 KB of unread data for each connection. */
#ifndef LWIP_MODULE_H
#define LWIP_MODULE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MODULE_ID_LWIP 7u

#define NET_AGAIN  (-1) /* nothing to do now: try later */
#define NET_FAILED (-2) /* connection refused, reset or timed out, or the name is unknown */

typedef struct net_socket net_socket_t;

typedef struct {
    uint32_t size;          /* sizeof(net_config_t) */
    uint8_t mac[6];
    const char *hostname;   /* for the DHCP server; must stay valid */
    /* Sends one Ethernet frame, without checksum. It is copied or gone when this returns.
     * false: dropped, which is harmless. Must not call the module. */
    bool (*transmit)(const void *frame, size_t len);
    uint32_t address, mask, gateway, dns; /* address 0: by DHCP */
} net_config_t;

typedef struct {
    uint32_t size;
    const char *(*version)(void);
    int (*start)(const net_config_t *config); /* once, after init(); 0 = success */
    void (*link)(bool up);                    /* cable connected; call it at every change */
    void (*receive)(const void *frame, size_t len);
    void (*poll)(void);
    uint32_t (*address)(void);                /* own IP address, 0: none yet */
    uint32_t (*gateway)(void);

    /* host: a name or an address. NULL: no memory. */
    net_socket_t *(*tcp_connect)(const char *host, uint16_t port);
    /* Bytes taken (may be fewer than len), NET_AGAIN (also until connected) or NET_FAILED */
    int (*send)(net_socket_t *s, const void *data, size_t len);
    /* Bytes, 0: the other side has closed, NET_AGAIN or NET_FAILED */
    int (*recv)(net_socket_t *s, void *buf, size_t len);
    void (*close)(net_socket_t *s);           /* data already taken is still sent */

    net_socket_t *(*udp_open)(uint16_t port); /* 0: any. Broadcasts are allowed. close() ends it */
    int (*udp_send)(net_socket_t *s, uint32_t address, uint16_t port, const void *data, size_t len); /* 0 or NET_FAILED */
    /* Size of the datagram (the rest is lost if buf is smaller) or NET_AGAIN. Keeps only the newest one. */
    int (*udp_recv)(net_socket_t *s, uint32_t *address, uint16_t *port, void *buf, size_t len);
} lwip_api_t;
#endif
