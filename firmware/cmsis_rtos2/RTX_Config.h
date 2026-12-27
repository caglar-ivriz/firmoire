/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Options of Keil RTX5 for our firmware. All of them are explained in Config/RTX_Config.h of RTX. */
#ifndef RTX_CONFIG_H_
#define RTX_CONFIG_H_

#define OS_DYNAMIC_MEM_SIZE         8 /* not used: osal/cmsis_rtx.c gives it memory */
#define OS_TICK_FREQ                1000
#define OS_ROBIN_ENABLE             1
#define OS_ROBIN_TIMEOUT            1 /* tasks of the same priority take turns every ms */
#define OS_ISR_FIFO_QUEUE           16
#define OS_OBJ_MEM_USAGE            0
#ifdef OS_PROTECTS /* osal/rtx_confined.c: only the zones */
#define OS_SAFETY_FEATURES          1
#define OS_SAFETY_CLASS             0
#define OS_EXECUTION_ZONE           1
#define OS_THREAD_WATCHDOG          0
#define OS_OBJ_PTR_CHECK            0
#define OS_SVC_PTR_CHECK            0
#ifdef __ASSEMBLER__ /* its handlers come after ours */
#define SVC_Handler                 rtx_svc
#define PendSV_Handler              rtx_pendsv
#define SysTick_Handler             rtx_systick
#endif
#else
#define OS_SAFETY_FEATURES          0
#endif

#define OS_THREAD_OBJ_MEM           0
#define OS_THREAD_NUM               1
#define OS_THREAD_DEF_STACK_NUM     0
#define OS_THREAD_USER_STACK_SIZE   0
#define OS_STACK_SIZE               1024
#define OS_IDLE_THREAD_STACK_SIZE   256
#define OS_IDLE_THREAD_TZ_MOD_ID    0
#define OS_IDLE_THREAD_CLASS        0
#define OS_IDLE_THREAD_ZONE         0
#define OS_STACK_CHECK              1
#define OS_STACK_WATERMARK          1 /* os_task_stack_unused() */
#define OS_PRIVILEGE_MODE           1

#define OS_TIMER_OBJ_MEM            0
#define OS_TIMER_NUM                1
#define OS_TIMER_THREAD_PRIO        40
#define OS_TIMER_THREAD_STACK_SIZE  0 /* no timers */
#define OS_TIMER_THREAD_TZ_MOD_ID   0
#define OS_TIMER_THREAD_CLASS       0
#define OS_TIMER_THREAD_ZONE        0
#define OS_TIMER_CB_QUEUE           0

#define OS_EVFLAGS_OBJ_MEM          0
#define OS_EVFLAGS_NUM              1
#define OS_MUTEX_OBJ_MEM            0
#define OS_MUTEX_NUM                1
#define OS_SEMAPHORE_OBJ_MEM        0
#define OS_SEMAPHORE_NUM            1
#define OS_MEMPOOL_OBJ_MEM          0
#define OS_MEMPOOL_NUM              1
#define OS_MEMPOOL_DATA_SIZE        0
#define OS_MSGQUEUE_OBJ_MEM         0
#define OS_MSGQUEUE_NUM             1
#define OS_MSGQUEUE_DATA_SIZE       0
#endif
