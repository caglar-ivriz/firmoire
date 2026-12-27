/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "harness.h"
/* Power cut at every sector erase and programmed word of every loader operation, 5 damage models each,
 * plus a second cut at a random point of the recovery. */
/* With small slots, module 1 needs three (even versions four) and the others one or two. */
static void make(uint32_t id, uint32_t v) {
    if (SLOT_SIZE < 0x1000) pad = id == 1 ? v % 2 ? 130 : 194 : id % 2 * 40;
    mk(id, v, 64, 0);
}
static void inst(uint32_t id, uint32_t v) { make(id, v); if (h_install((uint32_t)pkbuf, sizeof pkbuf) != INSTALL_OK) P("setup install failed %u.%u\n", id, v); }
static void add_good(uint32_t id, uint32_t v) { inst(id, v); memset(running,0,sizeof running); start_v(id); module_confirm(id); memset(running,0,sizeof running); }
enum { FIRST, UPDATE, REUSE_OLD, REUSE_BAD, CONFIRM, MARKBAD, FORGET, TRIAL_START, CRC_BAD, PREPARE, PREPARE_EVICT, REMOVE, NSC };
static const char *names[] = {"first install","update","reuse superseded slot","reuse bad slot","confirm","mark bad (unconfirmed)","forget_bad","trial start","mark bad (CRC)","prepare","prepare, giving up an old version","remove"};
static void mkbad(uint32_t id, uint32_t v) { inst(id, v); for (int i=0;i<3;i++) start_v(id); }
/* Each scenario runs with a nearly full registry sector (room for 0 to 2 changes) or an empty one,
 * and with or without a slot erased in advance. */
static volatile int variant;
#define VARIANTS 7 /* 5 and 6: as 0 and 4, but installed as a stream */
static void setup_state(int sc);
static void setup(int sc) {
    wipe(); registry_load(1);
    stream = variant > 4;
    setup_state(sc);
    /* Preparing gives up the old version that CRC_BAD falls back to. */
    if (variant == 4 || variant == 6) { if (sc != CRC_BAD) module_prepare(); }
    else if (variant && variant < 4) fill_registry((uint32_t)variant - 1);
}
static void setup_state(int sc) {
    if (sc == FIRST) return;
    add_good(1, 1); add_good(2, 1);
    switch (sc) {
    case REUSE_OLD: case PREPARE_EVICT: add_good(1, 2); add_good(1, 3); break;
    case REUSE_BAD: mkbad(1, 2); if (SLOT_COUNT > 3) add_good(3, 1); break;
    case CONFIRM: case TRIAL_START: inst(1, 2); break;
    case MARKBAD: inst(1, 2); start_v(1); start_v(1); break;
    case FORGET: mkbad(1, 2); break;
    case CRC_BAD: case REMOVE: add_good(1, 2); break;
    }
    memset(running, 0, sizeof running);
}
static void pre(int sc) { if (sc == CONFIRM) start_v(1); }
static void act(int sc) {
    switch (sc) {
    case FIRST: make(1, 1); h_install((uint32_t)pkbuf, sizeof pkbuf); break;
    case UPDATE: make(1, 2); h_install((uint32_t)pkbuf, sizeof pkbuf); break;
    case REUSE_OLD: make(1, 4); h_install((uint32_t)pkbuf, sizeof pkbuf); break;
    case REUSE_BAD: make(2, 2); h_install((uint32_t)pkbuf, sizeof pkbuf); break;
    case CONFIRM: start_v(1); module_confirm(1); break;
    case MARKBAD: case TRIAL_START: start_v(1); break;
    case PREPARE: case PREPARE_EVICT: module_prepare(); break;
    case FORGET: module_forget_bad(1); break;
    case REMOVE: module_remove(1); break;
    case CRC_BAD: { int n = newest_slot(1, SLOT_GOOD, SLOT_GOOD); W(slot_addr(n) + 70) = 0; start_v(1); break; }
    }
}
/* lowest acceptable version of module 1/2 at any time after the cut, and after a completed retry */
static const int lo1[] = {-1, 1, 3, 1, 1, 1, 1, 1, 1, 1, 3, -1}, end1[] = {1, 2, 4, 1, 2, 1, 1, 2, 1, 1, 3, -1};
static const int lo2[] = {-1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1}, end2[] = {-1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1};
#define RETRY(sc) ((sc) <= REUSE_BAD || (sc) >= PREPARE)
static int fails, all_fails; static volatile uint32_t cuts, second;
static void fail(int sc, const char *w, int a, int b) { if (fails++ < 20) P("  FAIL %s op %u mode %u: %s v1=%d v2=%d\n", names[sc], ops, cut_mode, w, a, b); }
static int peek(uint32_t id) { /* start without leaving traces: snapshot registry sectors */
    static uint32_t save[2 * SECTOR_SIZE / 4]; memcpy(save, (void*)REGISTRY_ADDR, sizeof save);
    struct firmoire_retained r = firmoire_retained; registry_t g = reg; uint32_t gs = reg_sector, gi = reg_index; typeof(weak) wk = weak;
    int v = start_v(id);
    memcpy((void*)REGISTRY_ADDR, save, sizeof save);
    firmoire_retained = r; reg = g; reg_sector = gs; reg_index = gi; weak = wk; memset(running,0,sizeof running); return v;
}
static void check(int sc, int l1, int l2, const char *w) {
    clear_ram(); registry_load(1); int a = peek(1), b = peek(2);
    if (a < l1 || a == -2 || b < l2 || b == -2) fail(sc, w, a, b);
    if (sc == REMOVE && (!is_known(1, 1) || (a != 2 && a != -1))) fail(sc, "older version accepted", a, b);
    flicker();
}
int main(void) {
    board_init();
    for (uint32_t s = 0; s < SLOT_COUNT * SLOT_SIZE; s += 4) W(SLOT_ADDR + s) = rnd();
    static volatile int sc; static volatile uint32_t total, m, k; static volatile int phase;
    for (variant = CUT_PART; variant < VARIANTS; variant += CUT_PARTS) for (sc = 0; sc < NSC; sc++) {
        fails = 0; uint32_t c0 = cuts;
        cut_at = 0; setup(sc); pre(sc); if (sc==CONFIRM) setup(sc);
        ops = 0; act(sc); total = ops;
        check(sc, end1[sc], end2[sc], "no cut");
        for (m = 0; m < 5; m++) for (k = 1; k <= total; k++) {
            cut_at = 0; setup(sc); phase = 0;
            if (setjmp(env) == 0) { cut_mode = m; ops = 0; cut_at = k; act(sc); fail(sc, "cut not reached", 0, 0); }
            if (phase == 0) { phase = 1; cuts++; check(sc, lo1[sc], lo2[sc], "after cut");
                /* second cut during retry */
                if (RETRY(sc) && setjmp(env) == 0) { registry_load(1); ops = 0; cut_at = 1 + rnd() % total; cut_mode = rnd() % 5; act(sc); }
                if (RETRY(sc)) { cut_at = 0; second++; check(sc, lo1[sc], lo2[sc], "after 2nd cut"); registry_load(1); act(sc); check(sc, end1[sc], end2[sc], "after retry"); }
                else if (sc != CRC_BAD) { registry_load(1); act(sc); check(sc, sc==CONFIRM ? 2 : 1 /* a cut during a trial start uses up one of its two starts */, 1, "after retry"); }
            }
        }
        P("%d %s: %u ops x5 modes, %u cuts, %d failures\n", variant, names[sc], total, cuts - c0, fails); all_fails += fails;
    }
    P("total cuts %u + second cuts %u\n", cuts, second);
    board_exit(all_fails == 0);
}
