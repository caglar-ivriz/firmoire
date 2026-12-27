/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* A module in two builds: version 1 runs everywhere, version 2 needs an FPU. Where there is
 * none, or the firmware has not switched it on, the loader must refuse version 2.
 * Then FreeRTOS tasks interrupt each other inside the module: their FPU registers must not
 * get mixed up. */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "board.h"
#include "firmoire_loader.h"
#include "filter_module.h"

#define SYST(n) (*(volatile uint32_t *)(0xE000E010 + (n)))
#define COUNT 1000u
static float in[COUNT], out[COUNT];
static const filter_api_t *filter; /* the running version */
static const core_api_t api = { .size = sizeof api, .find_module = module_find };

static uint32_t run(void) { /* returns a checksum of the exact bits */
    const module_entry_t *m = module_start(MODULE_ID_FILTER, &api);
    if (!m) board_exit(false);
    const filter_api_t *f = m->exports;
    filter = f;
    f->low_pass(in, out, COUNT); /* fills the caches */
    SYST(4) = 0xFFFFFF;
    SYST(8) = 0;
    SYST(0) = 5;
    f->low_pass(in, out, COUNT);
    uint32_t cycles = 0xFFFFFF - SYST(8), sum = 0;
    SYST(0) = 0;
    for (uint32_t i = 0; i < COUNT; i++) {
        uint32_t bits;
        memcpy(&bits, &out[i], 4);
        sum = (sum ^ bits) * 16777619u;
    }
    module_confirm(MODULE_ID_FILTER);
    kprintf("app: %s: checksum %x\n", f->kind(), sum);
#ifdef BOARD_SIMULATED
    (void)cycles; /* means nothing */
#else
    kprintf("app: %u cycles per sample\n", cycles / COUNT);
#endif
    return sum;
}

/* --- tasks --- */
#define TASKS 4u
#define RUN_MS 3000u
#define PART 100u
static struct { float in[PART], want[PART], out[PART]; uint32_t rounds, wrong; } work[TASKS];
static uint32_t switches_inside; /* times that a task found another one inside the module */
static volatile uint32_t inside;

_Noreturn void assert_failed(const char *file, int line) {
    taskDISABLE_INTERRUPTS();
    kprintf("\nassert %s:%d", file, line);
    board_exit(false);
}
void vApplicationStackOverflowHook(TaskHandle_t t, char *name) { (void)t, (void)name; assert_failed("stack", 0); }
void vApplicationMallocFailedHook(void) { assert_failed("heap", 0); }
void vApplicationTickHook(void) {}

static void worker(void *arg) {
    uint32_t n = (uint32_t)arg;
    for (;;) {
        taskENTER_CRITICAL();
        if (inside++) switches_inside++;
        taskEXIT_CRITICAL();
        filter->low_pass(work[n].in, work[n].out, PART);
        taskENTER_CRITICAL();
        inside--;
        taskEXIT_CRITICAL();
        work[n].rounds++;
        work[n].wrong += memcmp(work[n].out, work[n].want, sizeof work[n].out) != 0;
        if (n == 0) vTaskDelay(1); /* the one with high priority interrupts the others */
    }
}
static void judge(void *arg) {
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(RUN_MS));
    taskDISABLE_INTERRUPTS();
    uint32_t rounds = 0, wrong = 0;
    bool all = true;
    for (uint32_t i = 0; i < TASKS; i++) rounds += work[i].rounds, wrong += work[i].wrong, all &= work[i].rounds > 10;
    kprintf("app: %u tasks, %u filter runs, %u times inside at once, %u wrong\n", TASKS, rounds, switches_inside, wrong);
    board_exit(all && !wrong && switches_inside > 10);
}
static _Noreturn void run_tasks(void) {
    for (uint32_t n = 0; n < TASKS; n++) {
        for (uint32_t i = 0; i < PART; i++) work[n].in[i] = in[i] * (float)(n + 1);
        filter->low_pass(work[n].in, work[n].want, PART); /* nobody interrupts yet */
        xTaskCreate(worker, "worker", 256, (void *)n, n == 0 ? 2 : 1, NULL);
    }
    xTaskCreate(judge, "judge", 256, NULL, 3, NULL);
    vTaskStartScheduler();
    board_exit(false);
}

int main(void) {
    board_init();
    registry_load(1);
    for (uint32_t i = 0; i < COUNT; i++) in[i] = (float)((int)(i * 7919 % 2001) - 1000) / 1000;
    if (module_install(STAGING_ADDR) != INSTALL_OK) board_exit(false);
    uint32_t software = run();

    bool fpu = (*(volatile uint32_t *)0xE000ED88 >> 20 & 15) == 15;
    install_result_t r = module_install(STAGING_ADDR + STAGING_SIZE);
    if (!fpu) {
        kprintf("app: no FPU\n");
        if (r != INSTALL_REJECTED) board_exit(false);
        run_tasks();
    }
    if (r != INSTALL_OK || !module_stop(MODULE_ID_FILTER)) board_exit(false);
    bool same = run() == software;
    kprintf("app: %s results\n", same ? "the same" : "DIFFERENT");
    if (!same) board_exit(false);
    run_tasks();
}
