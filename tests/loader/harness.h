/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Test harness. Runs the unmodified loader.c inside one QEMU boot: reset = longjmp, flash with a
 * power-cut model covering erases (per sector) and torn words. Include first. */
#ifndef HARNESS_H
#define HARNESS_H
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#define board_reset h_reset
#define flash_erase h_erase
#define flash_program h_program
#define kprintf h_printf
#include <stdint.h>
static uint32_t h_scs(uint32_t offset);
#define SCS h_scs
#define LOADER_TEST_CPU /* RISC-V has no such levels, but the same rules can be tested there */
#include "../../loader/loader.c"
#undef kprintf
void kprintf(const char *f, ...);
/* Stands in for the real check, which firmware/signature tests. */
static bool forged;
static uint32_t has_fpu; /* 0: a Cortex-M3; or the level of the FPU */
static uint32_t h_scs(uint32_t offset) {
    switch (offset) {
    case 0xD6C: return has_fpu ? 0x01111131 : 0x01111110;
    case 0xD88: return has_fpu ? 15u << 20 : 0;
    case 0xF40: return has_fpu == 3 ? 0x10110221 : 0x10110021;
    case 0xF48: return has_fpu > 1 ? 0x40 : 0;
    }
    return 0;
}
static uint32_t verify_calls;
bool firmoire_verify(const void *data, size_t len, const uint8_t signature[FIRMOIRE_SIGNATURE_SIZE]) {
    verify_calls++;
    if ((const uint8_t *)data + len != signature || len + FIRMOIRE_SIGNATURE_SIZE > STAGING_SIZE) {
        kprintf("BAD VERIFY RANGE\n");
        board_exit(false);
    }
    (void)*(const volatile uint8_t *)(signature + FIRMOIRE_SIGNATURE_SIZE - 1); /* must be readable */
    return !forged;
}
void firmoire_hash_start(firmoire_hash_t *hash) { hash->opaque[0] = 0; }
void firmoire_hash_add(firmoire_hash_t *hash, const void *data, size_t len) { (void)data; hash->opaque[0] += len; }
bool firmoire_verify_hash(firmoire_hash_t *hash, const uint8_t signature[FIRMOIRE_SIGNATURE_SIZE]) {
    (void)signature;
    verify_calls++;
    if (hash->opaque[0] != HDR + 4 * pkg.h.reloc_count + pkg.h.image_size) { kprintf("BAD HASH LENGTH\n"); board_exit(false); }
    return !forged;
}
#define P kprintf
#ifndef SEED
#define SEED 12345
#endif
static jmp_buf env; static int verbose;
static uint32_t ops, cut_at, cut_mode, seed = SEED, was_cut;
static bool flash_error; /* erases report failure */
static bool flash_bad; /* registry words silently lose bits */
static uint32_t slot_bad, slot_lost; /* so does the slot word at this address; it happened */
static uint32_t erase_running, erases; static const char *ctx = "";
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
void h_printf(const char *f, ...) { if (!verbose) return; va_list a; va_start(a, f); kvprintf(f, a); va_end(a); }
_Noreturn void h_reset(void) { longjmp(env, 1); }
static void clear_ram(void) { memset(&reg, 0xA5, sizeof reg); memset(running, 0, sizeof running); memset(&pkg, 0, sizeof pkg); }
/* Installs a package from memory, or as a stream in pieces of random size. */
static bool stream;
static __attribute__((unused)) install_result_t h_install(uint32_t package, uint32_t most) {
    const module_header_t *h = (const module_header_t *)package;
    if (!stream) return module_install(package);
    static uint32_t r = 77; /* not rnd(): cut points must not depend on it */
    uint32_t size = HDR + 4 * h->reloc_count + h->image_size + FIRMOIRE_SIGNATURE_SIZE;
    if (size > most) size = most;
    module_stream_begin(NULL);
    for (uint32_t at = 0, n; at < size; at += n) {
        r = r * 1664525 + 1013904223;
        n = 1 + (r >> 16) % (r >> 31 ? 1024 : 40);
        if (n > size - at) n = size - at;
        if (!module_stream_write((const uint8_t *)package + at, n)) break;
    }
    return module_stream_end();
}
static _Noreturn void power(void) { was_cut = 1; cut_at = 0; memset(&firmoire_retained, 0x77, sizeof firmoire_retained); longjmp(env, 1); }
#define W(a) (*(volatile uint32_t *)(a))
static void in_flash(uint32_t a, uint32_t n) {
    bool r = a >= REGISTRY_ADDR && n <= 2*SECTOR_SIZE && a + n <= REGISTRY_ADDR + 2 * SECTOR_SIZE;
    bool s = a >= SLOT_ADDR && n <= SLOT_COUNT*SLOT_SIZE && a+n <= SLOT_ADDR+SLOT_COUNT*SLOT_SIZE;
    if ((!r && !s) || a % FLASH_WRITE_SIZE) { P("OOB FLASH ACCESS %x+%x (%s)\n", a, n, ctx); board_exit(false); }
}
/* Real cells may be unreliable after a power cut, whatever they read as: a sector until its
 * erase completes, a unit (FLASH_WRITE_SIZE) until it is written with the same value again or erased. */
#define SLOT_UNIT (SLOT_SIZE < SECTOR_SIZE ? SLOT_SIZE : SECTOR_SIZE)
#define SLOT_SECTORS (SLOT_COUNT * (SLOT_SIZE / SLOT_UNIT))
static struct { bool sector[2 + SLOT_SECTORS]; struct { uint32_t addr, value[FLASH_WRITE_SIZE / 4]; } unit[64]; uint32_t units; } weak;
static uint32_t sector_of(uint32_t a) { return a >= SLOT_ADDR ? 2 + (a - SLOT_ADDR) / SLOT_UNIT : (a - REGISTRY_ADDR) / SECTOR_SIZE; }
static void unit_ok(uint32_t from, uint32_t n) {
    uint32_t k = 0;
    for (uint32_t i = 0; i < weak.units; i++) if (weak.unit[i].addr - from >= n) weak.unit[k++] = weak.unit[i];
    weak.units = k;
}
/* So an interrupted unit may read as something else after each reset: as written, blank, or anything. */
static __attribute__((unused)) void flicker(void) {
    for (uint32_t i = 0; i < weak.units; i++) {
        uint32_t how = rnd() % 3;
        for (uint32_t k = 0; k < FLASH_WRITE_SIZE / 4; k++)
            W(weak.unit[i].addr + 4 * k) = how == 0 ? weak.unit[i].value[k] : how == 1 ? UINT32_MAX : weak.unit[i].value[k] | rnd();
    }
}
static void weak_check(uint32_t a, const uint32_t *v) {
    bool bad = weak.sector[sector_of(a)];
    for (uint32_t i = 0; i < weak.units; i++) bad |= weak.unit[i].addr == a && memcmp(weak.unit[i].value, v, FLASH_WRITE_SIZE) != 0;
    if (bad) { P("WRITE TO UNRELIABLE FLASH %x (%s)\n", a, ctx); board_exit(false); }
}
bool h_erase(uint32_t a, uint32_t n) {
    in_flash(a, n);
    const uint32_t unit = a >= SLOT_ADDR ? SLOT_UNIT : SECTOR_SIZE;
    if (a % unit || n % unit) { P("UNALIGNED ERASE\n"); board_exit(false); }
    for (uint32_t i = 0; i < SLOT_COUNT; i++) if (reg.slot[i].state && running[head(i)] && a < slot_addr(i + 1) && slot_addr(i) < a + n) erase_running++;
    for (uint32_t s = a; s < a + n; s += unit) {
        bool cut = ++ops == cut_at;
        for (uint32_t i = 0; i < unit; i += 4) {
            uint32_t v = 0xFFFFFFFF;
            if (cut) switch (cut_mode) {
                case 0: v = W(s + i); break;                          /* not begun */
                case 1: break;                                        /* complete */
                case 2: v = i < unit / 2 ? v : W(s + i); break; /* first half */
                case 3: v = i >= 64 ? v : W(s + i); break;            /* all but the start */
                default: v = W(s + i) | rnd(); break;                 /* random bits */
            }
            W(s + i) = v;
        }
        weak.sector[sector_of(s)] = cut;
        unit_ok(s, unit);
        if (cut) power();
    }
    erases++;
    return !flash_error;
}
bool h_program(uint32_t a, const void *p, uint32_t n) {
    in_flash(a, n); if (n % FLASH_WRITE_SIZE) { P("UNALIGNED PROGRAM\n"); board_exit(false); }
    const uint32_t *w = p;
    for (uint32_t end = a + n; a < end; a += FLASH_WRITE_SIZE, w += FLASH_WRITE_SIZE / 4) {
        for (uint32_t k = 0; k < FLASH_WRITE_SIZE / 4; k++) /* with ECC only blank units take anything */
            if (FLASH_WRITE_SIZE > 4 ? W(a + 4 * k) != UINT32_MAX : (W(a) & *w) != *w) { P("PROGRAM UNERASED %x (%s)\n", a, ctx); board_exit(false); }
        weak_check(a, w);
        bool cut = ++ops == cut_at;
        unit_ok(a, FLASH_WRITE_SIZE);
        if (cut) {
            if (weak.units == 64) { P("TOO MANY TORN UNITS\n"); board_exit(false); }
            weak.unit[weak.units].addr = a;
            memcpy(weak.unit[weak.units++].value, w, FLASH_WRITE_SIZE);
        }
        for (uint32_t k = 0; k < FLASH_WRITE_SIZE / 4; k++) {
            uint32_t at = a + 4 * k, v = w[k];
            if (!cut) {
                if (flash_bad && a < SLOT_ADDR) v &= 0x00FFFFFF;
                if (at == slot_bad && v) { v &= v - 1; slot_lost = 1; } /* its lowest 1 */
            } else switch (cut_mode) {
                case 0: v = W(at); break;  /* not begun */
                case 1: break;             /* complete */
                case 2: if (FLASH_WRITE_SIZE == 4) v |= 0xFFFF0000; else if (k >= FLASH_WRITE_SIZE / 8) v = UINT32_MAX; break; /* first half */
                default: v = W(at) & (v | rnd()); break;
            }
            W(at) = v;
        }
        if (cut) power();
    }
    return true;
}
static void wipe(void) {
    memset(&weak, 0, sizeof weak);
    for (uint32_t i = 0; i < 2 * SECTOR_SIZE; i += 4) W(REGISTRY_ADDR + i) = 0xFFFFFFFF;
    for (uint32_t s = 0; s < SLOT_COUNT; s++) for (uint32_t i = 0; i < 0x400 && i < SLOT_SIZE; i += 4) W(slot_addr(s) + i) = 0xFFFFFFFF;
    memset(&firmoire_retained, 0, sizeof firmoire_retained); clear_ram();
}
/* Leaves room for this many more snapshots in the current registry sector. */
static __attribute__((unused)) void fill_registry(uint32_t room) {
    do registry_save(); while (reg_index + 1 + room < RECORDS);
}
/* --- synthetic package --- */
#define LF 0x10000000u
#define LR 0x60000000u
#define TAG 0x5EED0000u
/* Code that returns 0 or 1, and code that only returns */
#ifdef __riscv
#define RETURNS(n) (0x80824501u | (n) << 2)
#define JUST_RETURNS 0x80828082u
#define THUMB 0u
#else
#define RETURNS(n) (0x47702000u | (n))
#define JUST_RETURNS 0x47704770u
#define THUMB 1u
#endif
static uint32_t pkbuf[1024];
static uint32_t pad; /* new packages are this many words longer */
static uint32_t need_id, need_ver; /* if set, new packages need this module */
static void seal(module_header_t *h) {
    uint32_t n = h->image_size + 4 * h->reloc_count;
    if (n <= STAGING_SIZE - 64) h->payload_crc = crc_update(0, h + 1, n);
    h->header_crc = crc_update(0, h, offsetof(module_header_t, header_crc));
}
static uint32_t mk_at(uint32_t *b, uint32_t id, uint32_t ver, uint32_t ram, int initrc) {
    module_header_t *h = (void *)b; uint32_t *im = b + 16 + 5;
    memset(b, 0, 64 + 100 + 64);
    const uint32_t size = need_id ? 52 : 36;
    for (uint32_t i = 0; i < pad; i++) im[size / 4 + i] = (id << 24 | ver << 12 | i) * 2654435761u;
    im[0] = LF + 20 + THUMB; im[1] = LF + 24 + THUMB; im[2] = LF + 12;
    im[3] = TAG | (id << 8) | (ver & 0xFF); im[4] = LR;
    im[5] = RETURNS(initrc & 1); im[6] = JUST_RETURNS;
    im[7] = 0xDA7A0000 | ver; im[8] = LF + 12;       /* .data */
    uint32_t *rel = b + 16;
    if (need_id) { im[9] = need_id; im[10] = need_ver; }
    rel[0] = 0; rel[1] = 4; rel[2] = 8; rel[3] = 17; rel[4] = 32;
    *h = (module_header_t){ .magic = FIRMOIRE_MAGIC, .abi_major = 1, .module_id = id, .version = ver, .image_size = size + 4 * pad, .needs_offset = need_id ? 36 : 0,
        .data_offset = 28, .data_size = 8, .ram_size = ram, .ram_align = 8, .reloc_count = 5,
        .link_flash_base = LF, .link_ram_base = LR };
    seal(h);
    return (uint32_t)b;
}
static uint32_t mk(uint32_t id, uint32_t ver, uint32_t ram, int rc) { return mk_at(pkbuf, id, ver, ram, rc); }
/* version & 0xFF of a started module, after checking its image and RAM; -1 = NULL, -2 = damaged */
static uint32_t rng_lo[100], rng_hi[100];
static __attribute__((unused)) int start_v(uint32_t id) {
    static const core_api_t api;
    const module_entry_t *e = module_start(id, &api);
    rng_lo[id] = rng_hi[id] = 0;
    if (!e) return -1;
    const uint32_t *x = e->exports; uint32_t *r = (uint32_t *)x[1];
    if (((x[0] >> 8) & 0xFF) != id || (x[0] >> 16) != 0x5EED) return -2;
    if ((r[0] & 0xFF) != (x[0] & 0xFF) || (r[0] >> 16) != 0xDA7A || r[1] != (uint32_t)x) return -2;
    int n = -1; for (int i = 0; i < (int)SLOT_COUNT; i++) if ((uint32_t)e >= slot_addr(i) && (uint32_t)e < slot_addr(i + 1)) n = i;
    uint32_t sz = ((module_header_t *)slot_addr(n))->ram_size;
    for (uint32_t i = 2; i < sz / 4; i++) if (r[i]) return -2;
    rng_lo[id] = (uint32_t)r; rng_hi[id] = (uint32_t)r + sz;
    if ((uint32_t)r < MODRAM_ADDR || (uint32_t)r + sz > MODRAM_ADDR + MODRAM_SIZE) return -2;
    return (int)(x[0] & 0xFF);
}
#endif
