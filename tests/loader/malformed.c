/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "harness.h"
/* Valid-CRC malformed headers. Package placed so that staging+STAGING_SIZE is the end of mapped RAM (0x22000000): over-reads bus-fault.
 * Flash accesses checked in h.h; guard areas around module RAM. */
#ifdef __riscv
#define END 0x80800000u
#define FLASH 0x80000000u
#else
#define END 0x21800000u
#define FLASH 0u
#endif
#define ST (END - STAGING_SIZE)
/* MPU no-access zones: after the staging area, 64 KB before it, 1 MB before the slots' end +, i.e. everything after the last slot */
#ifdef __riscv /* PMP entries that are locked also count in machine mode, and cannot be changed until the reset */
#define ENTRY(n) case n: __asm volatile("csrw pmpaddr" #n ", %0" :: "r"(base >> 2 | ((1u << (log2 - 3)) - 1))); break;
static void zone(int n, uint32_t base, uint32_t log2) {
    switch (n) { ENTRY(0) ENTRY(1) ENTRY(2) ENTRY(3) ENTRY(4) ENTRY(5) }
    if (n < 4) __asm volatile("csrs pmpcfg0, %0" :: "r"(0x98u << 8 * n)); else __asm volatile("csrs pmpcfg1, %0" :: "r"(0x98u << 8 * (n - 4)));
}
#else
static void zone(int n, uint32_t base, uint32_t log2) { W(0xE000ED98) = n; W(0xE000ED9C) = base; W(0xE000EDA0) = (1u << 28) | ((log2 - 1) << 1) | 1; }
#endif
static void mpu(void) { zone(0, END, 23); zone(1, ST - 0x10000, 16); zone(2, FLASH + 0x200000, 21); if (SECTOR_SIZE == 0x1000) zone(3, FLASH + 0x82000, 13); else zone(3, FLASH + 0x90000, 16); if (SLOT_COUNT == 3) zone(5, FLASH + 0x1C0000, 18); zone(4, FLASH + 0xC0000, 18);
#ifndef __riscv
    W(0xE000ED94) = 5; __asm volatile("dsb\nisb");
#endif
}
static uint32_t toobig, ok, rej, none;
static void guards(int set) {
    for (uint32_t i = 0; i < 0x4000; i += 4) {
        uint32_t a = MODRAM_ADDR + MODRAM_SIZE + i, b = MODRAM_ADDR - 4 - i;
        if (set) W(a) = W(b) = 0xBADC0DE5; else if (W(a) != 0xBADC0DE5 || W(b) != 0xBADC0DE5) { P("RAM GUARD HIT (%s)\n", ctx); board_exit(false); }
    }
}
static uint32_t ext(uint32_t cur) {
    static const uint32_t v[] = {0,1,2,3,4,8,12,64,0xFFC,0x1000,0x1001,0x2000,0x8000,0x3FF00,0x3FFBC,0x3FFC0,0x3FFC4,0x40000,0x40004,0x4FFC0,0x4FFFC,0x50000,0x7FFFFFFF,0x80000000,0x80000004,0xFFFFFFC0,0xFFFFFFF0,0xFFFFFFFC,0xFFFFFFFF,0x3FFFFFFF,0x40000000,0xC0000000};
    switch (rnd() % 5) { case 0: return cur + (rnd() % 9) * 4 - 16; case 1: return rnd(); default: return v[rnd() % (sizeof v / 4)]; }
}
int main(void) {
    board_init(); 
    static volatile uint32_t n; static uint32_t hist[3];
    guards(1); mpu();
    (void)W(END - 4);
#ifdef SELFTEST
    (void)W(SELFTEST);
#endif
    for (n = 0; n < 50000; n++) {
        if (n % 64 == 0) wipe();
        uint32_t *b = (uint32_t *)ST; 
        need_id = rnd() % 3 ? 0 : 1 + rnd() % 5; need_ver = rnd() % 2 ? 0 : rnd() % (n + 1);
        mk_at(b, 1 + rnd() % 5, rnd() % 6 ? n : ext(0), 64, 0);
        module_header_t *h = (void *)b;
        uint32_t nf = 1 + rnd() % 3, *f[] = {&h->image_size,&h->data_offset,&h->data_size,&h->ram_size,&h->ram_align,&h->reloc_count,&h->entry_offset,&h->link_flash_base,&h->link_ram_base,&h->needs_offset};
        for (uint32_t i = 0; i < nf; i++) { uint32_t *p = f[rnd() % 10]; *p = ext(*p); }
        if (rnd() % 3 == 0) { uint32_t *r = b + 16 + rnd() % 5; *r = ext(*r); }
        if (rnd() % 8 == 0) { h->image_size = 0x3FFC0 - 4 * (rnd() % 3); h->reloc_count = (STAGING_SIZE - 128 - h->image_size) / 4 - rnd() % 2; uint32_t *r = b + 16; for (uint32_t i = 0; i < h->reloc_count; i++) r[i] = i * 4 | (rnd() & 1); }
        if (rnd() % 8 == 0) { h->needs_offset = (rnd() % 14) * 4; for (int i = 9; i < 13; i++) if (rnd() % 2) b[21 + i] = 1 + rnd() % 5; }
        seal(h); if (h->image_size > STAGING_SIZE || h->reloc_count > STAGING_SIZE || h->image_size + 4 * h->reloc_count > STAGING_SIZE - 128) toobig++;
        static uint32_t snap[16]; memcpy(snap, b, 64); ctx = "install";
        static volatile int res; res = -1;
        if (setjmp(env) == 0) { registry_load(1); stream = n % 2; res = h_install(ST, STAGING_SIZE); }
        if (res < 0) { P("reset in install\n"); board_exit(false); }
        hist[res]++;
        if (res == INSTALL_OK) {   /* apply the loader's RAM init and checks without calling the module */
            int id = snap[2]; int s = newest_slot(id, SLOT_TRIAL, SLOT_TRIAL); 
            const module_header_t *g = (void *)slot_addr(s); const slot_t *q = &reg.slot[s];
            if (q->ram_base % g->ram_align || q->ram_base < MODRAM_ADDR || q->ram_base + g->ram_size > MODRAM_ADDR + MODRAM_SIZE || g->ram_size > MODRAM_SIZE) { P("BAD RAM %x+%x\n", q->ram_base, g->ram_size); board_exit(false); }
            if (g->data_offset + g->data_size > g->image_size || g->entry_offset + 12 > g->image_size || g->data_size > g->ram_size) { P("BAD GEOM\n"); board_exit(false); }
#ifdef MODRAM_REGIONS
            if (q->ram_size < g->ram_size || q->ram_size & (q->ram_size - 1) || (q->ram_size && (q->ram_size < 32 || q->ram_base % q->ram_size))) { P("NOT AN MPU REGION\n"); board_exit(false); }
#endif
            if (q->ram_base % 4) { P("RAM NOT ALIGNED\n"); board_exit(false); }
            for (uint32_t i = 0; i < SLOT_COUNT; i++) { const slot_t *o = &reg.slot[i]; if (o->state && o->module_id != q->module_id && o->ram_base < q->ram_base + q->ram_size && q->ram_base < o->ram_base + o->ram_size) { P("RAM OVERLAP\n"); board_exit(false);} }
        }
        if (n % 500 == 0) guards(0);
    }
    guards(0);
    P("%u packages: none %u ok %u rejected %u; no fault, OOB (MPU zones), guard hit or hang\n", n, hist[0], hist[1], hist[2]);
    P("%u claimed more than the staging area\n", toobig); board_exit(true);
}
