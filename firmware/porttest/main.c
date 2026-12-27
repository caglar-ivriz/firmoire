/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Is a port right? Checks what port/common/board_api.h asks for, before the loader depends on it. See PORTING.md.
 * Erases the registry and the slots. Resets itself several times. Takes about half a minute. */
#include <stdlib.h>
#include <string.h>
#include "board.h"

#define REG(a) (*(volatile uint32_t *)(a))
#define STAGE_MAGIC 0x90127E57u
#ifdef __ZEPHYR__ /* names in its linker script; it has its own SysTick handler */
#include <zephyr/kernel.h>
#define _firmware  __rom_region_start
#define _sidata    __rom_region_end
#define _ram_start _image_ram_start
#define _estack    _image_ram_end
#define ms         k_uptime_get_32()
extern char _firmware[], _sidata[], _ram_start[], _estack[];
#else
extern uint32_t _firmware, _sidata, _ram_start, _estack;
#endif

static BOARD_KEPT struct { uint32_t magic, stage, failures, pattern[64]; } kept;
static uint32_t in_data = 0x12345678u, in_bss;

#ifndef __ZEPHYR__
static volatile uint32_t ms;
void SysTick_Handler(void) { ms++; }
static void start_time(void) { board_tick_start(1000); }
#else
static void start_time(void) {}
#endif

static bool check(bool good, const char *what) {
    kprintf("%s: %s\n", good ? "ok" : "FAIL", what);
    if (!good) kept.failures++;
    return good;
}
/* A crash with a number in each register, and two on the stack */
#define MARK 0xA0u
#ifdef __riscv
#define SET(r) "li x" #r ", 0xA0 + " #r "\n"
#define FIRST 3u
#define LAST  31u
static _Noreturn void crash_here(void) {
    __asm volatile(SET(3) SET(4) SET(5) SET(6) SET(7) SET(8) SET(9) SET(10) SET(11) SET(12) SET(13) SET(14) SET(15) SET(16) SET(17) SET(18) SET(19) SET(20)
                   SET(21) SET(22) SET(23) SET(24) SET(25) SET(26) SET(27) SET(28) SET(29) SET(30) SET(31) "addi sp, sp, -16\n sw x10, 0(sp)\n sw x11, 4(sp)\n unimp");
    __builtin_unreachable();
}
#define PUSHED 10u
#else
#define SET(r) "mov r" #r ", #0xA0 + " #r "\n"
#define FIRST 0u
#define LAST  12u
static _Noreturn void crash_here(void) {
    __asm volatile(SET(0) SET(1) SET(2) SET(3) SET(4) SET(5) SET(6) SET(7) SET(8) SET(9) SET(10) SET(11) SET(12) "push {r0, r1}\n udf #0");
    __builtin_unreachable();
}
#define PUSHED 0u
#endif
static bool crash_is_known(void) {
    const crash_t *c = crash_last();
    if (!c || c->task) return false;
    bool good = c->known == (uint32_t)((1ull << CRASH_REGISTERS) - 1) && c->stack_at == c->reg[CRASH_SP];
    for (uint32_t i = FIRST; i <= LAST; i++) good &= c->reg[i] == MARK + i;
    const uint32_t most = CRASH_STACK_WORDS; /* may be 0 */
    for (uint32_t i = 0; i < 2 && i < most; i++) good &= c->words > i && c->stack[i] == MARK + PUSHED + i;
    return good && c->reg[CRASH_PC] - ((uint32_t)crash_here & ~1u) < 256 && c->cause;
}
static _Noreturn void next_stage(uint32_t stage) {
    kept.stage = stage;
    board_reset();
}
static uint32_t firmware_sum(void) {
    uint32_t sum = 0;
    for (uint32_t a = (uint32_t)&_firmware; a < (uint32_t)&_sidata; a += 4) sum = (sum << 1 | sum >> 31) ^ REG(a);
    return sum;
}
static bool all(uint32_t addr, uint32_t size, uint32_t value) {
    for (uint32_t i = 0; i < size; i += 4)
        if (REG(addr + i) != value) return false;
    return true;
}
static bool overlap(uint32_t a, uint32_t a_size, uint32_t b, uint32_t b_size) { return a < b + b_size && b < a + a_size; }

static void memory_map(void) {
    uint32_t slots = SLOT_COUNT * SLOT_SIZE, ram = (uint32_t)&_ram_start, ram_size = (uint32_t)&_estack - ram;
    uint32_t fw = (uint32_t)&_firmware, fw_size = (uint32_t)&_sidata - fw;
    check(SLOT_COUNT >= 2 && SLOT_COUNT <= 255 && SLOT_SIZE % 4 == 0 && MODRAM_SIZE % 4 == 0, "sizes");
    check(!overlap(REGISTRY_ADDR, 2 * SECTOR_SIZE, SLOT_ADDR, slots), "registry and slots are apart");
    check(!overlap(fw, fw_size, SLOT_ADDR, slots) && !overlap(fw, fw_size, REGISTRY_ADDR, 2 * SECTOR_SIZE),
          "firmware is outside of both");
    check(!overlap(ram, ram_size, MODRAM_ADDR, MODRAM_SIZE) && !overlap((uint32_t)&kept, sizeof kept, MODRAM_ADDR, MODRAM_SIZE),
          "RAM of modules is not used by the firmware");
}
static void module_ram(void) {
    bool good = true;
    for (uint32_t inverted = 0; inverted < 2; inverted++) {
        for (uint32_t a = MODRAM_ADDR; a < MODRAM_ADDR + MODRAM_SIZE; a += 4) REG(a) = a ^ (0 - inverted);
        for (uint32_t a = MODRAM_ADDR; a < MODRAM_ADDR + MODRAM_SIZE; a += 4) good &= REG(a) == (a ^ (0 - inverted));
    }
    REG(MODRAM_ADDR) = REG(MODRAM_ADDR + 4) = 0;
    *(volatile uint8_t *)(MODRAM_ADDR + 1) = 0x5A;
    *(volatile uint32_t *)(MODRAM_ADDR + 3) = 0x11223344u; /* compilers use unaligned accesses */
    good &= REG(MODRAM_ADDR) == 0x44005A00u && REG(MODRAM_ADDR + 4) == 0x00112233u;
    check(good, "RAM of modules: words, bytes, unaligned words");
}

static void flash_contents(void) {
    static uint32_t data[64];
    const uint32_t registry2 = REGISTRY_ADDR + SECTOR_SIZE, slot0 = SLOT_ADDR, slot1 = SLOT_ADDR + SLOT_SIZE;
    const uint32_t last = SLOT_ADDR + SLOT_COUNT * SLOT_SIZE - sizeof data;
    for (uint32_t i = 0; i < 64; i++) data[i] = i * 0x01010101u ^ 0xA5C3F00Fu;
    uint32_t sum = firmware_sum(), begin = ms;
    check(flash_erase(REGISTRY_ADDR, 2 * SECTOR_SIZE) && flash_erase(slot0, 2 * SLOT_SIZE) &&
          flash_erase(SLOT_ADDR + (SLOT_COUNT - 1) * SLOT_SIZE, SLOT_SIZE), "erase");
    kprintf("erasing took %u ms or more\n", ms - begin); /* interrupts may have been held up */
    check(all(REGISTRY_ADDR, 2 * SECTOR_SIZE, UINT32_MAX) && all(slot0, 2 * SLOT_SIZE, UINT32_MAX), "erased memory reads as ones");
    bool good = true;
    const uint32_t unit = FLASH_WRITE_SIZE;
    for (uint32_t i = 0; i < 64; i += unit / 4) good &= flash_program(slot0 + SLOT_SIZE - sizeof data + 4 * i, &data[i], unit); /* single units */
    good &= flash_program(slot1, data, sizeof data) && flash_program(slot1 + 1024 + unit, data + unit / 4, 256 - unit) && flash_program(last, data, sizeof data);
    good &= flash_program(REGISTRY_ADDR, data, sizeof data) && flash_program(registry2, data, sizeof data);
    check(good, "program");
    check(!memcmp((void *)(slot0 + SLOT_SIZE - sizeof data), data, sizeof data) && !memcmp((void *)slot1, data, sizeof data) &&
          !memcmp((void *)(slot1 + 1024 + unit), data + unit / 4, 256 - unit) && !memcmp((void *)last, data, sizeof data) &&
          REG(slot1 + 1024) == UINT32_MAX && REG(slot1 + 1280) == UINT32_MAX, "what was programmed can be read, and nothing else changed");
    check(flash_erase(slot0, SLOT_SIZE) && all(slot0, SLOT_SIZE, UINT32_MAX) && REG(slot1) == data[0] && REG(registry2) == data[0],
          "erasing a slot leaves its neighbours");
    check(flash_erase(REGISTRY_ADDR, SECTOR_SIZE) && all(REGISTRY_ADDR, SECTOR_SIZE, UINT32_MAX) && REG(registry2) == data[0],
          "the registry sectors are erased separately");
    static const uint32_t zeros[16];
    const uint32_t slots_end = SLOT_ADDR + SLOT_COUNT * SLOT_SIZE;
    good = !flash_erase((uint32_t)&_firmware, SECTOR_SIZE) && !flash_erase(slots_end, SLOT_SIZE) &&
           !flash_erase(REGISTRY_ADDR, 3 * SECTOR_SIZE) && !flash_erase(slot1, SLOT_SIZE / 2) && !flash_erase(slot0 + 4, SLOT_SIZE) &&
           !flash_program(REGISTRY_ADDR - unit, zeros, unit) && !flash_program(slots_end, zeros, unit) &&
           !flash_program(SLOT_ADDR - unit, zeros, 2 * unit) && !flash_program(slot0 + unit / 2, zeros, unit) && !flash_program(slot0, zeros, unit - 1);
    check(good && REG(slot0) == UINT32_MAX && REG(slot1) == data[0], "refuses other addresses and parts of units");
    check(firmware_sum() == sum, "firmware is unchanged");
}
/* Other code at an address that ran before, without a reset in between: finds caches that keep old instructions. */
static void new_code(uint32_t slot) {
    uint32_t results = 0;
    for (uint32_t n = 1; n <= 4; n++) {
#ifdef __riscv
        const uint32_t code[8] = {0x80824501u | n << 2}, thumb = 0; /* li a0, n; ret */
#else
        const uint32_t code[8] = {0x47702000u | n}, thumb = 1; /* movs r0, #n; bx lr */
#endif
        if (!flash_erase(slot, SLOT_SIZE) || !flash_program(slot, code, sizeof code)) break;
        results = results * 10 + ((uint32_t (*)(void))(slot | thumb))();
    }
    check(results == 1234, "code runs in a slot, and new code replaces it at once");
}
static void rest(void) {
    void *p = malloc(4096);
    check(p && !overlap((uint32_t)p, 4096, MODRAM_ADDR, MODRAM_SIZE), "malloc");
    free(p);
#ifdef BOARD_HAS_TRNG
    static uint32_t a[64], b[64];
    bool good = board_entropy(a, sizeof a) && board_entropy(b, sizeof b) && memcmp(a, b, sizeof a);
    uint32_t ones = 0;
    for (int i = 0; i < 64; i++) ones += (uint32_t)__builtin_popcount(a[i]);
    check(good && ones > 1024 - 160 && ones < 1024 + 160, "random numbers"); /* 7 standard deviations */
#endif
#ifdef BOARD_HAS_TEMPERATURE
    int32_t t = 0;
    check(board_temperature(&t) && t > -20000 && t < 100000, "temperature");
    kprintf("%d degrees\n", t / 1000);
#endif
}
static void keep_feeding(uint32_t time) {
    for (uint32_t begin = ms; ms - begin < time;) board_watchdog_feed();
}

int main(void) {
    board_init();
    start_time();
    if (kept.magic != STAGE_MAGIC) kept.magic = STAGE_MAGIC, kept.stage = kept.failures = 0;
    kprintf("\n--- stage %u ---\n", kept.stage);
    switch (kept.stage) {
    case 0: {
        memory_map();
        module_ram();
        flash_contents();
        new_code(SLOT_ADDR);
        new_code(SLOT_ADDR + (SLOT_COUNT - 1) * SLOT_SIZE);
        rest();
        uint32_t begin = ms;
        for (volatile uint32_t i = 0; ms == begin && i < CPU_HZ; i++) {}
        check(ms != begin, "SysTick interrupts");
        for (uint32_t i = 0; i < 64; i++) kept.pattern[i] = ~i * 0x9E3779B9u;
        in_data = in_bss = 1;
        next_stage(1);
    }
    case 1: {
        bool good = true;
        for (uint32_t i = 0; i < 64; i++) good &= kept.pattern[i] == ~i * 0x9E3779B9u;
        check(good, ".noinit survives board_reset()");
        check(in_data == 0x12345678u && in_bss == 0, ".data and .bss are set up again");
        static const uint32_t zeros[8];
        kept.stage = 2;
        flash_erase(SLOT_ADDR, SLOT_SIZE);
        flash_power_cut_after = 3;
        flash_program(SLOT_ADDR, zeros, sizeof zeros);
        check(false, "flash_power_cut_after");
        break;
    }
    case 2:
        const uint32_t done = (12 + FLASH_WRITE_SIZE - 1) / FLASH_WRITE_SIZE * FLASH_WRITE_SIZE;
        check(all(SLOT_ADDR, done, 0) && all(SLOT_ADDR + done, 32 - done, UINT32_MAX), "flash_power_cut_after resets after the third word");
        kept.stage = 3;
        crash_forget();
        kprintf("the next fault is intended\n");
        crash_here();
    case 3: {
        check(true, "a fault leads to a reset");
        check(crash_is_known(), "after which all registers and the stack are still known");
        crash_forget();
        check(!crash_last(), "until they are no longer needed");
        board_watchdog_start();
        bool good = true; /* the driver feeds the watchdog, however long this takes */
        for (uint32_t i = 0; i < SLOT_COUNT && i < 12; i++) good &= flash_erase(SLOT_ADDR + i * SLOT_SIZE, SLOT_SIZE);
        good &= flash_erase(REGISTRY_ADDR, 2 * SECTOR_SIZE);
        keep_feeding(12000);
        check(good, "no reset while the watchdog is fed");
        kept.stage = 4;
        kprintf("hanging, with interrupts off\n");
        board_interrupts_off();
        for (;;) {}
    }
    case 4:
        check(true, "the watchdog ends a hang");
        break;
    }
    bool good = !kept.failures;
    kept.magic = 0;
    kprintf("porttest: %s\n", good ? "this port is fine" : "FAILED");
    board_exit(good);
}
