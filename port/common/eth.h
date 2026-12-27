/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Ethernet driver of a port (BOARD_HAS_ETHERNET). Polled, for one task. */
#ifndef ETH_H
#define ETH_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ETH_FRAME 1514u /* longest frame, without checksum */

bool eth_init(uint8_t mac[6]); /* returns the own address; false: no working hardware */
bool eth_link(void);           /* cable connected. Call it regularly: it also sets the speed */
bool eth_transmit(const void *frame, size_t len); /* false: dropped */
size_t eth_receive(void *frame); /* ETH_FRAME bytes; 0: nothing has arrived */
#endif
