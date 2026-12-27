/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* SMSC LAN9118, as simulated by QEMU. */
#include <board.h> /* of the port that is built: port/qemu_an505 uses this file as well */
#include "../common/eth.h"

static uint32_t base;
#define REG(offset) (*(volatile uint32_t *)(base + (offset)))
#define RX_DATA   0x00
#define TX_DATA   0x20
#define RX_STATUS 0x40
#define TX_STATUS 0x48
#define BYTE_TEST 0x64
#define TX_CFG    0x70
#define HW_CFG    0x74
#define RX_INFO   0x7C
#define TX_INFO   0x80
#define MAC_CMD   0xA4
#define MAC_DATA  0xA8

static void mac_write(uint32_t reg, uint32_t value) {
    REG(MAC_DATA) = value;
    REG(MAC_CMD) = 0x80000000u | reg;
    while (REG(MAC_CMD) & 0x80000000u) {}
}
bool eth_init(uint8_t mac[6]) {
    static const uint8_t own[6] = {0x02, 0x53, 0x4C, 0x49, 0x43, 0x45};
    base = ETH_BASE;
    if (REG(BYTE_TEST) != 0x87654321u) return false;
    for (int i = 0; i < 6; i++) mac[i] = own[i];
    REG(HW_CFG) = 1; /* reset */
    while (REG(HW_CFG) & 1) {}
    REG(HW_CFG) = 5u << 16 | 1u << 20; /* FIFO sizes; whole frames */
    mac_write(3, own[0] | own[1] << 8 | own[2] << 16 | (uint32_t)own[3] << 24);
    mac_write(2, own[4] | (uint32_t)own[5] << 8);
    mac_write(1, 1u << 20 | 3u << 2); /* full duplex, receiver and transmitter on */
    REG(TX_CFG) = 2;
    return true;
}
bool eth_link(void) { return true; }
bool eth_transmit(const void *frame, size_t len) {
    const uint8_t *p = frame;
    if ((REG(TX_INFO) & 0xFFFF) < len + 16) return false;
    while (REG(TX_INFO) >> 16 & 0xFF) (void)REG(TX_STATUS);
    REG(TX_DATA) = 3u << 12 | len; /* first and last part */
    REG(TX_DATA) = len;
    for (size_t i = 0; i < len; i += 4) {
        uint32_t w = 0;
        for (size_t k = 0; k < 4 && i + k < len; k++) w |= (uint32_t)p[i + k] << 8 * k;
        REG(TX_DATA) = w;
    }
    return true;
}
size_t eth_receive(void *frame) {
    uint8_t *p = frame;
    if (!(REG(RX_INFO) >> 16 & 0xFF)) return 0;
    uint32_t status = REG(RX_STATUS), len = status >> 16 & 0x3FFF; /* with checksum */
    bool good = !(status & 1u << 15) && len > 4 && len - 4 <= ETH_FRAME;
    for (uint32_t i = 0; i < len; i += 4) {
        uint32_t w = REG(RX_DATA);
        for (uint32_t k = 0; k < 4 && good && i + k < len - 4; k++) p[i + k] = (uint8_t)(w >> 8 * k);
    }
    return good ? len - 4 : 0;
}
