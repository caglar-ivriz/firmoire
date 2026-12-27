/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "harness.h"
/* Random multi-module life cycles with power cuts. Version v is healthy unless bit 0..1 of its hash say init-fail / never-confirm.
 * Each module is confirmed right after its start, so confirmed versions never fail: then a confirmed version must always remain usable. */
#define NM 4
static int kind(uint32_t id, uint32_t v) { uint32_t h = (id * 7919 + v * 104729) >> 3; h ^= h >> 7; return (h & 7) < 5 ? 0 : (h & 7) == 5 ? 1 : 2; } /* 0 ok 1 initfail 2 unconfirmed */
/* Every third version of modules 2.. needs a version of the module before it. */
static uint32_t needs(uint32_t id, uint32_t v) { return id > 1 && v % 3 == 0 ? 1 + v / 2 : 0; }
static uint32_t dep_ok, dep_wait;
static uint32_t next[NM + 1], conf[NM + 1], floor_[NM + 1];
static int running_v[NM + 1];
static bool waits[NM + 1]; /* its newest confirmed version waits for a module it needs; an older one may stand in */
static uint32_t removals, refused; /* floor_: the highest version ever confirmed */
static bool ready; static uint32_t before, prepared, swaps, large;
/* Did module_prepare() know that this module may come with this many slots? */
static bool foreseen(uint32_t id, uint32_t n) {
    bool any = false;
    for (uint32_t i = 0; i < SLOT_COUNT; i++) if (is_head(i) && !evictable(i)) { any = true; if (reg.slot[i].module_id == id && reg.slot[i].slots == n) return true; }
    return !any && n == 1;
}
static uint32_t broken, crashes, violations, boots, cutsn, installs, none, nullc, maxrun, st[3], together, nullbad;
static void bad(const char *w, uint32_t id, int v) { violations++; P("VIOLATION %s m%u got %d confirmed %u (boot %u, seed %u)\n", w, id, v, conf[id], boots, seed); static int c; if (++c > 10) board_exit(false); }
int main(void) {
    board_init();
    static volatile uint32_t h; static uint32_t streak;
    for (h = 0; h < 150; h++) {
        wipe(); for (int i = 1; i <= NM; i++) next[i] = 1, conf[i] = floor_[i] = 0;
        static volatile uint32_t nb; static uint32_t nmod; nmod = 1 + rnd() % NM;
        for (nb = 0; nb < 120; nb++) {
            boots++;
            if (setjmp(env)) { if (was_cut) { was_cut = 0; cutsn++; } continue; }
            flicker();
            memset(running, 0, sizeof running); erase_running = 0;
            cut_mode = rnd() % 5; ops = 0; cut_at = rnd() % 3 ? 0 : 1 + rnd() % (rnd() % 2 ? 40 : 200);
            /* Sometimes a broken firmware runs for a while: it crashes before it confirms anything. */
            if (!broken && rnd() % 20 == 0) broken = 1 + rnd() % 4;
            if (broken) {
                broken--; crashes++;
                registry_load(2);
                for (uint32_t id = 1; id <= nmod; id++) if (start_v(id) == -2) bad("damaged", id, -2);
                h_reset();
            }
            registry_load(1);
            if (rnd() % 30 == 0) {
                uint32_t id = 1 + rnd() % nmod;
                conf[id] = 0; /* before: a cut may or may not have removed it */
                if (!module_remove(id)) bad("not removed", id, 0);
                removals++;
                if (next[id] > 4) next[id] -= rnd() % 4; /* perhaps older than what was there */
            }
            for (uint32_t id = 1; id <= nmod; id++) {
                int v = start_v(id);
                if (v == -2) bad("damaged", id, v);
                /* While the needed module has an unconfirmed version running, this one may have to wait. */
                uint32_t want = conf[id] ? needs(id, conf[id]) : 0;
                bool wait = want && !module_find(id - 1, want);
                /* Only for a reason: that module is unhealthy, or waits itself. */
                if (wait && !waits[id - 1] && running_v[id - 1] > 0 && kind(id - 1, running_v[id - 1]) == 0) bad("needed module lost", id, v);
                waits[id] = wait;
                if (v < (int)(conf[id] & 0xFF) && conf[id] && !wait) bad("lost confirmed", id, v);
                if (v > 0 && needs(id, v)) { if (module_find(id - 1, needs(id, v))) dep_ok++; else bad("started without its need", id, v); }
                dep_wait += wait; running_v[id] = v;
                if (v > 0) { for (uint32_t o = 1; o < id; o++) if (rng_hi[o] && rng_lo[o] < rng_hi[id] && rng_lo[id] < rng_hi[o]) bad("RAM overlap", id, v); else if (rng_hi[o]) together++; }
                if (v > 0 && kind(id, v) == 0) { module_confirm(id); if ((uint32_t)v > conf[id]) conf[id] = v; if (conf[id] > floor_[id]) floor_[id] = conf[id]; }   /* set after: a cut may or may not have saved it */
            }
            for (uint32_t k = rnd() % 3; k; k--) {
                uint32_t id = 1 + rnd() % nmod, v = next[id];
                if (v > 200) break;
                static const uint32_t rs[] = {16, 1024, 8192, 40000, 60000, 100000, 16};
                need_id = needs(id, v) ? id - 1 : 0; need_ver = needs(id, v);
                if (SLOT_SIZE < 0x1000) { pad = rnd() % 4 ? id * 40 : rnd() % 220; if (pad > 25) large++; }
                mk(id, v, (rs[(id * 5 + v * 3) % 7] / (0x40000u / MODRAM_SIZE) + 16) & ~7u, kind(id, v) == 1);
                ((module_header_t *)pkbuf)->ram_align = 8u << (rnd() % 10); seal((void *)pkbuf);
                static slot_t old[SLOT_COUNT]; memcpy(old, reg.slot, sizeof old); { bool f = foreseen(id, slots_for((void *)pkbuf)); ready = rnd() % 4 == 0 && module_prepare() && f; } before = erases; stream = rnd() % 2; install_result_t r = h_install((uint32_t)pkbuf, sizeof pkbuf); st[r]++;
                if (v < floor_[id]) { refused++; if (r == INSTALL_OK) bad("older version accepted", id, v); }
                if (r == INSTALL_OK && ready) { ready = false; prepared++; if (erases != before) bad("erase in spite of module_prepare", id, v); }
                ready = false;
                if (erase_running) { P("  before install, slots:"); for (int q=0;q<(int)SLOT_COUNT;q++) P(" m%u v%u s%u%s", old[q].module_id, old[q].version, old[q].state, running[q]?"*":""); P("\n"); bad("running slot erased", id, v); erase_running = 0; }
                if (r == INSTALL_OK || rnd() % 4 == 0) next[id]++;
                if (r == INSTALL_OK && rnd() % 2 && running_v[id] > 0 && module_stop(id)) { /* without a reset */
                    int now = start_v(id); swaps++;
                    if (now == -2) bad("damaged after a swap", id, now);
                    if (now < (int)(conf[id] & 0xFF) && conf[id] && !needs(id, conf[id])) bad("lost confirmed in a swap", id, now);
                    if (now > 0 && needs(id, (uint32_t)now) && !module_find(id - 1, needs(id, (uint32_t)now))) bad("started without its need", id, now);
                    for (uint32_t o = 1; o <= nmod; o++) if (o != id && running_v[o] > 0 && rng_hi[o] && rng_lo[o] < rng_hi[id] && rng_lo[id] < rng_hi[o]) bad("RAM overlap after a swap", id, now);
                    running_v[id] = now;
                    if (now > 0 && kind(id, (uint32_t)now) == 0) { module_confirm(id); if ((uint32_t)now > conf[id]) conf[id] = (uint32_t)now; if (conf[id] > floor_[id]) floor_[id] = conf[id]; }
                }
                if (rnd() % 2) break;
            }
            if (rnd() % 3 == 0) module_prepare();
            if (rnd() % 50 == 0) fill_registry(rnd() % 4);
            if (rnd() % 10 == 0) module_forget_bad(1 + rnd() % nmod);
            if (rnd() % 20 == 0) memset(&firmoire_retained, 0, sizeof firmoire_retained);
        }
    }
    P("%u boots, %u cuts, installs none/ok/rejected %u/%u/%u, %u pairs of co-running modules checked, %u starts with needs, %u waits, %u prepared installs, %u swaps, %u boots of a broken firmware, %u larger packages, %u removals, %u older versions tried: done\n", boots, cutsn, st[0], st[1], st[2], together, dep_ok, dep_wait, prepared, swaps, crashes, large, removals, refused);
    board_exit(violations == 0);
}
