/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* For an RTOS that wants the CMSIS header of the chip: firmware/cmsis_rtos2/RTE_Components.h */
#ifndef DEVICE_H
#define DEVICE_H
#include <stdint.h>
typedef enum { NonMaskableInt_IRQn = -14, SVCall_IRQn = -5, PendSV_IRQn = -2, SysTick_IRQn = -1, UART0_RX_IRQn = 0 } IRQn_Type;
#define __Vendor_SysTickConfig 0
#define __VTOR_PRESENT         1
#define __MPU_PRESENT          1
#define __NVIC_PRIO_BITS       3
extern uint32_t SystemCoreClock;
#if __ARM_ARCH >= 8 /* mps2-an505, an521 */
#define __CM33_REV             0x0000
#define __FPU_PRESENT          1
#define __DSP_PRESENT          1
#define __SAUREGION_PRESENT    1
#include "core_cm33.h"
#else
#define __CM3_REV              0x0201
#include "core_cm3.h"
#endif
#endif
