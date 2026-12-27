/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Modules on trial that others already use (module_lend), and firmware that runs the modules' code itself (module_enter). */
#include "harness.h"
static int failed;
#define BOOT(...) do { if (setjmp(env) == 0) { memset(running, 0, sizeof running); registry_load(1); __VA_ARGS__; } } while (0)
#define CHECK(c) do { if (!(c)) { failed++; P("  FAILED line %d: %s\n", __LINE__, #c); } } while (0)
static module_init_t answer[8]; /* for each module */
static uint32_t entered[8];
static module_place_t last;
module_init_t module_enter(const module_place_t *at, const core_api_t *api) {
    (void)api;
    last = *at;
    entered[at->id]++;
    return answer[at->id];
}
enum { LIB = 1, USER = 2 };
static install_result_t in(uint32_t id, uint32_t v) {
    need_id = id == USER ? LIB : 0, need_ver = 1;
    mk(id, v, 64, 0);
    need_id = 0;
    return h_install((uint32_t)pkbuf, sizeof pkbuf);
}
static uint32_t attempts(uint32_t id, uint32_t v) {
    for (uint32_t i = 0; i < SLOT_COUNT; i++) if (is_head(i) && reg.slot[i].module_id == id && reg.slot[i].version == v) return reg.slot[i].attempts;
    return 99;
}
static void begin(const char *t) {
    wipe();
    memset(answer, 0, sizeof answer);
    memset(entered, 0, sizeof entered);
    P("%s\n", t);
    BOOT(CHECK(in(LIB, 1) == INSTALL_OK); CHECK(start_v(LIB) == 1); module_confirm(LIB); CHECK(in(USER, 1) == INSTALL_OK); CHECK(start_v(USER) == 1); module_confirm(USER));
}
static void restart_library(uint32_t v) { CHECK(module_stop(LIB)); CHECK(start_v(LIB) == (int)v); }

static void all(void) {
    begin("what module_enter() learns");
    BOOT(start_v(LIB); CHECK(last.id == LIB && last.version == 1 && !last.need_count); module_confirm(LIB);
         start_v(USER); CHECK(last.id == USER && last.need_count == 1 && last.needs[0] == LIB));

    begin("a library on trial can be used only if it is lent");
    BOOT(CHECK(!module_lend(LIB)); CHECK(start_v(LIB) == 1); module_confirm(LIB); CHECK(in(LIB, 2) == INSTALL_OK); restart_library(2);
         CHECK(!module_find(LIB, 1)); CHECK(start_v(USER) == -1);
         CHECK(module_lend(LIB)); CHECK(module_find(LIB, 2)); CHECK(!module_find(LIB, 3)); CHECK(start_v(USER) == 1); CHECK(!module_stop(LIB));
         module_confirm(LIB); module_confirm(USER); CHECK(!module_on_trial(LIB)));
    BOOT(CHECK(start_v(LIB) == 2); module_confirm(LIB); CHECK(start_v(USER) == 1); module_confirm(USER));

    begin("the user cannot be confirmed before the library");
    BOOT(start_v(LIB); module_confirm(LIB); CHECK(in(LIB, 2) == INSTALL_OK); CHECK(in(USER, 2) == INSTALL_OK); restart_library(2); module_lend(LIB);
         CHECK(start_v(USER) == 2); module_confirm(USER); CHECK(module_on_trial(USER)); module_confirm(LIB); module_confirm(USER); CHECK(!module_on_trial(USER)));

    begin("a lent library ends with module_stop()");
    BOOT(start_v(LIB); module_confirm(LIB); CHECK(in(LIB, 2) == INSTALL_OK); restart_library(2); module_lend(LIB); restart_library(2);
         CHECK(!module_find(LIB, 1)); CHECK(start_v(USER) == -1));

    begin("contained failures of the user count against the library only");
    BOOT(start_v(LIB); module_confirm(LIB); CHECK(in(LIB, 2) == INSTALL_OK); answer[USER] = MODULE_CONTAINED;
         for (int i = 0; i < 2; i++) {
             restart_library(2); module_lend(LIB); entered[USER] = 0;
             CHECK(start_v(USER) == -1); CHECK(entered[USER] == 1); /* not again and again */
         }
         restart_library(1); module_confirm(LIB); answer[USER] = MODULE_HEALTHY; CHECK(start_v(USER) == 1); module_confirm(USER);
         CHECK(in(LIB, 2) == INSTALL_NONE));

    begin("the same with resets, for a confirmed user and a new one");
    for (uint32_t v = 1; v <= 2; v++) {
        BOOT(start_v(LIB); module_confirm(LIB); if (v == 2) CHECK(in(USER, 2) == INSTALL_OK); CHECK(in(LIB, 1 + v) == INSTALL_OK));
        for (int i = 0; i < 2; i++) BOOT(CHECK(start_v(LIB) == (int)(1 + v)); module_lend(LIB); CHECK(start_v(USER) == (int)v); board_reset());
        BOOT(CHECK(start_v(LIB) == 1); module_confirm(LIB); CHECK(attempts(USER, v) == (v == 1)); /* v1: from its first start */ CHECK(start_v(USER) == (int)v); module_confirm(USER));
    }

    begin("with a confirmed library, the user is to blame");
    BOOT(start_v(LIB); module_confirm(LIB); CHECK(!module_lend(LIB) || in(USER, 2) == INSTALL_OK); answer[USER] = MODULE_CONTAINED; entered[USER] = 0;
         CHECK(start_v(USER) == -1); CHECK(entered[USER] == 4)); /* two versions, twice each */
    CHECK(attempts(USER, 2) == 99 && attempts(LIB, 1) == 1);

    begin("not now: an older version is tried, and nobody is blamed");
    BOOT(start_v(LIB); module_confirm(LIB); CHECK(in(USER, 2) == INSTALL_OK); answer[USER] = MODULE_NOT_NOW;
         for (int i = 0; i < 5; i++) { entered[USER] = 0; CHECK(start_v(USER) == -1); CHECK(entered[USER] == 2); CHECK(last.version == 1); }
         CHECK(attempts(USER, 2) == 0); answer[USER] = MODULE_LEFT_OUT; entered[USER] = 0; CHECK(start_v(USER) == -1); CHECK(entered[USER] == 1);
         answer[USER] = MODULE_HEALTHY; CHECK(start_v(USER) == 2));

    begin("variables as new");
    BOOT(CHECK(!module_reset_variables(LIB)); CHECK(start_v(LIB) == 1); uint32_t *ram = (uint32_t *)last.ram; uint32_t first = ram[0];
         memset(ram, 0x11, 64); CHECK(module_reset_variables(LIB)); CHECK(ram[0] == first && ram[1]); for (int i = 2; i < 16; i++) CHECK(!ram[i]));
}
int main(void) {
    board_init();
    all();
    P("--- again, installing as a stream ---\n");
    stream = true;
    all();
    P("%d failures\n", failed);
    board_exit(failed == 0);
}
