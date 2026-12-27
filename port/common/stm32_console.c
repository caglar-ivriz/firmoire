/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Serial port, reset and end of a test run: the same in STM32F4 and STM32F7. */
#include "chip.h"
#include "board.h"
#include "stm32_console.h"

#ifdef USART_ISR_TXE /* STM32F7 */
#define STATUS      (CONSOLE->ISR)
#define TX_EMPTY    USART_ISR_TXE
#define TX_COMPLETE USART_ISR_TC
#define TX_DATA     (CONSOLE->TDR)
#define RX_DATA     (CONSOLE->RDR)
#define IGNORE_OVERRUN USART_CR3_OVRDIS
#else
#define STATUS      (CONSOLE->SR)
#define TX_EMPTY    USART_SR_TXE
#define TX_COMPLETE USART_SR_TC
#define TX_DATA     (CONSOLE->DR)
#define RX_DATA     (CONSOLE->DR)
#define IGNORE_OVERRUN 0
#endif
#ifndef CONSOLE_RING_SECTION
#define CONSOLE_RING_SECTION
#endif

/* A DMA ring collects input while the CPU is busy: 2 KB last 170 ms. */
static CONSOLE_RING_SECTION volatile uint8_t rx_ring[2048];
static uint32_t rx_read;
void console_init(uint32_t clock) {
    RCC->AHB1ENR |= RCC_AHB1ENR_DMA2EN;
    (void)RCC->AHB1ENR;
    CONSOLE->BRR = (clock + 115200 / 2) / 115200;
    CONSOLE_RX_STREAM->PAR = (uint32_t)&RX_DATA;
    CONSOLE_RX_STREAM->M0AR = (uint32_t)rx_ring;
    CONSOLE_RX_STREAM->NDTR = sizeof rx_ring;
    CONSOLE_RX_STREAM->CR = CONSOLE_RX_CHANNEL << DMA_SxCR_CHSEL_Pos | DMA_SxCR_MINC | DMA_SxCR_CIRC | DMA_SxCR_EN;
    CONSOLE->CR3 = USART_CR3_DMAR | IGNORE_OVERRUN;
    CONSOLE->CR1 = USART_CR1_TE | USART_CR1_RE | USART_CR1_UE;
}
int board_getc(void) {
    if (rx_read == (sizeof rx_ring - CONSOLE_RX_STREAM->NDTR) % sizeof rx_ring) return -1;
    __DMB(); /* read the data after the counter */
    uint8_t c = rx_ring[rx_read];
    rx_read = (rx_read + 1) % sizeof rx_ring;
    return c;
}

/* The UART may still be off if a fault happens very early. */
static bool uart_on(void) { return CONSOLE->CR1 & USART_CR1_UE; }
void board_putc(char c) {
    if (!uart_on()) return;
    while (!(STATUS & TX_EMPTY)) {}
    TX_DATA = (uint8_t)c;
}

_Noreturn void board_reset(void) {
    while (uart_on() && !(STATUS & TX_COMPLETE)) {}
    NVIC_SystemReset();
}
_Noreturn void board_exit(bool ok) {
    __disable_irq();
    board_watchdog_feed();
    kprintf("\n=== EXIT %d ===\n", ok ? 0 : 1); /* read by tools/board.py */
    for (;;) board_watchdog_feed();
}
