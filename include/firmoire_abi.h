/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Contract between the core and separately linked modules.
 * tools/pack.py writes module_header_t: keep the two in sync. */
#ifndef FIRMOIRE_ABI_H
#define FIRMOIRE_ABI_H
#include <stddef.h>
#include <stdint.h>

#define FIRMOIRE_MAGIC_ARM   0x324F4D45u /* "EMO2" */
#define FIRMOIRE_MAGIC_RISCV 0x32564D45u /* "EMV2": the code is for another processor, and relocations can be as FIRMOIRE_RELOC_CODE */
#ifdef __riscv
#define FIRMOIRE_MAGIC FIRMOIRE_MAGIC_RISCV
#else
#define FIRMOIRE_MAGIC FIRMOIRE_MAGIC_ARM
#endif
#define FIRMOIRE_ABI_MAJOR 1u          /* must match exactly */
#define FIRMOIRE_ABI_MINOR 1u          /* module minor must be <= core minor */

/* Package: header | relocation table | image (.text .rodata .data-init) |
 * signature (firmoire_verify.h). The table comes first, so that a device can correct the
 * image while it arrives.
 * Relocation: word-aligned image offset; bit 0 set = RAM, clear = flash. */
#define FIRMOIRE_RELOC_RAM 1u
/* RISC-V only: bit 1 set = an instruction of a pair that forms the distance from the code to something in RAM (auipc, then one with the low
 * 12 bits). Bits 2 to 19: word offset, bit 0: in the second half of that word. Bits 20 to 31: for auipc, the low 12 bits of the distance as linked. */
#define FIRMOIRE_RELOC_CODE 2u

typedef struct {
    uint32_t magic;
    uint16_t abi_major, abi_minor;
    uint32_t module_id, version;
    uint32_t image_size;
    uint32_t data_offset, data_size; /* initial .data within the image */
    uint32_t ram_size, ram_align;    /* .data + .bss, including padding */
    uint32_t reloc_count;
    uint32_t entry_offset;           /* module_entry_t within the image */
    uint32_t link_flash_base, link_ram_base;
    uint32_t payload_crc;            /* relocations + image */
    uint32_t needs_offset;           /* module_needs within the image; 0: none */
    uint32_t header_crc;             /* all preceding fields */
} module_header_t;
#ifndef __cplusplus
_Static_assert(sizeof(module_header_t) == 64, "header layout");
#endif

/* A module that uses other modules defines
 *     const module_need_t module_needs[] = {{MODULE_ID_X, 2}, {0, 0}};
 * and gets their exports from find_module() in init(). It is only installed if these
 * modules are, and only started while they run and are confirmed. So the firmware must
 * start and confirm them first. Compatibility is by "at least this version": give a
 * module a new ID when its API changes incompatibly. */
typedef struct { uint32_t module_id, min_version; } module_need_t;
#define FIRMOIRE_MAX_NEEDS 8u
/* The same list says what the processor must have, for modules that are not built for
 * Cortex-M3. tools/pack.py refuses a module that forgets it. Module IDs stay below these. */
#define FIRMOIRE_CPU_DSP 0xFFFFFF01u /* min_version 1: Cortex-M4 or M7 instructions */
#define FIRMOIRE_CPU_FPU 0xFFFFFF02u /* 1: single precision, FPv4; 2: FPv5; 3: also double. Includes DSP */

/* A module can say what it was made from. The version of the package only counts our builds: two of them can contain the same library.
 *     MODULE_CONTAINS("Mbed TLS 3.6.8")    outside of any function; best with the library's own macro
 * Up to 31 printable characters. Shown at the start and by tools/update.py; nothing depends on it. It follows module_entry in the image (modules/module.ld). */
#define FIRMOIRE_CONTAINS "@(#)"
#define FIRMOIRE_CONTAINS_MAX 31u
#ifdef __cplusplus
#define MODULE_CONTAINS(text) extern "C" __attribute__((used, section(".rodata.module_contains"))) const char module_contains[] = FIRMOIRE_CONTAINS text;
#else
#define MODULE_CONTAINS(text) extern const char module_contains[]; \
    __attribute__((used, section(".rodata.module_contains"))) const char module_contains[] = FIRMOIRE_CONTAINS text;
#endif

/* Services every firmware must provide. All pointers must be non-NULL.
 * The table must stay valid for as long as the module runs. Unless noted,
 * functions may be called from any task that calls into the module, never
 * from an ISR. */
typedef struct {
    uint32_t size;                      /* sizeof(core_api_t); append-only */
    void (*log)(const char *msg);       /* no trailing newline */
    void *(*calloc)(size_t n, size_t size); /* 8-byte aligned, zeroed, or NULL;
                                             * size 0: NULL or a unique pointer */
    void (*free)(void *p);              /* accepts NULL */
    /* Non-recursive mutex. Single-threaded firmware: return any non-NULL
     * pointer from mutex_create and do nothing in the others. */
    void *(*mutex_create)(void);        /* NULL on failure */
    void (*mutex_destroy)(void *m);
    void (*mutex_lock)(void *m);        /* blocks */
    void (*mutex_unlock)(void *m);
    uint32_t (*uptime_ms)(void);        /* monotonic, wraps at 2^32 (not earlier) */
    int64_t (*unix_time)(void);         /* seconds; 0 if the clock is not set,
                                         * which makes certificate checks fail */
    int (*entropy)(void *buf, size_t len); /* fill all of buf; 0 = success */
    /* Since ABI 1.1; present if size > offsetof(core_api_t, find_module). Use module_find()
     * from the loader. */
    const void *(*find_module)(uint32_t module_id, uint32_t min_version);
} core_api_t;

typedef struct {
    int (*init)(const core_api_t *core); /* 0 = healthy */
    void (*deinit)(void);                /* release everything taken from the core */
    const void *exports;                 /* module-specific API */
} module_entry_t;
#endif
