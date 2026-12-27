/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* A TCP connection as messages: between a task that has the network (modules/wire) and one that uses it (modules/fetch).
 * One connection at a time. A new meaning or size needs new queue IDs. Neither side trusts the other: check size and kind. */
#ifndef STREAM_QUEUE_H
#define STREAM_QUEUE_H
#include <stdint.h>
#define QUEUE_TO_NETWORK   2u
#define QUEUE_FROM_NETWORK 3u
#define STREAM_LENGTH      8u  /* of each queue */
#define STREAM_DATA_SIZE   252u
enum {
    STREAM_OPEN = 1, /* to the network: ends an older connection. Data: port (2 bytes, low one first), then the host, a name or an address.
                      * Without a host: ask by broadcast where the update server is */
    STREAM_DATA,     /* both ways. May follow STREAM_OPEN at once */
    STREAM_CLOSE,    /* no more data from this side. To the network, it also ends the connection */
    STREAM_FAILED,   /* from the network: no such connection, or it broke. Connection 0: all of them, the network has started anew */
};
typedef struct {
    uint16_t connection; /* chosen by the user of the network, another one each time, not 0. Ignore messages with others */
    uint8_t kind, size;  /* of the data */
    uint8_t data[STREAM_DATA_SIZE];
} stream_t;
#endif
