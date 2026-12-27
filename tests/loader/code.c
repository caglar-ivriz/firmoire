/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "harness.h"
/* RISC-V: pairs of instructions that reach from the code to the RAM, at random places. After the installation, each pair must lead to the right address,
 * wherever the loader has put code and variables; and module_read() must give the package back, byte by byte. Often an instruction begins in one block of
 * the stream and ends in the next. */
#ifndef __riscv
int main(void) { board_init(); P("only for RISC-V\n"); board_exit(true); }
#else
#define MOST 6000u /* halves of the image */
static uint16_t used[MOST];
static struct { uint32_t high, low[3], lows, target; } pair[200];
static uint32_t rel[1000], rels;
static uint8_t back[20000];
static uint32_t get(uint32_t at) { return ((uint16_t *)at)[0] | (uint32_t)((uint16_t *)at)[1] << 16; }
static void put(uint32_t at, uint32_t v) { ((uint16_t *)at)[0] = (uint16_t)v; ((uint16_t *)at)[1] = (uint16_t)(v >> 16); }
static uint32_t find_place(uint32_t halves, uint32_t step) { /* byte offset of free 4 bytes, or 0 */
    for (int i = 0; i < 100; i++) {
        uint32_t at = 20 + rnd() % (halves - 24);
        if (rnd() % 3 == 0) at = (at | 127); /* the last half of a block */
        at -= at % step;
        if (at < 20 || at + 2 > halves || used[at] || used[at + 1]) continue;
        used[at] = used[at + 1] = 1;
        return 2 * at;
    }
    return 0;
}
static int distance(uint32_t high, uint32_t low) {
    uint32_t n = (low & 0x7F) == 0x23 ? (low >> 25 << 5 | (low >> 7 & 31)) : low >> 20;
    return (int)((high & ~0xFFFu) + n - (n & 0x800) * 2);
}
static void fail(const char *what, uint32_t n) { P("FAIL: %s, package %u, seed %u\n", what, n, SEED); board_exit(false); }
int main(void) {
    board_init();
    static uint32_t n, split, pairs, words;
    static uint32_t *const b = (uint32_t *)STAGING_ADDR;
    if (setjmp(env)) fail("reset", n);
    wipe();
    registry_load(1);
    for (n = 1; n <= 1500; n++) {
        const uint32_t halves = 200 + rnd() % ((MOST - 200) / 2) * 2, ram = 4 * (rnd() % 3000 + 1), id = 1 + rnd() % 3, count = 1 + rnd() % (halves / 40 < 150 ? halves / 40 : 150);
        module_header_t *h = (void *)b;
        memset(used, 0, sizeof used);
        rels = 0;
        /* the image is made at the end of the staging area, because the table comes before it */
        uint32_t im = STAGING_ADDR + 0x20000;
        for (uint32_t i = 0; i < halves; i++) ((uint16_t *)im)[i] = (uint16_t)rnd();
        for (uint32_t i = 0; i < count; i++) {
            pair[i].lows = 0;
            if (!(pair[i].high = find_place(halves, 1))) continue;
            pair[i].target = rnd() % ram;
            uint32_t v = LR + pair[i].target - (LF + pair[i].high), rd = rnd() % 32;
            put(im + pair[i].high, ((v + 0x800) & ~0xFFFu) | rd << 7 | 0x17);
            rel[rels++] = v << 20 | (pair[i].high & 0xFFFFC) | 2 | (pair[i].high >> 1 & 1);
            split += pair[i].high % 256 == 254;
            for (uint32_t k = rnd() % 3 + 1; k; k--) {
                uint32_t at = find_place(halves, 1), r = rnd();
                if (!at) break;
                put(im + at, rnd() % 2 ? (v & 0xFE0) << 20 | (r & 0x01FFF000) | (v & 31) << 7 | 0x23 : v << 20 | (r & 0xFFF80) | 0x03);
                pair[i].low[pair[i].lows++] = at;
                rel[rels++] = (at & 0xFFFFC) | 2 | (at >> 1 & 1);
                split += at % 256 == 254;
                pairs++;
            }
        }
        for (uint32_t i = rnd() % 20; i; i--) { /* and whole words */
            uint32_t at = find_place(halves, 2);
            if (!at) break;
            bool in_ram = rnd() % 2;
            put(im + at, in_ram ? LR + rnd() % ram : LF + rnd() % 4096);
            rel[rels++] = at | in_ram;
            words++;
        }
        for (uint32_t i = 1; i < rels; i++) /* sorted by place */
            for (uint32_t k = i; k && place(rel[k - 1]) > place(rel[k]); k--) { uint32_t t = rel[k]; rel[k] = rel[k - 1]; rel[k - 1] = t; }
        memset((void *)im, 0, 12);
        memcpy(b + 16, rel, 4 * rels);
        memmove(b + 16 + rels, (void *)im, 2 * halves);
        *h = (module_header_t){ .magic = FIRMOIRE_MAGIC, .abi_major = 1, .module_id = id, .version = n, .image_size = 2 * halves, .data_offset = 2 * halves,
                                .ram_size = ram, .ram_align = 4u << rnd() % 6, .reloc_count = rels, .link_flash_base = LF, .link_ram_base = LR };
        seal(h);
        const uint32_t size = HDR + 4 * rels + 2 * halves;
        stream = n % 2;
        if (h_install(STAGING_ADDR, STAGING_SIZE) != INSTALL_OK) fail("not installed", n);
        int s = newest_slot(id, SLOT_TRIAL, SLOT_TRIAL);
        const uint32_t image = slot_addr((uint32_t)s) + HDR, base = reg.slot[s].ram_base;
        for (uint32_t i = 0; i < count; i++)
            for (uint32_t k = 0; k < pair[i].lows; k++)
                if (image + pair[i].high + (uint32_t)distance(get(image + pair[i].high), get(image + pair[i].low[k])) != base + pair[i].target) fail("a pair leads elsewhere", n);
        if (!module_read(id, n, 0, back, size) || memcmp(back, b, size)) fail("module_read() differs", n);
        for (int i = 0; i < 20; i++) {
            uint32_t at = rnd() % size, len = rnd() % (size - at < 300 ? size - at : 300);
            if (!module_read(id, n, at, back, len) || memcmp(back, (uint8_t *)b + at, len)) fail("a part of module_read() differs", n);
        }
    }
    P("%u packages, %u pairs, %u instructions across two blocks, %u words\n", n - 1, pairs, split, words);
    board_exit(split > 1000);
}
#endif
