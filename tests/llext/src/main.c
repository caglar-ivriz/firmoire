/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Loads the mbedTLS module, as an ELF file, with LLEXT, and reports how much RAM that takes. */
#include <zephyr/kernel.h>
#include <zephyr/llext/llext.h>
#include <zephyr/llext/buf_loader.h>
#include <stdlib.h>
#include <string.h>
#include "firmoire_abi.h"
#include "mbedtls_module.h"

static const uint8_t extension[] __aligned(32) = {
#include <extension.inc>
};

static void log_msg(const char *m) { printk("module: %s\n", m); }
static void *mutex_create(void) { return (void *)1; }
static void nothing(void *m) { ARG_UNUSED(m); }
static uint32_t uptime_ms(void) { return k_uptime_get_32(); }
static int64_t unix_time(void) { return 0; }
static int entropy(void *buf, size_t len) { memset(buf, 0x5A, len); return 0; } /* test only */
static const core_api_t api = {
    .size = sizeof api, .log = log_msg, .calloc = calloc, .free = free, .mutex_create = mutex_create,
    .mutex_destroy = nothing, .mutex_lock = nothing, .mutex_unlock = nothing,
    .uptime_ms = uptime_ms, .unix_time = unix_time, .entropy = entropy,
};

static _Noreturn void leave(bool ok) {
    register uint32_t r0 __asm__("r0") = 0x18;
    register uint32_t r1 __asm__("r1") = ok ? 0x20026 : 0x20023;
    __asm__ volatile("bkpt 0xab" : : "r"(r0), "r"(r1) : "memory");
    for (;;) {}
}
int main(void) {
    struct llext_buf_loader loader = LLEXT_PERSISTENT_BUF_LOADER(extension, sizeof extension);
    struct llext_load_param param = LLEXT_LOAD_PARAM_DEFAULT;
    struct llext *ext = NULL;
    int r = llext_load(&loader.loader, "mbedtls", &ext, &param);
    printk("llext_load: %d\n", r);
    if (r) leave(false);
    printk("ELF file: %u bytes. RAM for the extension: %u bytes\n", (unsigned)sizeof extension, (unsigned)ext->alloc_size);
    static const char *const names[] = {[LLEXT_MEM_TEXT] = "code", [LLEXT_MEM_DATA] = "data", [LLEXT_MEM_RODATA] = "constants", [LLEXT_MEM_BSS] = "bss"};
    for (int i = 0; i < ARRAY_SIZE(names); i++)
        if (names[i] && ext->mem_size[i]) printk("  %s: %u bytes in %s\n", names[i], (unsigned)ext->mem_size[i], ext->mem_on_heap[i] ? "RAM" : "place");
    const module_entry_t *m = llext_find_sym(&ext->exp_tab, "module_entry");
    r = m ? m->init(&api) : -1;
    printk("module_entry: %p, init: %d\n", (void *)m, r);
    if (r) leave(false);
    uint8_t h[32];
    r = ((const mbedtls_api_t *)m->exports)->sha256("abc", 3, h);
    printk("sha256(abc): %d %x...%x\n", r, h[0], h[31]);
    leave(!r && h[0] == 0xba && h[31] == 0xad);
}
