/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* FreeRTOS configuration of the Firmoire test firmware (all boards), also used by firmware/ota. */
#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H
#include <stdint.h>
#include "board.h"

/* board.c's vector table looks for these names. */
#ifdef OS_PROTECTS /* osal/freertos_confined.c is in between */
#define vPortSVCHandler     freertos_svc
#define xPortPendSVHandler  freertos_pendsv
#if __ARM_ARCH >= 8 /* these ports use the final names */
#define SVC_Handler         freertos_svc
#define PendSV_Handler      freertos_pendsv
#endif
#define configCHECK_HANDLER_INSTALLATION 0
#define configUSE_APPLICATION_TASK_TAG   1
#define configKERNEL_PROVIDED_STATIC_MEMORY 1
void os_switched_in(void *tag);
#define traceTASK_SWITCHED_IN() os_switched_in((void *)pxCurrentTCB->pxTaskTag)
#else
#define vPortSVCHandler     SVC_Handler
#define xPortPendSVHandler  PendSV_Handler
#endif
#ifndef OS_CMSIS
#define xPortSysTickHandler SysTick_Handler
#elif __ARM_ARCH >= 8 /* Arm's layer has the handler, and calls the one of the kernel */
#define SysTick_Handler     xPortSysTickHandler
#endif

#if __ARM_ARCH >= 8 /* Cortex-M33: the ports ARM_CM33_NTZ. Everything runs in the state in which the processor starts */
#define configENABLE_TRUSTZONE   0
#define configRUN_FREERTOS_SECURE_ONLY 1
#define configENABLE_MPU         0
#ifdef __ARM_FP
#define configENABLE_FPU         1
#else
#define configENABLE_FPU         0
#endif
#endif

#ifdef __riscv
#define configMTIME_BASE_ADDRESS    MTIME_ADDR
#define configMTIMECMP_BASE_ADDRESS MTIMECMP_ADDR
#define configISR_STACK_SIZE_WORDS  512
void freertos_take_traps(void); /* port/common/freertos_riscv.c */
#define traceSTARTING_SCHEDULER(idle_tasks) ((void)(idle_tasks), freertos_take_traps())
#endif

#define configCPU_CLOCK_HZ       CPU_HZ
#ifndef configTICK_RATE_HZ
#define configTICK_RATE_HZ       10000u    /* far above normal, to switch tasks often */
#endif
#define configTICK_TYPE_WIDTH_IN_BITS TICK_TYPE_WIDTH_32_BITS
#define configUSE_PREEMPTION     1
#define configUSE_TIME_SLICING   1
#ifdef OS_CMSIS /* what Arm's CMSIS-RTOS2 layer asks for */
#define configMAX_PRIORITIES     56
#define configUSE_PORT_OPTIMISED_TASK_SELECTION 0
#define configUSE_OS2_TIMER               0
#define configUSE_OS2_EVENTFLAGS_FROM_ISR 0
#define INCLUDE_xTaskDelayUntil           1
#define INCLUDE_xTaskGetSchedulerState    1
#define INCLUDE_xTaskAbortDelay           1
#else
#define configMAX_PRIORITIES     6
#endif
#define configMINIMAL_STACK_SIZE 128u      /* words */
#define configMAX_TASK_NAME_LEN  12
#define configIDLE_SHOULD_YIELD  1

#define configSUPPORT_DYNAMIC_ALLOCATION 1
#ifdef OS_PROTECTS
#define configSUPPORT_STATIC_ALLOCATION  1
#else
#define configSUPPORT_STATIC_ALLOCATION  0
#endif
#ifndef configTOTAL_HEAP_SIZE
#define configTOTAL_HEAP_SIZE    (192u * 1024u)
#endif
#define configUSE_MUTEXES        1
#define configUSE_COUNTING_SEMAPHORES 1
#define configUSE_TIMERS         0
#define configUSE_EVENT_GROUPS   0
#define configUSE_IDLE_HOOK      0
#define configUSE_TICK_HOOK      1
#define configUSE_TRACE_FACILITY 1 /* task numbers, for the trace hooks below */

#define configCHECK_FOR_STACK_OVERFLOW 2
#define configUSE_MALLOC_FAILED_HOOK   1
_Noreturn void assert_failed(const char *file, int line);
#define configASSERT(x) do { if (!(x)) assert_failed(__FILE__, __LINE__); } while (0)

#define configKERNEL_INTERRUPT_PRIORITY      255u
#define configMAX_SYSCALL_INTERRUPT_PRIORITY 0x80u /* valid for any number of priority bits */

#define INCLUDE_vTaskDelay                  1
#define INCLUDE_vTaskDelete                 1
#define INCLUDE_vTaskSuspend                1 /* portMAX_DELAY waits forever */
#define INCLUDE_uxTaskGetStackHighWaterMark 1
#define INCLUDE_eTaskGetState               1
#define INCLUDE_uxTaskPriorityGet           1
#define INCLUDE_vTaskPrioritySet            1
#define INCLUDE_xSemaphoreGetMutexHolder    1
#define INCLUDE_xTaskGetCurrentTaskHandle   1

#ifndef NO_SWITCH_TRACE
/* Called in PendSV: r4-r11 and the exception frame are on the old task's stack. */
void trace_out(const volatile uint32_t *sp, uint32_t task);
void trace_in(uint32_t task);
#define traceTASK_SWITCHED_OUT() trace_out(pxCurrentTCB->pxTopOfStack, pxCurrentTCB->uxTaskNumber)
#define traceTASK_SWITCHED_IN()  trace_in(pxCurrentTCB->uxTaskNumber)
#endif
#endif
