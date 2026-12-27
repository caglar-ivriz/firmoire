/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* The chip starts at sector 0. Hand over to the firmware's vector table, which firmware.ld puts into a
 * later sector, so that the registry can use the small sectors in between. */
    .syntax unified
    .thumb
    .section .boot.vectors, "a"
    .word _estack
    .word boot_entry

    .section .boot.text, "ax"
    .global boot_entry
    .thumb_func
    .type boot_entry, %function
boot_entry:
    ldr r0, =_firmware
    ldr r1, =0xE000ED08     /* SCB->VTOR */
    str r0, [r1]
    dsb
    ldr r1, [r0]
    msr msp, r1
    ldr r0, [r0, #4]
    bx r0
    .ltorg
