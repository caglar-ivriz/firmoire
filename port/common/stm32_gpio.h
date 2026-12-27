/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Pins of STM32F4 and STM32F7. Switch on the clock of the port (RCC->AHB1ENR) first. */
#ifndef STM32_GPIO_H
#define STM32_GPIO_H
#include "chip.h"

enum { PIN_INPUT, PIN_OUTPUT, PIN_SPECIAL };         /* special: belongs to a peripheral */
enum { PULL_NONE, PULL_UP, PULL_DOWN };
enum { SPEED_LOW, SPEED_MEDIUM, SPEED_HIGH, SPEED_VERY_HIGH };

/* Writes only if it changes something: the register holds other pins too, which another task may be changing. */
static inline void pin_mode(GPIO_TypeDef *port, uint32_t pin, uint32_t mode) {
    if ((port->MODER >> pin * 2 & 3) != mode) port->MODER = (port->MODER & ~(3u << pin * 2)) | mode << pin * 2;
}
static inline void pin_write(GPIO_TypeDef *port, uint32_t pin, uint32_t high) {
    port->BSRR = 1u << (pin + (high ? 0 : 16));
}
/* The level is set first, so that the pin does not change twice. */
static inline void pin_output(GPIO_TypeDef *port, uint32_t pin, uint32_t high) {
    pin_write(port, pin, high);
    pin_mode(port, pin, PIN_OUTPUT);
}
static inline void pin_special(GPIO_TypeDef *port, uint32_t pin, uint32_t function, uint32_t speed, uint32_t pull) {
    port->AFR[pin / 8] = (port->AFR[pin / 8] & ~(15u << pin % 8 * 4)) | function << pin % 8 * 4;
    port->OSPEEDR = (port->OSPEEDR & ~(3u << pin * 2)) | speed << pin * 2;
    port->PUPDR = (port->PUPDR & ~(3u << pin * 2)) | pull << pin * 2;
    pin_mode(port, pin, PIN_SPECIAL);
}
static inline void pins_special(GPIO_TypeDef *port, uint32_t mask, uint32_t function, uint32_t speed, uint32_t pull) {
    for (uint32_t pin = 0; pin < 16; pin++)
        if (mask >> pin & 1) pin_special(port, pin, function, speed, pull);
}
#endif
