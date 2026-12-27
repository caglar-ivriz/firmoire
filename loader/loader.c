/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
#include "firmoire_loader.h"
#include <string.h>
#include "board.h"
#include "firmoire_verify.h"

/* TRIAL: installed, not yet confirmed by the firmware. GOOD: confirmed. A module that is
 * larger than a slot continues in the next ones: they are MORE, and only the first one, the
 * head, describes the module. */
enum { SLOT_EMPTY, SLOT_MORE, SLOT_TRIAL, SLOT_GOOD };
#define MAX_FAILED_STARTS 2u
#define MAX_RAM_ALIGN 4096u

typedef struct {
    uint8_t state, slots, attempts, unused; /* slots: how many the module occupies */
    uint32_t module_id, version;
    uint32_t ram_base, ram_size;
    uint32_t image_crc; /* header + relocated image, as stored in the slot; or ERASED */
} slot_t;
/* In image_crc of an empty slot: an erase was completed. Reading blank is not enough,
 * because cells may read blank but be unreliable after an interrupted erase. */
#define ERASED 0x45524153u

/* Highest version of a module that was tried and never confirmed. Kept apart
 * from the slots, so that reusing a slot does not forget it. Must hold at least
 * as many modules as can have a broken update staged at the same time. */
#define REJECTED_COUNT 8u
typedef struct {
    uint32_t used, module_id, version;
} known_t;
/* Highest confirmed version of a module that was removed, so that nobody can bring back an older one, which is signed as
 * well. Unlike the list above, it never drops an entry that is needed: if it is full, module_remove() refuses. */
#ifndef REMOVED_COUNT /* board.h may set it */
#define REMOVED_COUNT 16u
#endif

/* What the flash writes at once: 4, 8, 16 or 32 bytes, from board.h. If more than 4, a unit takes only one write between two erases, and one that was
 * interrupted may read as anything, differently each time. */
#ifndef FLASH_WRITE_SIZE
#define FLASH_WRITE_SIZE 4u
#endif
_Static_assert(FLASH_WRITE_SIZE >= 4 && FLASH_WRITE_SIZE <= 32 && !(FLASH_WRITE_SIZE & (FLASH_WRITE_SIZE - 1)), "FLASH_WRITE_SIZE");
static uint32_t whole_units(uint32_t size) { return (size + FLASH_WRITE_SIZE - 1) & ~(FLASH_WRITE_SIZE - 1); }

#define REGISTRY_MAGIC 0x52454734u
#define HDR ((uint32_t)sizeof(module_header_t))
_Static_assert(sizeof(module_header_t) % FLASH_WRITE_SIZE == 0 && SLOT_SIZE % FLASH_WRITE_SIZE == 0, "whole units");

/* Each change appends a snapshot of the whole table. When a sector is full, the other one
 * is erased and continues. The newest snapshot with a valid CRC wins, so an interrupted
 * write leaves the previous table in force. */
typedef struct {
    uint32_t magic; /* first, and alone in its unit: see blank() */
#if FLASH_WRITE_SIZE > 4
    uint32_t zero[FLASH_WRITE_SIZE / 4 - 1];
#endif
    uint32_t seq;
    slot_t slot[SLOT_COUNT];
    known_t rejected[REJECTED_COUNT], removed[REMOVED_COUNT];
    uint32_t crc;
} __attribute__((aligned(FLASH_WRITE_SIZE))) registry_t; /* so its size is whole units, too */

static registry_t reg;
#define RECORD_STRIDE ((sizeof(registry_t) + FLASH_WRITE_SIZE + 31) / 32 * 32) /* with a seal: see seal_addr() */
#define RECORDS (SECTOR_SIZE / RECORD_STRIDE)
_Static_assert(RECORDS >= 1, "the registry table does not fit into a sector");
_Static_assert(SLOT_COUNT <= 255, "slot_t counts slots in a byte");
static uint32_t reg_sector, reg_index; /* position of the newest valid snapshot */
static bool running[SLOT_COUNT]; /* started and not stopped in this boot */
static bool lent[SLOT_COUNT];    /* running, and others may use it before it is confirmed: module_lend() */

/* Consecutive unconfirmed starts of GOOD slots. Kept in RAM that survives a
 * reset but not a power cycle: this avoids flash wear on every boot, and lets a
 * power cycle retry a proven module after a transient fault. */
#define RETAINED_MAGIC 0x52455432u
struct firmoire_retained { uint32_t magic, core_version, failed[SLOT_COUNT]; };
#ifndef BOARD_KEPT
#define BOARD_KEPT __attribute__((section(".noinit")))
#endif
BOARD_KEPT struct firmoire_retained firmoire_retained;

static uint32_t crc_update(uint32_t crc, const void *p, uint32_t n) {
    static const uint32_t table[16] = { /* the usual CRC-32, 4 bits at a time */
        0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac,
        0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
        0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c,
        0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c,
    };
    const uint8_t *b = p;
    crc = ~crc;
    while (n--) {
        crc ^= *b++;
        crc = crc >> 4 ^ table[crc & 15];
        crc = crc >> 4 ^ table[crc & 15];
    }
    return ~crc;
}

static uint32_t slot_addr(uint32_t i) { return SLOT_ADDR + i * SLOT_SIZE; }
static uint32_t record_addr(uint32_t sector, uint32_t i) {
    return REGISTRY_ADDR + sector * SECTOR_SIZE + i * RECORD_STRIDE;
}
/* Every registry record starts with a constant unit. So if the very first unit was
 * interrupted and still reads blank, the next attempt writes the same value over it. */
static bool blank(uint32_t addr, uint32_t size) {
    for (const uint32_t *p = (const uint32_t *)addr, *end = p + size / 4; p < end; p++)
        if (*p != UINT32_MAX) return false;
    return true;
}

static bool load(void) {
    reg = (registry_t){ .magic = REGISTRY_MAGIC };
    reg_sector = 1;
    reg_index = RECORDS; /* nothing found: start by erasing sector 0 */
    bool found = false;
    for (uint32_t s = 0; s < 2; s++) {
        for (uint32_t i = RECORDS; i-- > 0;) { /* the last valid one is the newest of its sector */
            static registry_t r; /* a copy, because a damaged unit may read differently next time */
            if (((const registry_t *)record_addr(s, i))->magic != REGISTRY_MAGIC) continue;
            r = *(const registry_t *)record_addr(s, i);
            if (r.magic != REGISTRY_MAGIC || r.crc != crc_update(0, &r, offsetof(registry_t, crc))) continue;
            if (!found || (int32_t)(r.seq - reg.seq) > 0) {
                reg = r;
                reg_sector = s;
                reg_index = i;
                found = true;
            }
            break;
        }
    }
    return found;
}
/* The seal is the last unit of a record's place, written once the record is complete. */
static uint32_t seal_addr(uint32_t record) { return record + RECORD_STRIDE - FLASH_WRITE_SIZE; }
static bool sealed(uint32_t record) { return !blank(seal_addr(record), FLASH_WRITE_SIZE); }
/* Only if its first unit is complete can the rest be there. */
static bool started(uint32_t record) { return *(const uint32_t *)record == REGISTRY_MAGIC; }
/* Can another record be found after the next reset? What a power cut interrupted may be valid now and
 * not later, or the other way round: the newest one, a later one, or the first one of the other sector. */
static bool doubtful(bool found) {
    uint32_t record = record_addr(reg_sector, reg_index), first = record_addr(reg_sector ^ 1, 0);
    if (started(first) && !sealed(first)) return true;
    return found && (!sealed(record) || (reg_index + 1 < RECORDS && started(record + RECORD_STRIDE)));
}
static bool registry_save(void);
void registry_load(uint32_t core_version) {
    if (doubtful(load())) registry_save(); /* now it is certain, and the rest need not care */
    bool known = firmoire_retained.magic == RETAINED_MAGIC;
    if (known && firmoire_retained.core_version == core_version) return;
    firmoire_retained = (struct firmoire_retained){ .magic = RETAINED_MAGIC, .core_version = core_version };
    /* Another firmware may have caused the crashes. Written with the next change. */
    for (uint32_t i = 0; known && i < SLOT_COUNT; i++) reg.slot[i].attempts = 0;
}
static bool record_write(uint32_t sector, uint32_t index) {
    uint32_t addr = record_addr(sector, index);
    reg.seq++;
    reg.crc = crc_update(0, &reg, offsetof(registry_t, crc));
    if (!flash_program(addr, &reg, sizeof reg) || memcmp((const void *)addr, &reg, sizeof reg) != 0) return false;
    reg_sector = sector;
    reg_index = index;
    static const uint32_t seal[FLASH_WRITE_SIZE / 4] __attribute__((aligned(FLASH_WRITE_SIZE)));
    return flash_program(seal_addr(addr), seal, sizeof seal);
}
/* The next free position in the current sector, or RECORDS. */
static uint32_t free_record(void) {
    uint32_t i = reg_index;
    while (i < RECORDS && (++i == RECORDS || !blank(record_addr(reg_sector, i), RECORD_STRIDE))) {}
    return i;
}
/* The current sector is only given up once a snapshot in the other one reads back correctly. */
static bool registry_switch(void) {
    uint32_t other = reg_sector ^ 1;
    reg.seq += RECORDS; /* more than any record of this sector that cannot be read now, but perhaps later */
    if (flash_erase(REGISTRY_ADDR + other * SECTOR_SIZE, SECTOR_SIZE) && record_write(other, 0)) return true;
    kprintf("loader: registry write failed\n");
    return false;
}
static bool registry_save(void) {
    uint32_t i = free_record();
    return (i < RECORDS && record_write(reg_sector, i)) || registry_switch();
}

static bool is_head(uint32_t i) { return reg.slot[i].state >= SLOT_TRIAL; }
static uint32_t head(uint32_t i) { /* of the module that occupies slot i */
    while (reg.slot[i].state == SLOT_MORE) i--;
    return i;
}
static uint32_t room(uint32_t i) { return reg.slot[i].slots * SLOT_SIZE; }
static uint32_t slots_for(const module_header_t *h) {
    return (HDR + whole_units(h->image_size) + 4 * h->reloc_count + SLOT_SIZE - 1) / SLOT_SIZE;
}
/* Frees all slots of a module; i is its head. Not saved yet. */
static void forget(uint32_t i) {
    for (uint32_t n = reg.slot[i].slots; n-- > 0;) reg.slot[i + n] = (slot_t){ 0 };
}
static const module_header_t *slot_header(uint32_t i) { return (const module_header_t *)slot_addr(i); }
static bool image_ok(uint32_t i) {
    const module_header_t *h = slot_header(i);
    return h->image_size <= room(i) - HDR &&
           crc_update(0, h, HDR + h->image_size) == reg.slot[i].image_crc;
}
static bool abi_ok(const module_header_t *h) {
    return h->abi_major == FIRMOIRE_ABI_MAJOR && h->abi_minor <= FIRMOIRE_ABI_MINOR;
}

/* Newest slot of a module in one of two states, or -1. */
static int newest_slot(uint32_t id, uint32_t state_a, uint32_t state_b) {
    int best = -1;
    for (uint32_t i = 0; i < SLOT_COUNT; i++) {
        const slot_t *s = &reg.slot[i];
        if (s->module_id == id && (s->state == state_a || s->state == state_b) &&
            (best < 0 || s->version > reg.slot[best].version))
            best = (int)i;
    }
    return best;
}

/* k-th needed module, or NULL after the last. Also called for images that may be damaged:
 * most is the largest size to believe. */
static const module_need_t *need_in(const module_header_t *h, const void *image, uint32_t most, uint32_t k) {
    uint32_t list = h->needs_offset, size = h->image_size;
    if (!list || list % 4 || k >= FIRMOIRE_MAX_NEEDS || size > most || list > size ||
        (k + 1) * sizeof(module_need_t) > size - list) return NULL;
    const module_need_t *need = (const module_need_t *)((uint32_t)image + list) + k;
    return need->module_id ? need : NULL;
}
static const module_need_t *need_of(uint32_t i, uint32_t k) {
    return need_in(slot_header(i), slot_header(i) + 1, room(i) - HDR, k);
}

#define LARGEST (SLOT_COUNT * SLOT_SIZE - HDR) /* image and table */
/* A slot, or a run of slots, holds header | image | relocation table, each from a new unit; a package header | table | image | signature. */
#define OTHER_MAGIC (FIRMOIRE_MAGIC_ARM ^ FIRMOIRE_MAGIC_RISCV ^ FIRMOIRE_MAGIC)
static const char *header_error(const module_header_t *h) {
    if (h->magic != FIRMOIRE_MAGIC || h->header_crc != crc_update(0, h, offsetof(module_header_t, header_crc)))
        return "bad header";
    if (!abi_ok(h)) return "incompatible ABI";
    if (h->image_size > LARGEST || h->image_size % 4 ||
        h->reloc_count > (LARGEST - whole_units(h->image_size)) / 4 ||
        h->data_offset > h->image_size || h->data_size > h->image_size - h->data_offset ||
        h->data_size > h->ram_size || h->ram_size > MODRAM_SIZE ||
        h->ram_align < 4 || (h->ram_align & (h->ram_align - 1)) || h->ram_align > MAX_RAM_ALIGN ||
        h->entry_offset % 4 || h->image_size < sizeof(module_entry_t) ||
        h->entry_offset > h->image_size - sizeof(module_entry_t) ||
        h->needs_offset % 4 || h->needs_offset > h->image_size)
        return "bad geometry";
    return NULL;
}
/* Only confirmed versions count: otherwise a module could be confirmed on top of one
 * that is rolled back a moment later. For lent ones, module_confirm() takes care of that. */
static int running_slot(uint32_t id, uint32_t min_version) {
    for (uint32_t i = 0; i < SLOT_COUNT; i++) {
        const slot_t *s = &reg.slot[i];
        if (running[i] && s->module_id == id && s->version >= min_version &&
            (lent[i] || (s->state == SLOT_GOOD && !firmoire_retained.failed[i]))) return (int)i;
    }
    return -1;
}
#ifndef SCS /* tests replace it */
#define SCS(offset) (*(const volatile uint32_t *)(0xE000E000u + (offset)))
#endif
/* What the processor has, and for the FPU, whether the firmware has switched it on. */
static uint32_t cpu_level(uint32_t feature) {
#if defined __riscv && !defined LOADER_TEST_CPU
    (void)feature; /* all modules are for rv32imc */
    return 0;
#endif
    if (feature == FIRMOIRE_CPU_DSP) return (SCS(0xD6C) >> 4 & 15) >= 3; /* ID_ISAR3: SIMD */
    if (feature != FIRMOIRE_CPU_FPU || (SCS(0xD88) >> 20 & 15) != 15) return 0; /* CPACR */
    return SCS(0xF40) >> 8 & 15 ? 3 : SCS(0xF48) >> 4 & 15 ? 2 : 1; /* MVFR0: double, MVFR2: FPv5 */
}
static bool is_cpu(const module_need_t *need) { return need->module_id >= FIRMOIRE_CPU_DSP; }
static bool met(const module_need_t *need) {
    return is_cpu(need) ? cpu_level(need->module_id) >= need->min_version : running_slot(need->module_id, need->min_version) >= 0;
}
/* The first need that is not met, or NULL. */
static const module_need_t *unmet_need(uint32_t i) {
    const module_need_t *need;
    for (uint32_t k = 0; (need = need_of(i, k)); k++)
        if (!met(need)) return need;
    return NULL;
}

/* Does it use a lent module that is not confirmed yet? Then that one is to blame if something goes wrong. */
static bool on_trial_ground(uint32_t i) {
    const module_need_t *need;
    for (uint32_t k = 0; (need = need_of(i, k)); k++) {
        int n = is_cpu(need) ? -1 : running_slot(need->module_id, need->min_version);
        if (n >= 0 && lent[n]) return true;
    }
    return false;
}

/* The version module_start() would pick: the newest one that does not keep
 * failing, that this core can run, and that has the modules it needs.
 * lowest: SLOT_GOOD if only confirmed ones count. Only versions below the given one. */
static int startable_below(uint32_t id, uint32_t lowest, uint64_t below) {
    int best = -1;
    for (uint32_t i = 0; i < SLOT_COUNT; i++) {
        const slot_t *s = &reg.slot[i];
        if (s->module_id == id && s->state >= lowest && s->version < below &&
            (s->state == SLOT_TRIAL || firmoire_retained.failed[i] < MAX_FAILED_STARTS) &&
            (best < 0 || s->version > reg.slot[best].version) && abi_ok(slot_header(i)) &&
            !unmet_need(i))
            best = (int)i;
    }
    return best;
}
static int startable_slot(uint32_t id, uint32_t lowest) { return startable_below(id, lowest, UINT64_MAX); }

/* i: a head. Superseded versions may be erased. Everything else is needed: what runs now,
 * what would run next, and for a rollback the newest confirmed version, and the newest one that
 * can run now: the other may have to wait for a module it needs. */
static bool evictable(uint32_t i) {
    const slot_t *s = &reg.slot[i];
    return !running[i] && startable_slot(s->module_id, SLOT_TRIAL) != (int)i &&
           startable_slot(s->module_id, SLOT_GOOD) != (int)i &&
           newest_slot(s->module_id, SLOT_TRIAL, SLOT_GOOD) != (int)i &&
           newest_slot(s->module_id, SLOT_GOOD, SLOT_GOOD) != (int)i;
}

static bool overlaps(const slot_t *s, uint32_t base, uint32_t size) {
    return base < s->ram_base + s->ram_size && s->ram_base < base + size;
}

/* What a module occupies in RAM. With MODRAM_REGIONS, an MPU region can cover it. 1: ARMv7-M, a power of two, aligned to
 * itself; 32: ARMv8-M, a multiple of 32. */
static uint32_t ram_room(const module_header_t *h) {
#if MODRAM_REGIONS > 1
    return (h->ram_size + MODRAM_REGIONS - 1) / MODRAM_REGIONS * MODRAM_REGIONS;
#elif defined MODRAM_REGIONS
    uint32_t room = h->ram_size ? 32 : 0;
    while (room < h->ram_size) room *= 2;
    return room;
#else
    return h->ram_size;
#endif
}
static uint32_t ram_alignment(const module_header_t *h) { /* room is 0 or, if it matters, a power of two */
#if MODRAM_REGIONS > 1
    if (h->ram_align < MODRAM_REGIONS) return MODRAM_REGIONS;
#elif defined MODRAM_REGIONS
    if (ram_room(h) > h->ram_align) return ram_room(h);
#endif
    return h->ram_align;
}

/* First fit. Versions of one module may overlap: only one of them ever runs.
 * drop: modules that are given up anyway; evict: may other superseded ones be, too? */
static bool alloc_ram(const module_header_t *h, const bool *drop, bool evict, uint32_t *out) {
    uint32_t base = MODRAM_ADDR, align = ram_alignment(h), size = ram_room(h);
    for (bool moved = true; moved;) {
        moved = false;
        base = (base + align - 1) & ~(align - 1);
        if (base + size > MODRAM_ADDR + MODRAM_SIZE) return false;
        for (uint32_t i = 0; i < SLOT_COUNT; i++) {
            const slot_t *s = &reg.slot[i];
            if (!is_head(i) || drop[i] || s->module_id == h->module_id) continue;
            if (evict && evictable(i)) continue;
            if (overlaps(s, base, size)) {
                base = s->ram_base + s->ram_size;
                moved = true;
            }
        }
    }
    *out = base;
    return true;
}

static bool erased(uint32_t i) {
    return reg.slot[i].state == SLOT_EMPTY && reg.slot[i].image_crc == ERASED && blank(slot_addr(i), SLOT_SIZE);
}
/* The newest superseded version of its module: it takes over if the current one breaks later. */
static bool is_backup(uint32_t i) {
    if (!evictable(i)) return false;
    for (uint32_t k = 0; k < SLOT_COUNT; k++)
        if (is_head(k) && reg.slot[k].module_id == reg.slot[i].module_id &&
            reg.slot[k].version > reg.slot[i].version && evictable(k)) return false;
    return true;
}
/* FREE includes versions older than the backup. */
typedef enum { FREE, BACKUP, USED } use_t;
static void classify(use_t use[SLOT_COUNT]) {
    for (uint32_t i = 0; i < SLOT_COUNT; i++) {
        uint32_t of = head(i);
        if (of != i) use[i] = use[of];
        else if (reg.slot[i].state == SLOT_EMPTY) use[i] = FREE;
        else use[i] = !evictable(i) ? USED : is_backup(i) ? BACKUP : FREE;
    }
}
/* Where a new version of a module can go: the first of n adjacent slots that are empty or hold
 * superseded versions, or -1. Running modules cannot be moved, so the free slots must not get
 * scattered. Therefore modules of one slot gather at the bottom and larger ones at the top, and
 * backups are kept only while the largest module could still be updated afterwards. Otherwise
 * the place that leaves the largest gap is chosen. */
static int pick_run(const use_t use[SLOT_COUNT], uint32_t id, uint32_t n) {
    bool stays[SLOT_COUNT]; /* not the current version of this module: it will be superseded */
    uint32_t largest = n, best_gap = 0;
    int best = -1;
    for (uint32_t i = 0; i < SLOT_COUNT; i++) {
        const slot_t *s = &reg.slot[head(i)];
        stays[i] = use[i] == USED && s->module_id != id;
        if (use[i] == USED && s->slots > largest) largest = s->slots;
    }
    for (uint32_t limit = FREE; limit <= BACKUP; limit++) {
        for (uint32_t a = 0; a + n <= SLOT_COUNT; a++) {
            uint32_t first = n == 1 ? a : SLOT_COUNT - n - a, k = 0, gap = 0, run = 0;
            while (k < n && use[first + k] <= limit) k++;
            if (k < n) continue;
            for (uint32_t i = 0; i < SLOT_COUNT; i++) {
                run = stays[i] || i - first < n ? 0 : run + 1;
                if (run > gap) gap = run;
            }
            if (limit == FREE && gap >= largest) return (int)first;
            if (limit == BACKUP && (best < 0 || gap > best_gap)) {
                best = (int)first;
                best_gap = gap;
            }
        }
    }
    return best;
}

static bool is_known(uint32_t id, uint32_t version) {
    for (uint32_t i = 0; i < SLOT_COUNT; i++) {
        const slot_t *s = &reg.slot[i];
        if (is_head(i) && s->module_id == id && s->version >= version) return true;
    }
    for (uint32_t i = 0; i < REJECTED_COUNT; i++) {
        const known_t *r = &reg.rejected[i];
        if (r->used && r->module_id == id && r->version >= version) return true;
    }
    for (uint32_t i = 0; i < REMOVED_COUNT; i++) {
        const known_t *r = &reg.removed[i];
        if (!r->used || r->module_id != id || r->version <= version) continue; /* the same version may come back */
        kprintf("install: module %u had v%u before it was removed, v%u is older\n", id, r->version, version);
        return true;
    }
    return false;
}

static install_result_t reject(const char *why) {
    kprintf("install: rejected: %s\n", why);
    return INSTALL_REJECTED;
}
static const char *needs_error(const module_header_t *h, const void *image) {
    if (!h->needs_offset) return NULL;
    /* The list must end within the image. */
    uint32_t k = 0, most = (h->image_size - h->needs_offset) / (uint32_t)sizeof(module_need_t);
    const module_need_t *need;
    while (k < most && k < FIRMOIRE_MAX_NEEDS && need_in(h, image, h->image_size, k)) k++;
    if (k == most) return "bad list of needed modules";
    for (k = 0; (need = need_in(h, image, h->image_size, k)); k++) {
        if (is_cpu(need)) {
            if (met(need)) continue;
            return "this processor, or its setup, lacks what the module needs";
        }
        int n = newest_slot(need->module_id, SLOT_TRIAL, SLOT_GOOD);
        if (n >= 0 && reg.slot[n].version >= need->min_version) continue;
        kprintf("install: needs module %u v%u or newer\n", need->module_id, need->min_version);
        return "a needed module is missing";
    }
    return NULL;
}

/* The package that is being installed. Its slots stay empty in the registry until all
 * checks have passed. */
static struct {
    enum { CLOSED, RECEIVING, FAILED } state;
    install_result_t result;             /* if FAILED */
    bool is_checked;                     /* by module_install() */
    bool (*accept)(uint32_t module_id);
    module_header_t h;
    uint32_t received;                   /* bytes of the package */
    uint32_t slot, slots, ram;           /* the first slot, and how many */
    uint32_t payload_crc, slot_crc;
    uint32_t next_reloc;
    uint32_t block[64];                  /* external flash is slow at single words */
    uint8_t signature[FIRMOIRE_SIGNATURE_SIZE];
    firmoire_hash_t hash;
} pkg;

static bool stream_fail(const char *why) { /* NULL: no error, just nothing to do */
    pkg.state = FAILED;
    pkg.result = why ? reject(why) : INSTALL_NONE;
    return false;
}
/* Finds a place and prepares it, once the header is complete. */
static bool stream_open(void) {
    const module_header_t *h = &pkg.h;
    if (h->magic == OTHER_MAGIC) return stream_fail("for another processor");
    if (h->magic != FIRMOIRE_MAGIC) return stream_fail(NULL);
    const char *err = header_error(h);
    if (err) return stream_fail(err);
    if (is_known(h->module_id, h->version)) return stream_fail(NULL);
    if (pkg.accept && !pkg.accept(h->module_id)) return stream_fail("module not used here");

    pkg.slots = slots_for(h);
    use_t use[SLOT_COUNT];
    classify(use);
    int n = pick_run(use, h->module_id, pkg.slots);
    if (n < 0) return stream_fail("no free slot");
    pkg.slot = (uint32_t)n;
    bool drop[SLOT_COUNT] = { false }, ready[SLOT_COUNT], changed = false;
    for (uint32_t i = pkg.slot; i < pkg.slot + pkg.slots; i++) {
        ready[i] = erased(i);
        if (reg.slot[i].state != SLOT_EMPTY) drop[head(i)] = true;
    }
    bool evict = !alloc_ram(h, drop, false, &pkg.ram);
    if (evict && !alloc_ram(h, drop, true, &pkg.ram)) return stream_fail("no module RAM");

    /* Forget old owners of the slots and the RAM before destroying anything. */
    for (uint32_t i = 0; i < SLOT_COUNT; i++) {
        const slot_t *o = &reg.slot[i];
        if (!is_head(i) || !(drop[i] || (evict && o->module_id != h->module_id && evictable(i) &&
                                         overlaps(o, pkg.ram, ram_room(h))))) continue;
        forget(i);
        changed = true;
    }
    /* The same for ERASED marks, which would be wrong if the power fails during an erase below,
     * or during the first write to a slot: it may then still read blank. */
    for (uint32_t i = pkg.slot; i < pkg.slot + pkg.slots; i++) {
        if (!reg.slot[i].image_crc) continue;
        reg.slot[i].image_crc = 0;
        changed = true;
    }
    if (changed && !registry_save()) {
        load();
        return stream_fail("registry write failed");
    }
    uint32_t slot = slot_addr(pkg.slot);
    kprintf("install: module %u v%u -> slot %d, flash %x, ram %x, %u relocations, slots used: %u\n",
            h->module_id, h->version, n, slot + HDR, pkg.ram, h->reloc_count, pkg.slots);
    for (uint32_t i = pkg.slot; i < pkg.slot + pkg.slots; i++)
        if (!ready[i] && !flash_erase(slot_addr(i), SLOT_SIZE)) return stream_fail("flash error");
    if (!flash_program(slot, h, HDR)) return stream_fail("flash error");
    pkg.slot_crc = crc_update(0, h, HDR);
    return true;
}
/* Where in the image a relocation is. Instructions of RISC-V need not begin at a word. */
static bool is_code(uint32_t rel) { return FIRMOIRE_MAGIC == FIRMOIRE_MAGIC_RISCV && rel & FIRMOIRE_RELOC_CODE; }
static uint32_t place(uint32_t rel) {
    return is_code(rel) ? (rel & 0xFFFFCu) | (rel & 1) << 1 : rel & ~3u;
}
/* Two instructions form the distance from the code to something in RAM, and it changes by d. Returns the corrected one. low: the low 12 bits
 * before, which auipc needs, because the other one adds them with a sign. The lower half of the result does not depend on the upper half of the
 * instruction, so that half can be corrected before the other one has arrived. correct(new, low + d, -d) is the old instruction again. */
static uint32_t correct(uint32_t instruction, uint32_t low, uint32_t d) {
    switch (instruction & 0x7F) {
    case 0x17: /* auipc */
        low = (low & 0xFFF) - ((low & 0x800) << 1);
        return (((instruction & ~0xFFFu) + low + d + 0x800) & ~0xFFFu) | (instruction & 0xFFF);
    case 0x23: case 0x27: /* a store: the number is in two pieces */
        d += instruction >> 25 << 5 | (instruction >> 7 & 31);
        return (instruction & 0x01FFF07F) | (d & 0xFE0) << 20 | (d & 31) << 7;
    default: return instruction + (d << 20);
    }
}
static uint32_t halves(const void *p) {
    uint16_t half[2];
    memcpy(half, p, 4);
    return half[0] | (uint32_t)half[1] << 16;
}
/* The same for an instruction in the block with this offset in the image. False: only its first half was there, the rest comes with the next block. */
static bool correct_code(uint32_t rel, uint32_t image, uint32_t offset, uint32_t size, uint32_t d) {
    uint32_t at = place(rel), low = rel >> 20;
    uint8_t *block = (uint8_t *)pkg.block;
    uint16_t half[2] = { 0, 0 };
    bool first = at >= offset, second = at + 2 < offset + size;
    if (first) memcpy(&half[0], block + at - offset, 2);
    else half[0] = (uint16_t)correct(*(const uint16_t *)(image + at), low + d, 0 - d); /* it is in the slot, and corrected already */
    if (second) memcpy(&half[1], block + at + 2 - offset, 2);
    uint32_t c = correct(half[0] | (uint32_t)half[1] << 16, low, d);
    half[0] = (uint16_t)c;
    half[1] = (uint16_t)(c >> 16);
    if (first) memcpy(block + at - offset, &half[0], 2);
    if (second) memcpy(block + at + 2 - offset, &half[1], 2);
    return second;
}
/* Compares, because the table is used from flash: a wrong word there would spoil the image
 * before its CRC is taken. */
static bool slot_write(uint32_t addr, const void *data, uint32_t size) {
    return flash_program(addr, data, size) && memcmp((const void *)addr, data, size) == 0;
}
/* Words of the table or the image; offset: within that part. */
static bool stream_flush(bool is_table, uint32_t offset, uint32_t words) {
    uint32_t image = slot_addr(pkg.slot) + HDR, table = image + whole_units(pkg.h.image_size);
    if (is_table) {
        for (uint32_t i = 0; i < words; i++) {
            uint32_t rel = pkg.block[i];
            uint32_t before = i ? pkg.block[i - 1] : offset ? ((const uint32_t *)(table + offset))[-1] : 0;
            if ((rel & FIRMOIRE_RELOC_CODE && !is_code(rel)) ||
                place(rel) > pkg.h.image_size - 4 || ((i || offset) && (place(rel) < place(before) + 4)))
                return stream_fail("bad relocation table");
        }
    } else { /* the table is sorted, so one pass is enough */
        for (; pkg.next_reloc < pkg.h.reloc_count; pkg.next_reloc++) {
            uint32_t rel = ((const uint32_t *)table)[pkg.next_reloc];
            if (place(rel) >= offset + 4 * words) break;
            uint32_t to_flash = image - pkg.h.link_flash_base, to_ram = pkg.ram - pkg.h.link_ram_base;
            if (!is_code(rel)) pkg.block[(place(rel) - offset) / 4] += rel & FIRMOIRE_RELOC_RAM ? to_ram : to_flash;
            else if (!correct_code(rel, image, offset, 4 * words, to_ram - to_flash)) break;
        }
        pkg.slot_crc = crc_update(pkg.slot_crc, pkg.block, 4 * words);
    }
    uint32_t size = whole_units(4 * words);
    while (words < size / 4) pkg.block[words++] = 0;
    return slot_write((is_table ? table : image) + offset, pkg.block, size) || stream_fail("flash error");
}

void module_stream_begin(bool (*accept)(uint32_t module_id)) {
    pkg.state = RECEIVING;
    pkg.accept = accept;
    pkg.is_checked = false;
    pkg.received = pkg.payload_crc = pkg.next_reloc = 0;
    firmoire_hash_start(&pkg.hash);
}
bool module_stream_write(const void *data, uint32_t len) {
    const uint8_t *p = data;
    while (len && pkg.state == RECEIVING) {
        /* The part of the package that the next byte belongs to: from begin to end. */
        uint32_t table = HDR + 4 * pkg.h.reloc_count, image = table + pkg.h.image_size;
        uint32_t at = pkg.received, begin, end;
        uint8_t *to;
        if (at < HDR) begin = 0, end = HDR, to = (uint8_t *)&pkg.h + at;
        else if (at < image) {
            begin = at < table ? HDR : table;
            end = at < table ? table : image;
            to = (uint8_t *)pkg.block + (at - begin) % sizeof pkg.block;
            uint32_t full = at - (at - begin) % sizeof pkg.block + sizeof pkg.block;
            if (end > full) end = full;
        } else begin = image, end = image + FIRMOIRE_SIGNATURE_SIZE, to = pkg.signature + (at - image);
        if (at >= end) return stream_fail("too long");

        uint32_t n = len < end - at ? len : end - at;
        memcpy(to, p, n);
        pkg.received += n;
        if (at < HDR || at < image) {
            if (!pkg.is_checked) firmoire_hash_add(&pkg.hash, p, n);
            if (at >= HDR) pkg.payload_crc = crc_update(pkg.payload_crc, p, n);
        }
        p += n;
        len -= n;
        if (pkg.received < end) continue;
        if (at < HDR) stream_open();
        else if (at < image) {
            uint32_t offset = (at - begin) / sizeof pkg.block * sizeof pkg.block;
            stream_flush(at < table, offset, (end - begin - offset) / 4);
        }
    }
    return pkg.state == RECEIVING;
}
static const char *stream_check(void) {
    const module_header_t *h = &pkg.h;
    uint32_t slot = slot_addr(pkg.slot), size = HDR + 4 * h->reloc_count + h->image_size;
    if (pkg.received < HDR || pkg.received != size + (pkg.is_checked ? 0 : FIRMOIRE_SIGNATURE_SIZE)) return "incomplete";
    if (pkg.payload_crc != h->payload_crc) return "bad payload CRC";
    if (!pkg.is_checked) {
        const char *err = needs_error(h, (const void *)(slot + HDR));
        if (err) return err;
        if (!firmoire_verify_hash(&pkg.hash, pkg.signature)) return "bad signature";
    }
    if (pkg.slot_crc != crc_update(0, (const void *)slot, HDR + h->image_size)) return "flash verify failed";
    return NULL;
}
install_result_t module_stream_end(void) {
    if (pkg.state == CLOSED) return INSTALL_NONE;
    if (pkg.state == RECEIVING) {
        const char *err = stream_check();
        if (err) stream_fail(err);
    }
    bool good = pkg.state == RECEIVING;
    pkg.state = CLOSED;
    if (!good) return pkg.result;

    /* Commit point: until this is written the module does not exist. */
    for (uint32_t i = 1; i < pkg.slots; i++) reg.slot[pkg.slot + i] = (slot_t){ .state = SLOT_MORE };
    reg.slot[pkg.slot] = (slot_t){ .state = SLOT_TRIAL, .slots = (uint8_t)pkg.slots,
                                  .module_id = pkg.h.module_id, .version = pkg.h.version, .ram_base = pkg.ram, .ram_size = ram_room(&pkg.h), .image_crc = pkg.slot_crc };
    firmoire_retained.failed[pkg.slot] = 0;
    if (!registry_save()) {
        load();
        return reject("registry write failed");
    }
    return INSTALL_OK;
}

install_result_t module_install(uint32_t staged) {
    const module_header_t *h = (const module_header_t *)staged;
    if (h->magic == OTHER_MAGIC) return reject("for another processor");
    if (h->magic != FIRMOIRE_MAGIC) return INSTALL_NONE;
    const char *err = header_error(h);
    if (err) return reject(err);
    const uint32_t most = STAGING_SIZE - HDR - FIRMOIRE_SIGNATURE_SIZE;
    if (h->image_size > most || h->reloc_count > (most - h->image_size) / 4) return reject("bad geometry");
    uint32_t payload = 4 * h->reloc_count + h->image_size, size = HDR + payload;
    if (h->payload_crc != crc_update(0, h + 1, payload)) return reject("bad payload CRC");
    if (is_known(h->module_id, h->version)) return INSTALL_NONE;
    if ((err = needs_error(h, (const uint32_t *)(h + 1) + h->reloc_count))) return reject(err);
    /* Last check, because it is slow; still before anything is changed. */
    if (!firmoire_verify(h, size, (const uint8_t *)h + size)) return reject("bad signature");
    module_stream_begin(NULL);
    pkg.is_checked = true;
    module_stream_write(h, size);
    return module_stream_end();
}

/* The slots for a new version of each module, if it needs as many as the current one. They may
 * overlap: this is for the next installation. False if one of them would not fit. */
static bool choose(bool want[SLOT_COUNT]) {
    bool fits = true, any = false;
    use_t use[SLOT_COUNT];
    classify(use);
    memset(want, 0, SLOT_COUNT * sizeof want[0]);
    for (uint32_t i = 0; i <= SLOT_COUNT; i++) {
        if (i < SLOT_COUNT ? !is_head(i) || use[i] != USED : any) continue;
        bool none = i == SLOT_COUNT; /* nothing installed yet */
        uint32_t n = none ? 1 : reg.slot[i].slots;
        int first = pick_run(use, none ? 0 : reg.slot[i].module_id, n);
        any = true;
        if (first < 0) fits = false;
        else for (uint32_t k = 0; k < n; k++) want[(uint32_t)first + k] = true;
    }
    return fits;
}
bool module_prepare(void) {
    if (pkg.state == RECEIVING) stream_fail("interrupted"); /* its slots may be erased below */
    /* First the registry, then the flash, as in stream_open(). Once more after giving up a
     * version, because that may change which slots an installation will choose. */
    bool want[SLOT_COUNT], fits, changed = false, erase = false;
    for (bool again = true; again;) {
        again = false;
        fits = choose(want);
        for (uint32_t i = 0; i < SLOT_COUNT; i++) {
            if (!want[i] || reg.slot[i].state == SLOT_EMPTY) continue;
            forget(head(i));
            again = changed = true;
        }
    }
    for (uint32_t i = 0; i < SLOT_COUNT; i++) {
        want[i] = want[i] && !erased(i);
        if (!want[i]) continue;
        erase = true;
        changed |= reg.slot[i].image_crc != 0;
        reg.slot[i].image_crc = 0;
    }
    if (changed && !registry_save()) {
        load();
        return false;
    }
    for (uint32_t i = 0; i < SLOT_COUNT; i++) {
        if (!want[i]) continue;
        if (flash_erase(slot_addr(i), SLOT_SIZE) && blank(slot_addr(i), SLOT_SIZE)) reg.slot[i].image_crc = ERASED;
        else fits = false;
    }
    if (erase && !registry_save()) {
        load();
        return false;
    }
    /* Enough for one installation, its starts and its confirmation or rejection. */
    uint32_t i = free_record();
    if (i + (RECORDS < 16 ? RECORDS / 2 : 8) <= RECORDS || registry_switch()) return fits;
    load();
    return false;
}

static void remember_rejected(uint32_t id, uint32_t version) {
    uint32_t n = 0;
    while (n < REJECTED_COUNT && !(reg.rejected[n].used && reg.rejected[n].module_id == id)) n++;
    if (n < REJECTED_COUNT) {
        if (version > reg.rejected[n].version) reg.rejected[n].version = version;
        return;
    }
    for (n = 0; n < REJECTED_COUNT && reg.rejected[n].used; n++) {}
    if (n == REJECTED_COUNT) { /* full: drop the oldest entry */
        memmove(&reg.rejected[0], &reg.rejected[1], sizeof reg.rejected - sizeof reg.rejected[0]);
        n--;
    }
    reg.rejected[n] = (known_t){ .used = 1, .module_id = id, .version = version };
}
/* Before the slots of a module are freed. Not saved yet. False if there is no room. */
static bool remember_removed(uint32_t id) {
    int newest = newest_slot(id, SLOT_GOOD, SLOT_GOOD);
    if (newest < 0) return true; /* never confirmed, or an earlier entry says more */
    known_t *to = NULL;
    for (uint32_t i = 0; i < REMOVED_COUNT; i++) {
        known_t *r = &reg.removed[i];
        if (r->used && r->module_id == id) {
            to = r;
            break;
        }
        /* An entry is not needed while the module is there again, in that version or a newer one. */
        int back = r->used ? newest_slot(r->module_id, SLOT_GOOD, SLOT_GOOD) : -1;
        if (!r->used || (back >= 0 && reg.slot[back].version >= r->version)) to = r;
    }
    if (!to) return false;
    uint32_t version = reg.slot[newest].version;
    if (to->used && to->module_id == id && to->version > version) version = to->version;
    *to = (known_t){ .used = 1, .module_id = id, .version = version };
    return true;
}
/* Not the version's fault: it may be installed again. */
static void drop_damaged(uint32_t i) {
    kprintf("loader: module %u v%u removed, image CRC mismatch\n", reg.slot[i].module_id, reg.slot[i].version);
    remember_removed(reg.slot[i].module_id);
    forget(i);
    registry_save();
}

static void set_variables(uint32_t i) {
    const module_header_t *h = slot_header(i);
    const uint8_t *init_data = (const uint8_t *)(h + 1) + h->data_offset;
    uint8_t *ram = (uint8_t *)reg.slot[i].ram_base;
    for (uint32_t n = 0; n < h->ram_size; n++) ram[n] = n < h->data_size ? init_data[n] : 0;
}

/* The image has passed its CRC, but older modules have something else in this place. */
static const char *contents_of(uint32_t n) {
    const module_header_t *h = slot_header(n);
    const char *image = (const char *)(h + 1), *text = image + h->entry_offset + sizeof(module_entry_t);
    if (text + sizeof FIRMOIRE_CONTAINS > image + h->image_size || memcmp(text, FIRMOIRE_CONTAINS, sizeof FIRMOIRE_CONTAINS - 1)) return "";
    text += sizeof FIRMOIRE_CONTAINS - 1;
    for (uint32_t i = 0; i <= FIRMOIRE_CONTAINS_MAX && text + i < image + h->image_size; i++) {
        if (!text[i]) return text;
        if (text[i] < ' ' || text[i] > '~') break;
    }
    return "";
}
const module_entry_t *module_start(uint32_t id, const core_api_t *api) {
    for (uint32_t i = 0; i < SLOT_COUNT; i++) {
        slot_t *s = &reg.slot[i];
        if (!is_head(i) || s->module_id != id) continue;
        const module_header_t *h = slot_header(i);
        const module_need_t *need = NULL;
        bool abi = abi_ok(h);
        if (abi && !h->needs_offset) continue; /* checked below if it gets started */
        /* Skipped versions are kept and not blamed: what they need may come back. */
        if (image_ok(i)) {
            if (!abi) kprintf("loader: module %u v%u skipped, it needs another core ABI\n", s->module_id, s->version);
            else if ((need = unmet_need(i)) && is_cpu(need))
                kprintf("loader: module %u v%u skipped, the processor lacks what it needs\n", s->module_id, s->version);
            else if (need)
                kprintf("loader: module %u v%u skipped, it needs module %u v%u or newer, confirmed\n", s->module_id, s->version,
                        need->module_id, need->min_version);
        } else {
            drop_damaged(i);
        }
    }
    int n;
    uint64_t below = UINT64_MAX;
    while ((n = startable_below(id, SLOT_TRIAL, below)) >= 0) {
        slot_t *s = &reg.slot[n];
        const module_header_t *h = slot_header((uint32_t)n);
        uint32_t image = (uint32_t)(h + 1);

        if (!image_ok((uint32_t)n)) {
            drop_damaged((uint32_t)n);
            continue;
        }
        /* Count the start before running any module code; module_confirm()
         * clears the count. What a module on trial is lent to does not count: the
         * attempts of that one are limited. */
        bool counts = !on_trial_ground((uint32_t)n);
        if (!counts) {
        } else if (s->state == SLOT_TRIAL) {
            if (s->attempts >= MAX_FAILED_STARTS) {
                kprintf("loader: module %u v%u marked bad: never confirmed\n", s->module_id, s->version);
                remember_rejected(id, s->version);
                forget((uint32_t)n);
                registry_save();
                continue;
            }
            s->attempts++;
            registry_save();
        } else if (++firmoire_retained.failed[n] > 1) {
            kprintf("loader: module %u v%u was not confirmed in the previous boot\n", s->module_id, s->version);
        }

        set_variables((uint32_t)n);
        const module_entry_t *e = (const module_entry_t *)(image + h->entry_offset);
        const char *contents = contents_of((uint32_t)n);
        kprintf("loader: starting module %u v%u from slot %d%s%s\n", s->module_id, s->version, n, *contents ? ", contains " : "", contents);
        module_init_t result;
        if (module_enter) {
            module_place_t place = { .id = id, .version = s->version, .entry = e, .image = image, .image_size = h->image_size,
                                     .ram = s->ram_base, .ram_size = s->ram_size };
            const module_need_t *need;
            for (uint32_t k = 0; (need = need_of((uint32_t)n, k)); k++)
                if (!is_cpu(need)) place.needs[place.need_count++] = need->module_id;
            result = module_enter(&place, api);
        } else {
            result = e->init(api) == 0 ? MODULE_HEALTHY : MODULE_BROKEN;
        }
        if (result == MODULE_LEFT_OUT || result == MODULE_NOT_NOW) { /* as if it had not been tried */
            if (!counts) {
            } else if (s->state != SLOT_TRIAL) {
                firmoire_retained.failed[n]--;
            } else {
                s->attempts--;
                registry_save();
            }
            if (result == MODULE_LEFT_OUT) return NULL;
            below = s->version;
            continue;
        }
        if (result != MODULE_HEALTHY)
            kprintf("loader: module %u v%u init failed%s\n", s->module_id, s->version, result == MODULE_BROKEN ? ", resetting" : "");
        if (result == MODULE_BROKEN) board_reset(); /* it may have left callbacks behind */
        if (result == MODULE_CONTAINED && !counts) return NULL; /* it would go on forever: first the other one must change */
        if (result == MODULE_CONTAINED) continue;
        running[n] = true;
        lent[n] = false;
        return e;
    }
    kprintf("loader: no usable version of module %u\n", id);
    return NULL;
}

bool module_stop(uint32_t id) {
    int slot = -1;
    const module_need_t *need;
    for (uint32_t i = 0; i < SLOT_COUNT; i++) {
        if (!running[i]) continue;
        if (reg.slot[i].module_id == id) slot = (int)i;
        for (uint32_t k = 0; (need = need_of(i, k)); k++)
            if (need->module_id == id) return false;
    }
    if (slot < 0) return false;
    const module_header_t *h = slot_header((uint32_t)slot);
    if (!module_enter) ((const module_entry_t *)((uint32_t)(h + 1) + h->entry_offset))->deinit();
    running[slot] = lent[slot] = false;
    return true;
}

bool module_lend(uint32_t id) {
    for (uint32_t i = 0; i < SLOT_COUNT; i++) {
        if (!running[i] || reg.slot[i].module_id != id) continue;
        lent[i] = reg.slot[i].state == SLOT_TRIAL || firmoire_retained.failed[i];
        return true;
    }
    return false;
}

bool module_reset_variables(uint32_t id) {
    for (uint32_t i = 0; i < SLOT_COUNT; i++) {
        if (!running[i] || reg.slot[i].module_id != id) continue;
        set_variables(i);
        return true;
    }
    return false;
}

void module_confirm(uint32_t id) {
    for (uint32_t i = 0; i < SLOT_COUNT; i++) {
        slot_t *s = &reg.slot[i];
        if (s->module_id != id || !running[i] || on_trial_ground(i)) continue;
        lent[i] = false;
        firmoire_retained.failed[i] = 0;
        if (s->state == SLOT_TRIAL) {
            s->state = SLOT_GOOD;
            registry_save();
        }
    }
}

bool module_on_trial(uint32_t id) {
    for (uint32_t n = 0; n < SLOT_COUNT; n++)
        if (running[n] && reg.slot[n].module_id == id)
            return reg.slot[n].state == SLOT_TRIAL && startable_slot(id, SLOT_GOOD) >= 0;
    return false;
}

bool module_is_settled(uint32_t id) {
    int n = startable_slot(id, SLOT_TRIAL);
    return n < 0 || (reg.slot[n].state == SLOT_GOOD && !firmoire_retained.failed[n]);
}

int module_running_version(uint32_t id, uint32_t *version) {
    for (uint32_t i = 0; i < SLOT_COUNT; i++) {
        if (!running[i] || reg.slot[i].module_id != id) continue;
        *version = reg.slot[i].version;
        return 1;
    }
    return 0;
}

const char *module_contents(uint32_t id) {
    for (uint32_t i = 0; i < SLOT_COUNT; i++)
        if (running[i] && reg.slot[i].module_id == id) return contents_of(i);
    return "";
}

const void *module_find(uint32_t id, uint32_t min_version) {
    int i = running_slot(id, min_version);
    if (i < 0) return NULL;
    const module_header_t *h = slot_header((uint32_t)i);
    return ((const module_entry_t *)((uint32_t)(h + 1) + h->entry_offset))->exports;
}

bool module_read(uint32_t id, uint32_t version, uint32_t offset, void *buf, uint32_t len) {
    uint32_t i = 0;
    while (i < SLOT_COUNT && (!is_head(i) || reg.slot[i].module_id != id ||
                              reg.slot[i].version != version)) i++;
    if (i == SLOT_COUNT) return false;
    const module_header_t *h = slot_header(i);
    if (header_error(h) || slots_for(h) > reg.slot[i].slots) return false;
    uint32_t image = slot_addr(i) + HDR, size = h->image_size, count = h->reloc_count;
    const uint32_t *rel = (const uint32_t *)(image + whole_units(size));
    if (offset > HDR + 4 * count + size || len > HDR + 4 * count + size - offset) return false;

    uint8_t *to = buf;
    while (len && offset < HDR + 4 * count) { /* header, then table */
        uint32_t n = (offset < HDR ? HDR : HDR + 4 * count) - offset;
        if (n > len) n = len;
        memcpy(to, offset < HDR ? (const uint8_t *)h + offset : (const uint8_t *)rel + (offset - HDR), n);
        to += n;
        offset += n;
        len -= n;
    }
    if (!len) return true;
    offset -= HDR + 4 * count; /* now within the image */
    memcpy(to, (const uint8_t *)image + offset, len);

    /* Undo the corrections, from the first word that ends after the start of the range. */
    uint32_t low = 0, high = count;
    while (low < high) {
        uint32_t mid = (low + high) / 2;
        if (place(rel[mid]) + 4 > offset) high = mid;
        else low = mid + 1;
    }
    uint32_t to_flash = image - h->link_flash_base, to_ram = reg.slot[i].ram_base - h->link_ram_base;
    for (; low < count && place(rel[low]) < offset + len; low++) {
        uint32_t at = place(rel[low]);
        if (at >= size) break; /* damaged */
        uint32_t w = halves((const void *)(image + at)), d = to_ram - to_flash;
        if (is_code(rel[low])) w = correct(w, (rel[low] >> 20) + d, 0 - d);
        else w -= rel[low] & FIRMOIRE_RELOC_RAM ? to_ram : to_flash;
        for (uint32_t b = 0; b < 4; b++, w >>= 8)
            if (at + b - offset < len) to[at + b - offset] = (uint8_t)w;
    }
    return true;
}

bool module_at(uint32_t address, uint32_t *id, uint32_t *version, uint32_t *offset) {
    for (uint32_t i = 0; i < SLOT_COUNT; i++) {
        uint32_t image = slot_addr(i) + HDR;
        if (!is_head(i) || address < image || address >= slot_addr(i) + room(i)) continue;
        *id = reg.slot[i].module_id;
        *version = reg.slot[i].version;
        *offset = address - image;
        return true;
    }
    return false;
}

bool module_next(uint32_t *id) {
    uint32_t next = UINT32_MAX;
    for (uint32_t i = 0; i < SLOT_COUNT; i++)
        if (is_head(i) && reg.slot[i].module_id > *id && reg.slot[i].module_id < next) next = reg.slot[i].module_id;
    if (next == UINT32_MAX) return false;
    *id = next;
    return true;
}

bool module_remove(uint32_t id) {
    bool changed = false;
    for (uint32_t i = 0; i < SLOT_COUNT; i++)
        if (running[i] && reg.slot[i].module_id == id) return false;
    if (!remember_removed(id)) {
        kprintf("loader: module %u stays: too many removed ones to remember\n", id);
        return false;
    }
    for (uint32_t i = 0; i < SLOT_COUNT; i++) {
        if (!is_head(i) || reg.slot[i].module_id != id) continue;
        forget(i);
        changed = true;
    }
    if (!changed || registry_save()) return true;
    load();
    return false;
}

static bool forget_known(known_t *list, uint32_t count, uint32_t id) {
    bool changed = false;
    for (uint32_t i = 0; i < count; i++) {
        if (!list[i].used || list[i].module_id != id) continue;
        list[i] = (known_t){ 0 };
        changed = true;
    }
    if (!changed || registry_save()) return true;
    load();
    return false;
}
void module_forget_bad(uint32_t id) { forget_known(reg.rejected, REJECTED_COUNT, id); }
bool module_forget_removed(uint32_t id) { return forget_known(reg.removed, REMOVED_COUNT, id); }
