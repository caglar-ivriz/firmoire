/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Loader state-machine scenarios, each a regression test for a bug that was fixed. */
#include "harness.h"
static volatile int r, b;
static volatile uint32_t core = 1; /* version of the firmware */
static int failed;
#define BOOT(...) do { if (setjmp(env) == 0) { memset(running, 0, sizeof running); registry_load(core); __VA_ARGS__; } } while (0)
#define CHECK(c) do { if (!(c)) { failed++; P("  FAILED line %d: %s\n", __LINE__, #c); } } while (0)
static install_result_t in(uint32_t id, uint32_t v, uint32_t ram, int rc) {
    mk(id, v, ram, rc);
    return h_install((uint32_t)pkbuf, sizeof pkbuf);
}
static void good(uint32_t id, uint32_t v, uint32_t ram) {
    BOOT(CHECK(in(id, v, ram, 0) == INSTALL_OK));
    BOOT(CHECK(start_v(id) == (int)v); module_confirm(id));
}
static void begin(const char *t) { wipe(); need_id = 0; erase_running = 0; cut_at = 0; P("%s\n", t); }

static void all(void);
int main(void) {
    board_init();
    all();
    P("--- again, installing as a stream ---\n");
    stream = true;
    all();
    P("%d failures\n", failed);
    board_exit(failed == 0);
}
static void all(void) {

    begin("fallback version survives an interrupted install");
    good(1, 1, 64); good(1, 2, 64); good(2, 1, 64); good(2, 2, 64);
    BOOT(start_v(1)); BOOT(start_v(1)); /* v2 is never confirmed again */
    BOOT(r = start_v(1); module_confirm(1); CHECK(r == 1);
         ops = 0; cut_mode = 1; cut_at = 40; in(1, 3, 64, 0));
    CHECK(was_cut); was_cut = 0;
    CHECK(erase_running == 0);
    BOOT(start_v(1)); BOOT(start_v(1));
    BOOT(CHECK(start_v(1) == 1));

    begin("confirm only applies to the version that runs");
    good(2, 1, 64); good(2, 2, 64); good(1, 1, 64); good(1, 2, 64);
    BOOT(start_v(1)); BOOT(start_v(1));
    BOOT(CHECK(start_v(1) == 1); in(1, 3, 64, 1); in(1, 4, 64, 1); module_confirm(1);
         for (int i = 0; i < 4; i++) CHECK(reg.slot[i].version < 3 || reg.slot[i].state == SLOT_TRIAL));

    begin("crashes of another firmware do not count against a module");
    good(1, 1, 64); core = 2;
    BOOT(start_v(1)); BOOT(start_v(1)); BOOT(CHECK(start_v(1) == -1)); /* never confirmed */
    core = 1; /* a bootloader brought the old firmware back */
    BOOT(CHECK(start_v(1) == 1); module_confirm(1); CHECK(in(1, 2, 64, 0) == INSTALL_OK));
    core = 2;
    BOOT(CHECK(start_v(1) == 2)); BOOT(CHECK(start_v(1) == 2));
    core = 1;
    BOOT(CHECK(start_v(1) == 2)); BOOT(CHECK(start_v(1) == 2)); BOOT(CHECK(start_v(1) == 1)); /* its own fault after all */
    BOOT(CHECK(in(1, 2, 64, 0) == INSTALL_NONE));

    begin("broken packages are not reinstalled forever");
    good(1, 1, 64); good(2, 1, 64); good(3, 1, 64);
    static volatile int installs;
    installs = 0;
    for (b = 0; b < 60; b++) BOOT(
        if (in(1, 2, 64, 1) == INSTALL_OK) { installs++; h_reset(); }
        if (in(2, 2, 64, 1) == INSTALL_OK) { installs++; h_reset(); }
        for (int m = 1; m <= 3; m++) { r = start_v(m); CHECK(r == 1); module_confirm(m); });
    CHECK(installs == 2);
    BOOT(module_forget_bad(1); CHECK(in(1, 2, 64, 0) == INSTALL_OK); CHECK(in(2, 2, 64, 0) == INSTALL_NONE));

    begin("superseded versions give up their RAM");
    good(1, 1, 200 * 1024); good(1, 2, 4096);
    BOOT(CHECK(in(2, 1, 100 * 1024, 0) == INSTALL_OK));
    BOOT(CHECK(start_v(1) == 2); CHECK(start_v(2) == 1));
    begin("needed versions do not");
    good(1, 1, 200 * 1024); BOOT(in(1, 2, 4096, 0));
    BOOT(CHECK(in(2, 1, 100 * 1024, 0) == INSTALL_REJECTED));
    BOOT(CHECK(start_v(1) == 2));

    begin("a confirmed version survives a core with an older ABI");
    good(1, 1, 64); good(1, 2, 64);
    module_header_t *h = (module_header_t *)slot_addr(1);
    CHECK(reg.slot[1].version == 2);
    h->abi_minor = FIRMOIRE_ABI_MINOR + 1;
    reg.slot[1].image_crc = crc_update(0, h, HDR + h->image_size);
    registry_save();
    for (b = 0; b < 4; b++) BOOT(CHECK(start_v(1) == 1); module_confirm(1));
    h->abi_minor = FIRMOIRE_ABI_MINOR; /* the newer core is back */
    reg.slot[1].image_crc = crc_update(0, h, HDR + h->image_size);
    registry_save();
    BOOT(CHECK(start_v(1) == 2));

    begin("a damaged image falls back and can be installed again");
    good(1, 1, 64); good(1, 2, 64);
    W(slot_addr(1) + 80) = 0;
    BOOT(CHECK(start_v(1) == 1); module_confirm(1); CHECK(in(1, 2, 64, 0) == INSTALL_OK));
    BOOT(CHECK(start_v(1) == 2));

    begin("registry sequence wrap");
    good(1, 1, 64);
    reg.seq = 0xFFFFFFFD; registry_save();
    good(1, 2, 64); good(1, 3, 64);
    BOOT(CHECK(reg.seq < 100); CHECK(start_v(1) == 3));

    begin("a failed registry write keeps the old table, twice in a row");
    good(1, 1, 64);
    for (b = 0; b < 2; b++) {
        BOOT(flash_bad = true; CHECK(in(1, 2, 64, 0) == INSTALL_REJECTED));
        flash_bad = false;
        BOOT(CHECK(start_v(1) == 1); module_confirm(1));
    }
    BOOT(CHECK(in(1, 2, 64, 0) == INSTALL_OK));
    BOOT(CHECK(start_v(1) == 2));

    begin("a forged package changes nothing");
    good(1, 1, 64); good(1, 2, 64); good(1, 3, 64); good(1, 4, 64);
    BOOT(uint32_t e = erases, o = ops; forged = true; CHECK(in(1, 5, 64, 0) == INSTALL_REJECTED);
         CHECK(stream || (erases == e && ops == o))); /* a stream may cost an erase */
    forged = false;
    BOOT(CHECK(start_v(1) == 4); CHECK(in(1, 5, 64, 0) == INSTALL_OK));

    begin("a flash error is reported and harmless");
    good(1, 1, 64);
    BOOT(flash_error = true; CHECK(in(1, 2, 64, 0) == INSTALL_REJECTED));
    flash_error = false;
    BOOT(CHECK(start_v(1) == 1); CHECK(in(1, 2, 64, 0) == INSTALL_OK));

#define NEED(id, v) (need_id = (id), need_ver = (v))
    begin("removing a module makes room");
    good(1, 1, 64); good(1, 2, 64); good(2, 1, 64); good(3, 1, 64);
    BOOT(CHECK(in(4, 1, 64, 0) == INSTALL_OK)); /* in place of module 1 v1: now all are needed */
    BOOT(CHECK(in(5, 1, 64, 0) == INSTALL_REJECTED));
    BOOT(CHECK(start_v(1) == 2); module_confirm(1); CHECK(!module_remove(1)); CHECK(module_remove(4)); CHECK(module_remove(7)));
    BOOT(CHECK(start_v(4) == -1); CHECK(start_v(1) == 2); module_confirm(1); CHECK(in(5, 1, 64, 0) == INSTALL_OK));
    BOOT(flash_bad = true; CHECK(!module_remove(2))); flash_bad = false;
    BOOT(CHECK(start_v(2) == 1); CHECK(start_v(5) == 1); CHECK(start_v(1) == 2));

    begin("a removed module does not come back in an older version");
    good(1, 1, 64); good(1, 3, 64); good(2, 5, 64);
    BOOT(CHECK(in(2, 6, 64, 0) == INSTALL_OK)); /* never confirmed: does not count */
    BOOT(CHECK(module_remove(1)); CHECK(module_remove(2)));
    BOOT(CHECK(start_v(1) == -1); CHECK(in(1, 1, 64, 0) == INSTALL_NONE); CHECK(in(1, 2, 64, 0) == INSTALL_NONE);
         CHECK(in(2, 4, 64, 0) == INSTALL_NONE); CHECK(in(2, 5, 64, 0) == INSTALL_OK); CHECK(in(1, 3, 64, 0) == INSTALL_OK));
    BOOT(CHECK(module_remove(1))); /* again, before it was confirmed */
    BOOT(CHECK(in(1, 2, 64, 0) == INSTALL_NONE); module_forget_bad(1); CHECK(in(1, 2, 64, 0) == INSTALL_NONE));
    BOOT(CHECK(module_forget_removed(1)); CHECK(in(1, 2, 64, 0) == INSTALL_OK));
    good(1, 4, 64);
    BOOT(CHECK(start_v(1) == 4); W(slot_addr((uint32_t)newest_slot(1, SLOT_GOOD, SLOT_GOOD)) + 70) = 0);
    BOOT(start_v(1)); /* damaged: the same version may come again, an older one not */
    BOOT(CHECK(in(1, 3, 64, 0) == INSTALL_NONE); CHECK(in(1, 4, 64, 0) == INSTALL_OK));

    begin("a full list of removed modules forgets nothing");
    for (b = 0; b < (int)REMOVED_COUNT; b++) {
        good(10 + (uint32_t)b % 90, 2, 64);
        BOOT(CHECK(module_remove(10 + (uint32_t)b % 90)));
    }
    good(5, 2, 64);
    BOOT(CHECK(!module_remove(5)));
    BOOT(CHECK(start_v(5) == 2); CHECK(in(10, 1, 64, 0) == INSTALL_NONE));
    good(11, 2, 64); /* is there again, so its entry can be reused */
    BOOT(CHECK(module_remove(5)));
    BOOT(CHECK(in(5, 1, 64, 0) == INSTALL_NONE); CHECK(in(10, 1, 64, 0) == INSTALL_NONE); CHECK(in(11, 1, 64, 0) == INSTALL_NONE));
    BOOT(CHECK(!module_remove(11)); CHECK(module_forget_removed(12)); CHECK(module_remove(11)));

    begin("an entry stays while only an older version is there");
    good(1, 1, 64); good(1, 3, 64);
    BOOT(W(slot_addr((uint32_t)newest_slot(1, SLOT_GOOD, SLOT_GOOD)) + 70) = 0);
    BOOT(CHECK(start_v(1) == 1); module_confirm(1)); /* v3 was damaged */
    for (b = 1; b < (int)REMOVED_COUNT; b++) {
        good(10 + (uint32_t)b % 90, 2, 64);
        BOOT(CHECK(module_remove(10 + (uint32_t)b % 90)));
    }
    good(5, 2, 64);
    BOOT(CHECK(!module_remove(5)); CHECK(in(1, 2, 64, 0) == INSTALL_NONE); CHECK(in(1, 3, 64, 0) == INSTALL_OK));

    begin("listing the modules");
    BOOT(uint32_t id = 0; CHECK(!module_next(&id)); CHECK(id == 0));
    good(3, 1, 64); good(1, 1, 64); good(1, 2, 64); good(9, 1, 64);
    BOOT(uint32_t id = 0; CHECK(module_next(&id) && id == 1); CHECK(module_next(&id) && id == 3);
         CHECK(module_next(&id) && id == 9); CHECK(!module_next(&id)));
    BOOT(uint32_t id = 1; CHECK(module_remove(3)); CHECK(module_next(&id) && id == 9));

    begin("a module needs another one");
    BOOT(NEED(1, 2); CHECK(in(2, 1, 64, 0) == INSTALL_REJECTED)); need_id = 0;
    good(1, 1, 64);
    BOOT(NEED(1, 2); CHECK(in(2, 1, 64, 0) == INSTALL_REJECTED)); need_id = 0;
    good(1, 2, 64);
    BOOT(NEED(1, 2); CHECK(in(2, 1, 64, 0) == INSTALL_OK)); need_id = 0;
    for (b = 0; b < 4; b++) BOOT(CHECK(start_v(2) == -1)); /* not started first: not blamed */
    for (b = 0; b < 2; b++) BOOT(CHECK(start_v(1) == 2); CHECK(!module_find(1, 1)); CHECK(start_v(2) == -1); h_reset());
    CHECK(firmoire_retained.failed[1] == 2); /* never confirmed: v2 is passed over now */
    BOOT(CHECK(start_v(1) == 1); module_confirm(1); CHECK(start_v(2) == -1));
    memset(&firmoire_retained, 0, sizeof firmoire_retained); /* power cycle */
    BOOT(CHECK(start_v(1) == 2); module_confirm(1); CHECK(start_v(2) == 1); module_confirm(2);
         CHECK(module_find(1, 2) && !module_find(1, 3) && !module_find(3, 0)));

    begin("a module falls back together with the one it needs");
    good(1, 1, 64); good(2, 1, 64);
    BOOT(CHECK(in(1, 2, 64, 0) == INSTALL_OK));
    BOOT(CHECK(start_v(1) == 2); module_confirm(1); CHECK(start_v(2) == 1); module_confirm(2);
         NEED(1, 2); CHECK(in(2, 2, 64, 0) == INSTALL_OK)); need_id = 0;
    BOOT(CHECK(start_v(1) == 2); module_confirm(1); CHECK(start_v(2) == 2); module_confirm(2));
    BOOT(start_v(1)); BOOT(start_v(1)); /* module 1 v2 breaks later */
    for (b = 0; b < 3; b++)
        BOOT(CHECK(start_v(1) == 1); module_confirm(1); CHECK(start_v(2) == 1); module_confirm(2));
    memset(&firmoire_retained, 0, sizeof firmoire_retained);
    BOOT(CHECK(start_v(1) == 2); module_confirm(1); CHECK(start_v(2) == 2); module_confirm(2));

    begin("a module that needs the FPU");
    good(1, 1, 64);
    BOOT(NEED(FIRMOIRE_CPU_FPU, 2); CHECK(in(1, 2, 64, 0) == INSTALL_REJECTED);
         has_fpu = 1; CHECK(in(1, 2, 64, 0) == INSTALL_REJECTED);
         has_fpu = 2; CHECK(in(1, 2, 64, 0) == INSTALL_OK);
         NEED(FIRMOIRE_CPU_FPU, 3); CHECK(in(2, 1, 64, 0) == INSTALL_REJECTED);
         has_fpu = 3; CHECK(in(2, 1, 64, 0) == INSTALL_OK);
         NEED(FIRMOIRE_CPU_DSP, 1); CHECK(in(3, 1, 64, 0) == INSTALL_OK);
         NEED(FIRMOIRE_CPU_DSP, 2); CHECK(in(3, 2, 64, 0) == INSTALL_REJECTED);
         NEED(0xFFFFFF77, 1); CHECK(in(3, 2, 64, 0) == INSTALL_REJECTED); need_id = 0);
    BOOT(CHECK(start_v(1) == 2); module_confirm(1); CHECK(module_stop(1)));
    has_fpu = 0; /* a firmware that does not switch it on */
    for (b = 0; b < 4; b++) BOOT(CHECK(start_v(1) == 1); module_confirm(1); CHECK(start_v(2) == -1));
    has_fpu = 2;
    BOOT(CHECK(start_v(1) == 2); module_confirm(1); CHECK(start_v(2) == -1));
    has_fpu = 0;

    begin("a damaged list of needs cannot crash the loader");
    good(1, 1, 64); BOOT(NEED(1, 1); CHECK(in(2, 1, 64, 0) == INSTALL_OK)); need_id = 0;
    static const uint32_t wild[] = {4, 7, 48, 52, 56, 0x3FFC0, 0x40000000, 0xFFFFFFF0, 0xFFFFFFFC, 0};
    for (b = 0; b < 10; b++) {
        static uint32_t saved, regs[2 * SECTOR_SIZE / 4];
        memcpy(regs, (void *)REGISTRY_ADDR, sizeof regs);
        module_header_t *d = (module_header_t *)slot_addr(1);
        saved = d->needs_offset; d->needs_offset = wild[b];
        BOOT(CHECK(start_v(1) == 1); module_confirm(1); CHECK(start_v(2) == -1); CHECK(reg.slot[1].state == SLOT_EMPTY));
        d->needs_offset = saved;
        memcpy((void *)REGISTRY_ADDR, regs, sizeof regs);
    }
    BOOT(CHECK(start_v(1) == 1); module_confirm(1); CHECK(start_v(2) == 1));

    begin("no erases after module_prepare, few without");
    good(1, 1, 64); good(2, 1, 64);
    for (b = 2; b < 40; b++) {
        BOOT(CHECK(start_v(1) == b - 1); module_confirm(1); CHECK(module_prepare()));
        static uint32_t e; e = erases;
        BOOT(CHECK(in(1, (uint32_t)b, 64, 0) == INSTALL_OK));
        BOOT(CHECK(start_v(1) == b); module_confirm(1); CHECK(start_v(2) == 1); module_confirm(2));
        CHECK(erases == e);
    }
    begin("a new version starts without a reset, and an old one comes back");
    good(1, 1, 64);
    BOOT(CHECK(start_v(1) == 1); module_confirm(1);
         for (b = 2; b < 30; b++) {
             CHECK(module_prepare()); CHECK(in(1, (uint32_t)b, 64, 0) == INSTALL_OK);
             CHECK(module_stop(1) && !module_stop(1)); CHECK(start_v(1) == b); module_confirm(1);
         }
         CHECK(in(1, 30, 64, 1) == INSTALL_OK); CHECK(module_stop(1)); start_v(1); CHECK(false)); /* init fails: reset */
    BOOT(start_v(1)); /* fails again */
    BOOT(CHECK(start_v(1) == 29); module_confirm(1));
    begin("a module that is needed cannot be stopped");
    good(1, 1, 64);
    BOOT(CHECK(start_v(1) == 1); module_confirm(1); NEED(1, 1); CHECK(in(2, 1, 64, 0) == INSTALL_OK); need_id = 0;
         CHECK(start_v(2) == 1); module_confirm(2); CHECK(!module_stop(1)); CHECK(module_stop(2)); CHECK(module_stop(1));
         CHECK(!module_find(1, 1)); CHECK(!module_stop(3)));

    begin("incomplete, overlong and abandoned streams");
    good(1, 1, 64);
    BOOT(CHECK(start_v(1) == 1); module_confirm(1); mk(1, 2, 64, 0);
         const uint32_t size = 64 + 20 + 36 + 64;
         for (uint32_t n = 0; n < size; n++) {
             module_stream_begin(NULL); CHECK(module_stream_write(pkbuf, n)); CHECK(module_stream_end() == INSTALL_REJECTED);
         }
         CHECK(module_stream_end() == INSTALL_NONE);
         module_stream_begin(NULL); CHECK(!module_stream_write(pkbuf, size + 1)); CHECK(module_stream_end() == INSTALL_REJECTED);
         module_stream_begin(NULL); CHECK(module_stream_write(pkbuf, 100)); CHECK(module_prepare());
         module_stream_begin(NULL); CHECK(module_stream_write(pkbuf, size)); CHECK(module_prepare()); /* takes the slot away */
         CHECK(module_stream_end() == INSTALL_REJECTED);
         module_stream_begin(NULL); CHECK(module_stream_write(pkbuf, size)); CHECK(module_stream_end() == INSTALL_OK));
    BOOT(CHECK(start_v(1) == 2); module_confirm(1));

    begin("a slot word that was not programmed correctly");
    static uint32_t losses; losses = 0;
    for (b = 0; b < 64 + 36 + 20; b += 4) {
        wipe(); good(1, 1, 64);
        slot_bad = slot_addr(1) + (uint32_t)b; slot_lost = 0;
        BOOT(CHECK(start_v(1) == 1); module_confirm(1);
             CHECK(in(1, 2, 64, 0) == (slot_lost ? INSTALL_REJECTED : INSTALL_OK)));
        losses += slot_lost; slot_bad = 0;
    }
    CHECK(losses > 20);

    begin("module_read returns the original package");
    good(1, 1, 64); good(1, 2, 128); good(2, 1, 64);
    for (b = 1; b <= 2; b++) BOOT(
        static uint8_t got[256];
        mk(1, (uint32_t)b, 64u * (uint32_t)b, 0);
        const uint32_t size = 64 + 36 + 20;
        CHECK(module_read(1, (uint32_t)b, 0, got, size) && !memcmp(got, pkbuf, size));
        CHECK(!module_read(1, (uint32_t)b, 0, got, size + 1));
        CHECK(!module_read(1, (uint32_t)b, 0xFFFFFFF0, got, 0x20) && !module_read(1, 3, 0, got, 4));
        for (uint32_t from = 0; from <= size; from++)
            for (uint32_t n = 0; n <= size - from; n++) {
                memset(got, 0xEE, sizeof got);
                CHECK(module_read(1, (uint32_t)b, from, got + 8, n) && !memcmp(got + 8, (uint8_t *)pkbuf + from, n));
                CHECK(got[7] == 0xEE && got[8 + n] == 0xEE);
            });

    begin("a prepared slot that is not blank any more is erased again");
    good(1, 1, 64); BOOT(CHECK(module_prepare()));
    W(slot_addr(2) - 4) = 0; /* end of the prepared slot */
    BOOT(CHECK(start_v(1) == 1); CHECK(in(1, 2, 64, 0) == INSTALL_OK));
    BOOT(CHECK(start_v(1) == 2); CHECK(W(slot_addr(2) - 4) == 0xFFFFFFFF || reg.slot[1].state == SLOT_EMPTY));

}
