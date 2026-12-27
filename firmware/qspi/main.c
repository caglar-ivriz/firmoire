/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Maps the external flash for reading, for tools/board.py backup-qspi. Never writes. */
#include "board.h"
#include "qspi.h"

static uint32_t crc32(const uint8_t *p, uint32_t n) {
    uint32_t crc = UINT32_MAX;
    while (n--) {
        crc ^= *p++;
        for (int i = 0; i < 8; i++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
    }
    return ~crc;
}

int main(void) {
    board_init();
    uint32_t id = qspi_init();
    kprintf("qspi: id %x\n", id);
    if (!id) board_exit(false);
    kprintf("qspi: crc %x\n", crc32((const uint8_t *)QSPI_ADDR, QSPI_SIZE));
    for (uint32_t mb = 0; mb < 16; mb++)
        kprintf("qspi: MB %u crc %x\n", mb, crc32((const uint8_t *)QSPI_ADDR + (mb << 20), 1u << 20));
    uint32_t blank = 0, used = 0;
    for (uint32_t sector = 0; sector < QSPI_SIZE; sector += 0x10000) {
        const uint32_t *p = (const uint32_t *)(QSPI_ADDR + sector);
        uint32_t i = 0;
        while (i < 0x10000 / 4 && p[i] == 0xFFFFFFFF) i++;
        if (i == 0x10000 / 4) { blank++; continue; }
        used++;
        kprintf("qspi: sector %u in use\n", sector / 0x10000);
    }
    kprintf("qspi: %u sectors of 64 KB in use, %u blank\n", used, blank);
    board_exit(true);
}
