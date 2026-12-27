/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Modules that need several slots. Flash: 12 slots of 256 bytes. */
#include "harness.h"
static volatile int b;
static int failed;
#define BOOT(...) do { if (setjmp(env) == 0) { memset(running, 0, sizeof running); registry_load(1); __VA_ARGS__; } } while (0)
#define CHECK(c) do { if (!(c)) { failed++; P("  FAILED line %d: %s\n", __LINE__, #c); } } while (0)
/* A package that needs exactly n slots, and fills all of the last one if full. */
static void make(uint32_t id, uint32_t v, uint32_t n, bool full) {
    pad = ((n * SLOT_SIZE - 64 - 20) / FLASH_WRITE_SIZE * FLASH_WRITE_SIZE - 36) / 4 - (full ? 0 : SLOT_SIZE / 4 - 1);
    if (n == 1 && !full) pad = 0;
    mk(id, v, 64, 0);
    CHECK(slots_for((void *)pkbuf) == n);
}
static install_result_t in(uint32_t id, uint32_t v, uint32_t n) {
    make(id, v, n, v % 2);
    return h_install((uint32_t)pkbuf, sizeof pkbuf);
}
static void good(uint32_t id, uint32_t v, uint32_t n) {
    BOOT(CHECK(in(id, v, n) == INSTALL_OK));
    BOOT(CHECK(start_v(id) == (int)v); module_confirm(id));
}
static int at(uint32_t id, uint32_t v) { /* slot of a version, or -1 */
    for (uint32_t i = 0; i < SLOT_COUNT; i++)
        if (is_head(i) && reg.slot[i].module_id == id && reg.slot[i].version == v) return (int)i;
    return -1;
}
static uint32_t package_size(void) { return HDR + ((module_header_t *)pkbuf)->image_size + 4 * ((module_header_t *)pkbuf)->reloc_count; }
static uint32_t used(void) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < SLOT_COUNT; i++) n += reg.slot[i].state != SLOT_EMPTY;
    return n;
}
static void begin(const char *t) { wipe(); pad = 0; need_id = 0; erase_running = 0; cut_at = 0; P("%s\n", t); }

static void all(void) {
    begin("small modules at the bottom, large ones at the top");
    good(1, 1, 1); good(2, 1, 3); good(3, 1, 1); good(4, 1, 2);
    CHECK(at(1, 1) == 0 && at(3, 1) == 1 && at(2, 1) == 9 && at(4, 1) == 7 && used() == 7);
    BOOT(for (int m = 1; m <= 4; m++) { CHECK(start_v(m) == 1); module_confirm(m); }
         CHECK(in(2, 2, 3) == INSTALL_OK); CHECK(at(2, 2) == 4));
    BOOT(CHECK(start_v(2) == 2); module_confirm(2); CHECK(in(2, 3, 3) == INSTALL_OK); CHECK(at(2, 3) == 9 && at(2, 1) < 0));
    BOOT(for (int m = 1; m <= 4; m++) CHECK(start_v(m) == (m == 2 ? 3 : 1)); CHECK(!erase_running));

    begin("sizes at the limits of the slots");
    for (b = 1; b <= (int)SLOT_COUNT; b++) for (int full = 0; full < 2; full++) {
        wipe();
        BOOT(make(1, 1, (uint32_t)b, full); CHECK(h_install((uint32_t)pkbuf, sizeof pkbuf) == INSTALL_OK); CHECK(used() == (uint32_t)b));
        BOOT(CHECK(start_v(1) == 1); CHECK(used() == (uint32_t)b));
    }
    wipe();
    BOOT(make(1, 1, SLOT_COUNT + 1, false); CHECK(h_install((uint32_t)pkbuf, sizeof pkbuf) == INSTALL_REJECTED));

    begin("a version may need more or fewer slots than the last one");
    good(1, 1, 1); good(1, 2, 5); good(1, 3, 2); good(1, 4, 1); good(1, 5, 6); good(1, 6, 1);

    begin("no room: nothing changes, and a removed module makes room");
    good(1, 1, 5); good(2, 1, 4);
    BOOT(CHECK(start_v(1) == 1); module_confirm(1); CHECK(start_v(2) == 1); module_confirm(2);
         uint32_t e = erases; CHECK(in(3, 1, 4) == INSTALL_REJECTED); CHECK(erases == e); CHECK(!module_prepare()); CHECK(in(3, 1, 3) == INSTALL_OK));
    BOOT(CHECK(module_remove(2)); CHECK(used() == 8); CHECK(in(4, 1, 4) == INSTALL_OK); CHECK(in(5, 1, 1) == INSTALL_REJECTED));
    BOOT(CHECK(start_v(1) == 1); CHECK(start_v(3) == 1); CHECK(start_v(4) == 1); CHECK(start_v(2) == -1));

    begin("giving up a large old version frees all its slots");
    good(1, 1, 5); good(1, 2, 3);
    BOOT(CHECK(start_v(1) == 2); module_confirm(1); CHECK(in(2, 1, 5) == INSTALL_OK); CHECK(at(1, 1) < 0 && used() == 8 && at(2, 1) == 7));
    BOOT(CHECK(start_v(1) == 2); CHECK(start_v(2) == 1));

    begin("a bit lost in any slot of an image");
    for (b = 0; b < 4; b++) {
        wipe(); good(1, 1, 1); good(1, 3, 4);
        const int s = at(1, 3);
        CHECK(s == 8);
        uint32_t a = slot_addr((uint32_t)(s + b)) + 100, w = W(a);
        W(a) = w & (w - 1); CHECK(W(a) != w);
        BOOT(CHECK(start_v(1) == 1); module_confirm(1); CHECK(used() == 1); CHECK(in(1, 3, 4) == INSTALL_OK));
        BOOT(CHECK(start_v(1) == 3));
    }

    begin("a large backup stays while there is room, and takes over");
    good(1, 1, 2); good(1, 2, 2); good(2, 1, 1); good(2, 2, 1); good(2, 3, 1); good(2, 4, 1);
    CHECK(at(1, 1) >= 0 && at(2, 1) < 0 && at(2, 3) >= 0);
    BOOT(start_v(1)); BOOT(start_v(1)); /* breaks later */
    BOOT(CHECK(start_v(1) == 1); module_confirm(1); CHECK(start_v(2) == 4); module_confirm(2));

    begin("no erases after module_prepare, for each size");
    good(1, 1, 1); good(2, 1, 3);
    for (b = 2; b < 30; b++) {
        BOOT(CHECK(start_v(1) == b - 1); module_confirm(1); CHECK(start_v(2) == b - 1); module_confirm(2); CHECK(module_prepare());
             uint32_t e = erases; CHECK(module_prepare()); CHECK(e == erases);
             CHECK(in(1, (uint32_t)b, 1) == INSTALL_OK); CHECK(in(2, (uint32_t)b, 3) == INSTALL_OK); CHECK(e == erases);
             CHECK(module_stop(1)); CHECK(start_v(1) == b); module_confirm(1));
        BOOT(CHECK(start_v(1) == b); module_confirm(1); CHECK(start_v(2) == b); module_confirm(2));
    }

    begin("backups are not given up while slots are empty, nor after a failed registry write");
    good(1, 1, 1); good(1, 2, 1); good(2, 1, 1);
    CHECK(at(1, 1) == 0 && at(2, 1) == 2);
    wipe(); good(1, 1, 5); good(1, 2, 3);
    BOOT(flash_bad = true; CHECK(in(2, 1, 5) == INSTALL_REJECTED); flash_bad = false; CHECK(at(1, 1) == 7));

    /* The harness stops at a write to a word or slot that a power cut left unreliable, whatever
     * it reads as. So the packages differ. */
    begin("power cuts in prepared slots, then another package");
    static volatile uint32_t k, n2, k2, total, total2, second, mode;
    second = 0;
    for (mode = 0; mode < 4; mode++) for (k = 1, total = 1; k <= total; k++) for (n2 = 0; n2 < (k % 8 ? 1 : 12); n2++) {
        wipe(); good(1, 1, 3);
        BOOT(CHECK(start_v(1) == 1); module_confirm(1); CHECK(module_prepare()));
        cut_mode = mode;
        BOOT(ops = 0; cut_at = k; CHECK(in(1, 2, 3) == INSTALL_OK); total = ops);
        cut_at = 0;
        if (was_cut) {
            total = k + 1;
            was_cut = 0; /* the erases come first or between two registry writes */
            k2 = n2 > 7 ? n2 - 7 : n2 ? total2 / 2 + n2 - 4 : 0;
            BOOT(ops = 0; cut_at = k2; module_prepare(); if (!n2) total2 = ops);
            second += was_cut;
        }
        cut_at = was_cut = 0;
        BOOT(CHECK(start_v(1) >= 1); module_confirm(1); CHECK(in(1, 5, 3) == INSTALL_OK));
        BOOT(CHECK(start_v(1) == 5));
    }
    CHECK(total > 800 / FLASH_WRITE_SIZE && second > 2000 / FLASH_WRITE_SIZE);

    begin("a power cut at the first word of a slot that becomes the middle of a module");
    for (mode = 0; mode < 4; mode++) for (k = 1; k < 220 * 4 / FLASH_WRITE_SIZE; k++) {
        wipe(); good(1, 1, 2);
        BOOT(CHECK(start_v(1) == 1); module_confirm(1); CHECK(module_prepare()));
        cut_mode = mode;
        BOOT(ops = 0; cut_at = k; CHECK(in(1, 2, 2) == INSTALL_OK && at(1, 2) == 8));
        CHECK(was_cut); cut_at = was_cut = 0;
        BOOT(if (at(1, 2) < 0) { CHECK(in(2, 1, 3) == INSTALL_OK); CHECK(at(2, 1) == 7); });
    }

    begin("a confirmed version that stands in for a newer one is not given up");
    good(1, 1, 1); good(2, 1, 1);
    BOOT(CHECK(start_v(1) == 1); module_confirm(1); need_id = 1; need_ver = 1; CHECK(in(2, 2, 1) == INSTALL_OK); need_id = 0;
         CHECK(start_v(2) == 2); module_confirm(2); CHECK(in(1, 2, 1) == INSTALL_OK); CHECK(in(3, 1, 7) == INSTALL_OK));
    BOOT(CHECK(start_v(1) == 2); /* on trial, so module 2 v2 has to wait */
         make(2, 3, 1, false); mk(2, 3, 64, 1); CHECK(h_install((uint32_t)pkbuf, sizeof pkbuf) == INSTALL_OK);
         CHECK(in(2, 4, 1) == INSTALL_REJECTED)); /* no slot is left */
    BOOT(CHECK(start_v(1) == 2); start_v(2); CHECK(false)); /* v3 fails: reset */
    CHECK(at(2, 1) >= 0);

    begin("module_prepare interrupts a stream, even if it needs other slots");
    good(1, 1, 1);
    BOOT(CHECK(start_v(1) == 1); module_confirm(1); make(2, 1, 4, true);
         const uint32_t size = package_size() + FIRMOIRE_SIGNATURE_SIZE;
         module_stream_begin(NULL); CHECK(module_stream_write(pkbuf, 500)); CHECK(module_prepare());
         CHECK(!module_stream_write((uint8_t *)pkbuf + 500, size - 500)); CHECK(module_stream_end() == INSTALL_REJECTED);
         module_stream_begin(NULL); CHECK(module_stream_write(pkbuf, size)); CHECK(module_stream_end() == INSTALL_OK));

    begin("module_read and module_at across slots");
    for (uint32_t v = 1; v <= 2; v++) { /* v1 fills its slots; the table of v2 starts after a gap if a unit is larger than a word */
        wipe(); good(1, 1, 1); good(2, v, 4);
        BOOT(static uint8_t got[4 * SLOT_SIZE]; make(2, v, 4, v % 2);
             const uint32_t size = package_size();
             for (uint32_t from = 0; from < size; from += 97) {
                 memset(got, 0xEE, sizeof got);
                 CHECK(module_read(2, v, from, got, size - from) && !memcmp(got, (uint8_t *)pkbuf + from, size - from));
             }
             CHECK(!module_read(2, v, 0, got, size + 1)));
    }
    wipe(); good(1, 1, 1); good(2, 1, 4);
    BOOT(
         for (uint32_t i = 8; i < 12; i++) {
             uint32_t id, version, offset;
             CHECK(module_at(slot_addr(i) + 70, &id, &version, &offset) && id == 2 && version == 1 && offset == (i - 8) * SLOT_SIZE + 6);
             CHECK(!module_at(slot_addr(i - 7) + 70, &id, &version, &offset));
         });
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
