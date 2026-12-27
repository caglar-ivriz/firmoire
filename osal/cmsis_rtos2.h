/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Between osal/cmsis_rtos2.c and the small file for each RTOS under it. */
#ifndef OSAL_CMSIS_RTOS2_H
#define OSAL_CMSIS_RTOS2_H
#include "cmsis_os2.h"
#include "osal.h"
#ifndef OS_MAX_TASKS
#define OS_MAX_TASKS 16u
#endif
struct os_task {
    bool used;
    osThreadId_t id;
    void (*run)(void *);
    void *arg;
    volatile bool finished; /* the API cannot tell a suspended thread from one that waits */
#ifdef OS_PROTECTS
    struct confined *confined; /* confined.h. NULL: it is not */
#endif
};
struct confined;
extern os_task_t os_cmsis_tasks[OS_MAX_TASKS];
/* attr: without the priority. confined: NULL, or the task runs alone in the zone 1 + its place in os_cmsis_tasks[] */
bool os_cmsis_create(os_task_t **handle, void (*run)(void *), void *arg, osThreadAttr_t *attr, uint32_t priority, struct confined *confined);
os_task_t *os_cmsis_task(osThreadId_t id); /* for os_failed(). NULL: a thread of the RTOS itself. Any context */
#endif
