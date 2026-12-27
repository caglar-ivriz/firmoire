/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Keil RTX5 under osal/cmsis_rtos2.c. Its options: firmware/cmsis_rtos2/RTX_Config.h. */
#include "RTE_Components.h"
#include CMSIS_device_header
#include "rtx_os.h"
#include "board.h"
#include "cmsis_rtos2.h"

uint32_t SystemCoreClock = CPU_HZ; /* for its tick */

__NO_RETURN void osRtxIdleThread(void *arg) {
    (void)arg;
    for (;;) {}
}
uint32_t osRtxErrorNotify(uint32_t code, void *object) {
    if (code == osRtxErrorStackOverflow) os_failed("stack overflow", os_cmsis_task(object));
    os_failed("error in RTX", NULL);
}
/* RTX takes its memory from our heap, so that os_heap_free() shows everything */
uint32_t osRtxMemoryInit(void *mem, uint32_t size);
void *osRtxMemoryAlloc(void *mem, uint32_t size, uint32_t type);
uint32_t osRtxMemoryFree(void *mem, void *block);
uint32_t osRtxMemoryInit(void *mem, uint32_t size) { return mem && size; }
void *osRtxMemoryAlloc(void *mem, uint32_t size, uint32_t type) {
    (void)mem, (void)type;
    return os_calloc(1, size);
}
uint32_t osRtxMemoryFree(void *mem, void *block) {
    (void)mem;
    os_free(block);
    return 1;
}
