/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Ethernet controller of the STM32F746 with the LAN8742A transceiver of the Discovery board (RMII,
 * address 0). Pins as in the board's schematic. */
#include <string.h>
#include "stm32_gpio.h"
#include "../common/eth.h"

#define RX_COUNT 6u
#define TX_COUNT 3u
#define OWN      0x80000000u /* belongs to the controller */
#define BUFFER   1536u

/* The controller does not see the data cache. Every descriptor and buffer has cache lines of
 * its own, which only one side uses at a time. */
typedef struct {
    volatile uint32_t status, control;
    void *buffer;
    void *next;
    uint32_t unused[4];
} __attribute__((aligned(32))) descriptor_t;
static descriptor_t rx[RX_COUNT], tx[TX_COUNT];
static uint8_t rx_buffer[RX_COUNT][BUFFER] __attribute__((aligned(32)));
static uint8_t tx_buffer[TX_COUNT][BUFFER] __attribute__((aligned(32)));
static uint32_t rx_at, tx_at;

static void clean(void *p, size_t n) { SCB_CleanDCache_by_Addr(p, (int32_t)n); }
static void invalidate(void *p, size_t n) { SCB_InvalidateDCache_by_Addr(p, (int32_t)n); }

static bool phy(uint32_t reg, uint32_t *value, bool write) {
    if (write) ETH->MACMIIDR = *value;
    ETH->MACMIIAR = reg << 6 | ETH_MACMIIAR_CR_Div102 | (write ? ETH_MACMIIAR_MW : 0) | ETH_MACMIIAR_MB;
    for (uint32_t i = 0; i < 1000000; i++)
        if (!(ETH->MACMIIAR & ETH_MACMIIAR_MB)) {
            if (!write) *value = ETH->MACMIIDR;
            return true;
        }
    return false;
}
/* Writes to these registers take effect in another clock domain: one must not follow another too soon. */
static void set(volatile uint32_t *reg, uint32_t value) {
    *reg = value;
    (void)*reg;
    for (volatile int i = 0; i < 2000; i++) {}
}

bool eth_init(uint8_t mac[6]) {
    const uint32_t *uid = (const uint32_t *)0x1FF0F420u;
    uint32_t id = uid[0] ^ uid[1] * 31u ^ uid[2] * 1009u;
    mac[0] = 0x02; /* locally administered */
    mac[1] = 0x53;
    for (int i = 0; i < 4; i++) mac[2 + i] = (uint8_t)(id >> 8 * i);

    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOCEN | RCC_AHB1ENR_GPIOGEN;
    RCC->APB2ENR |= RCC_APB2ENR_SYSCFGEN;
    (void)RCC->APB2ENR;
    pins_special(GPIOA, 1u << 1 | 1u << 2 | 1u << 7, 11, SPEED_VERY_HIGH, PULL_NONE);
    pins_special(GPIOC, 1u << 1 | 1u << 4 | 1u << 5, 11, SPEED_VERY_HIGH, PULL_NONE);
    pins_special(GPIOG, 1u << 11 | 1u << 13 | 1u << 14, 11, SPEED_VERY_HIGH, PULL_NONE);
    RCC->AHB1RSTR |= RCC_AHB1RSTR_ETHMACRST;
    SYSCFG->PMC |= SYSCFG_PMC_MII_RMII_SEL;
    (void)SYSCFG->PMC;
    RCC->AHB1RSTR &= ~RCC_AHB1RSTR_ETHMACRST;
    RCC->AHB1ENR |= RCC_AHB1ENR_ETHMACEN | RCC_AHB1ENR_ETHMACTXEN | RCC_AHB1ENR_ETHMACRXEN;
    (void)RCC->AHB1ENR;
    ETH->DMABMR |= ETH_DMABMR_SR;
    for (uint32_t i = 0; ETH->DMABMR & ETH_DMABMR_SR; i++)
        if (i > 10000000) return false; /* no clock from the transceiver */

    uint32_t v = 0;
    if (!phy(2, &v, false) || v != 0x0007) return false; /* SMSC / Microchip */
    v = 1u << 12 | 1u << 9; /* negotiate the speed */
    if (!phy(0, &v, true)) return false;

    set(&ETH->MACA0HR, (uint32_t)mac[5] << 8 | mac[4]);
    set(&ETH->MACA0LR, (uint32_t)mac[3] << 24 | (uint32_t)mac[2] << 16 | (uint32_t)mac[1] << 8 | mac[0]);
    set(&ETH->MACFFR, 0); /* frames for this address and broadcasts */
    for (uint32_t i = 0; i < RX_COUNT; i++)
        rx[i] = (descriptor_t){OWN, 1u << 14 | BUFFER, rx_buffer[i], &rx[(i + 1) % RX_COUNT], {0}};
    for (uint32_t i = 0; i < TX_COUNT; i++)
        tx[i] = (descriptor_t){1u << 20, 0, tx_buffer[i], &tx[(i + 1) % TX_COUNT], {0}};
    clean(rx, sizeof rx);
    clean(tx, sizeof tx);
    invalidate(rx_buffer, sizeof rx_buffer);
    rx_at = tx_at = 0;
    ETH->DMABMR = ETH_DMABMR_AAB | ETH_DMABMR_FB | ETH_DMABMR_USP | 32u << ETH_DMABMR_RDP_Pos | 32u << ETH_DMABMR_PBL_Pos;
    ETH->DMARDLAR = (uint32_t)rx;
    ETH->DMATDLAR = (uint32_t)tx;
    set(&ETH->DMAOMR, ETH_DMAOMR_FTF);
    set(&ETH->DMAOMR, ETH_DMAOMR_RSF | ETH_DMAOMR_TSF); /* whole frames */
    set(&ETH->MACCR, ETH_MACCR_FES | ETH_MACCR_DM | ETH_MACCR_TE | ETH_MACCR_RE);
    set(&ETH->DMAOMR, ETH->DMAOMR | ETH_DMAOMR_ST | ETH_DMAOMR_SR);
    return true;
}

bool eth_link(void) {
    static uint32_t mode;
    uint32_t v;
    if (!phy(1, &v, false) || !(v & 1u << 2) || !(v & 1u << 5)) return false; /* link, negotiated */
    if (!phy(31, &v, false)) return false;
    v = v >> 2 & 7; /* bit 0: 10 Mbit/s, 1: 100, 2: full duplex */
    if (v != mode) {
        mode = v;
        set(&ETH->MACCR, (ETH->MACCR & ~(ETH_MACCR_FES | ETH_MACCR_DM)) | (v & 2 ? ETH_MACCR_FES : 0) | (v & 4 ? ETH_MACCR_DM : 0));
    }
    return true;
}

bool eth_transmit(const void *frame, size_t len) {
    descriptor_t *d = &tx[tx_at];
    invalidate(d, sizeof *d);
    if (d->status & OWN || len > ETH_FRAME) return false;
    memcpy(tx_buffer[tx_at], frame, len);
    clean(tx_buffer[tx_at], len);
    d->control = len;
    d->status = OWN | 7u << 28 | 1u << 20; /* interrupt flag, last, first; chained */
    clean(d, sizeof *d);
    ETH->DMASR = ETH_DMASR_TBUS;
    ETH->DMATPDR = 0; /* look again */
    tx_at = (tx_at + 1) % TX_COUNT;
    return true;
}

size_t eth_receive(void *frame) {
    size_t len = 0;
    while (!len) {
        descriptor_t *d = &rx[rx_at];
        invalidate(d, sizeof *d);
        uint32_t status = d->status;
        if (status & OWN) break;
        size_t n = status >> 16 & 0x3FFF; /* with checksum */
        if (!(status & 1u << 15) && (status >> 8 & 3) == 3 && n > 4 && n - 4 <= ETH_FRAME) { /* no error, complete */
            len = n - 4;
            memcpy(frame, rx_buffer[rx_at], len);
        }
        invalidate(rx_buffer[rx_at], BUFFER);
        d->status = OWN;
        clean(d, sizeof *d);
        rx_at = (rx_at + 1) % RX_COUNT;
    }
    ETH->DMASR = ETH_DMASR_RBUS; /* it stops when all buffers were full */
    ETH->DMARPDR = 0;
    return len;
}
