/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* The screen itself is a module: LVGL together with the design. Everything on it keeps
 * working while a new design arrives (tools/update.py), which then takes over without a
 * restart. A design that crashes is rolled back. */
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "board.h"
#include "counter_module.h"
#include "firmoire_loader.h"
#include "firmoire_update.h"
#include "mbedtls_module.h"
#include "screen_module.h"
#if defined BOARD_HAS_LCD || defined BOARD_HAS_LCD_MEMORY
#include "lcd.h"
#define WIDTH  LCD_WIDTH
#define HEIGHT LCD_HEIGHT
#else
#define WIDTH  480
#define HEIGHT 272
#endif

static volatile uint32_t ms;
void SysTick_Handler(void) { ms++; }
static uint32_t uptime_ms(void) { return ms; }

static uint32_t cycles(void) { /* wraps, and is only good for short times */
    uint32_t t, v;
    do {
        t = ms;
        v = board_tick_left();
    } while (t != ms);
    return t * (CPU_HZ / 1000) + (CPU_HZ / 1000 - 1 - v);
}

#ifdef BOARD_HAS_LCD_MEMORY
static void draw(void *ctx, int x, int y, int w, int h, const uint16_t *pixels) {
    (void)ctx;
    lcd_draw(x, y, w, h, pixels);
}
#else
static uint16_t *frame; /* HEIGHT lines of WIDTH pixels */
static void draw(void *ctx, int x, int y, int w, int h, const uint16_t *pixels) {
    (void)ctx;
    for (; h > 0; h--, y++, pixels += w) memcpy(frame + y * WIDTH + x, pixels, (size_t)w * 2);
}
#endif
/* Self-test: draws nothing, but takes a checksum. */
static struct { uint32_t pixels, sum; } seen;
static void look(void *ctx, int x, int y, int w, int h, const uint16_t *pixels) {
    (void)ctx, (void)x, (void)y;
    for (int i = 0; i < w * h; i++) seen.sum = (seen.sum ^ pixels[i]) * 16777619u; /* FNV-1a */
    seen.pixels += (uint32_t)(w * h);
}

/* --- stack: fill it once, and see later how far it was used --- */
extern uint32_t _heap_end, _estack; /* limits of the main stack */
#define UNUSED 0x57AC57ACu
static __attribute__((noinline)) void stack_fill(void) {
    uint32_t *here = __builtin_frame_address(0);
    for (uint32_t *p = &_heap_end; p < here - 16; p++) *(volatile uint32_t *)p = UNUSED;
}
static uint32_t stack_peak(void) {
    const uint32_t *p = &_heap_end;
    while (*p == UNUSED) p++;
    return (uint32_t)(&_estack - p) * 4;
}

/* --- core services --- */
static uint32_t blocks; /* that modules have */
static void *mod_calloc(size_t n, size_t size) {
    void *p = calloc(n, size);
    blocks += p != NULL;
    return p;
}
static void mod_free(void *p) {
    blocks -= p != NULL;
    free(p);
}
static void log_msg(const char *m) { kprintf("module: %s\n", m); }
static void *mutex_create(void) { return (void *)1; }
static void mutex_noop(void *m) { (void)m; }
static int64_t unix_time(void) { return 0; }
static int entropy(void *buf, size_t len) {
#ifdef BOARD_HAS_TRNG
    return board_entropy(buf, len) ? 0 : -1;
#else
    memset(buf, 0x5A, len); /* TEST ONLY: predictable */
    return 0;
#endif
}
static const core_api_t api = {
    .size = sizeof api, .log = log_msg, .calloc = mod_calloc, .free = mod_free,
    .mutex_create = mutex_create, .mutex_destroy = mutex_noop,
    .mutex_lock = mutex_noop, .mutex_unlock = mutex_noop,
    .uptime_ms = uptime_ms, .unix_time = unix_time, .entropy = entropy,
    .find_module = module_find,
};

/* --- modules --- */
#define HAS_TOUCH(s) ((s)->size >= offsetof(screen_api_t, ask) + sizeof (s)->ask)
/* Presses everywhere, as far apart as a finger is wide, until both buttons have reacted. */
static uint32_t pressed;
static void note_press(void *ctx, int event) {
    (void)ctx;
    if (event == SCREEN_TAP_INSTALL || event == SCREEN_TAP_LATER) pressed |= 1u << event;
}
static bool buttons_work(const screen_api_t *s) {
    pressed = 0;
    s->listen(note_press, NULL);
    s->ask("Self-test");
    s->update();
    for (int y = 8; y < HEIGHT; y += 16)
        for (int x = 8; x < WIDTH; x += 16) {
            s->touch(x, y, 1);
            s->touch(x, y, 0);
        }
    return pressed == (1u << SCREEN_TAP_INSTALL | 1u << SCREEN_TAP_LATER);
}
static bool screen_works(const void *exports) {
    const screen_api_t *s = exports;
    memset(&seen, 0, sizeof seen);
    if (s->size < offsetof(screen_api_t, listen) || s->open(WIDTH, HEIGHT, look, NULL)) return false;
    for (unsigned i = 0; i < SCREEN_ROWS; i++) s->row(i, "module", (int)i % 3, i + 1);
    s->message(SCREEN_WARN, "Self-test", "Nobody sees this picture");
    s->progress(40);
    s->curve("curve");
    for (int i = 0; i < 40; i++) s->sample(i * i * 7 % 101);
    uint32_t took = 0;
    for (uint32_t begin = ms; seen.pixels < WIDTH * HEIGHT && ms - begin < 2000;) {
        uint32_t t = cycles();
        s->update();
        took = cycles() - t; /* of the call that draws */
    }
    kprintf("app: test picture: %u pixels, checksum %x, %u us\n", seen.pixels, seen.sum, took / (CPU_HZ / 1000000));
    bool whole = seen.pixels == WIDTH * HEIGHT, react = !HAS_TOUCH(s) || buttons_work(s);
    s->close();
    if (!react) kprintf("app: the buttons do not react\n");
    return react && whole;
}
static bool counter_works(const void *exports) { return ((const counter_api_t *)exports)->apply(COUNTER_ADD, 5) > 0; }
static bool mbedtls_works(const void *exports) {
    uint8_t h[32];
    return ((const mbedtls_api_t *)exports)->sha256("abc", 3, h) == 0 && h[0] == 0xba && h[31] == 0xad;
}
static const struct { uint32_t id; const char *name; bool (*works)(const void *exports); } modules[] = {
    {MODULE_ID_SCREEN, "Screen", screen_works},
    {MODULE_ID_MBEDTLS, "mbedTLS", mbedtls_works},
    {MODULE_ID_COUNTER, "Counter", counter_works},
};
#define MODULES (sizeof modules / sizeof modules[0])
static const screen_api_t *screen; /* open, or NULL */
static uint32_t blocks_before; /* it was opened */

/* What is on the screen, to fill in a new one */
static struct { screen_tone_t tone; const char *text, *detail; } shown = {
    SCREEN_INFO, "Ready for updates", "Send a package with tools/update.py"
};
static void show_rows(void) {
    uint32_t version = 0;
    for (uint32_t i = 0; screen && i < MODULES; i++) {
        bool runs = module_running_version(modules[i].id, &version);
        screen->row(i, modules[i].name, runs ? SCREEN_RUNNING : SCREEN_ABSENT, version);
    }
}
static void say(screen_tone_t tone, const char *text, const char *detail) {
    shown.tone = tone, shown.text = text, shown.detail = detail;
    if (!screen) return;
    screen->message(tone, text, detail);
    screen->progress(tone == SCREEN_BUSY ? 0 : 101);
}
/* --- touch: the user may decide when an update takes over --- */
static bool can_touch, ask_first, asking;
static int tap = -1; /* what was touched last */
static void note_tap(void *ctx, int event) {
    (void)ctx;
    tap = event;
}
static uint32_t next_draw;
static void draw_now(void) {
    if (!screen) return;
    uint32_t wait = screen->update();
    next_draw = ms + (wait < 1000 ? wait : 1000);
}

static void start(uint32_t i) {
    const module_entry_t *m = module_start(modules[i].id, &api);
    if (!m) return;
    if (!modules[i].works(m->exports)) board_reset(); /* counts as a failed start */
    module_confirm(modules[i].id);
    if (modules[i].id != MODULE_ID_SCREEN) return;
    const screen_api_t *s = m->exports;
    blocks_before = blocks;
    if (s->open(WIDTH, HEIGHT, draw, NULL)) return; /* no memory: works on without */
    screen = s;
    screen->curve("CPU load, %");
    if (!can_touch || !HAS_TOUCH(s)) return;
    s->listen(note_tap, NULL);
    s->ask_first(ask_first);
}
static void replace(uint32_t i) {
    uint32_t begin = ms;
    if (module_running_version(modules[i].id, &(uint32_t){0})) {
        if (screen && modules[i].id == MODULE_ID_SCREEN) {
            struct mallinfo before = mallinfo();
            screen->close();
            screen = NULL;
            kprintf("app: the old screen used %u bytes of heap and left %u blocks behind\n",
                    (uint32_t)(before.uordblks - mallinfo().uordblks), blocks - blocks_before);
        }
        if (!module_stop(modules[i].id)) board_reset();
    }
    start(i);
    kprintf("app: replaced without a restart, %u ms\n", ms - begin);
}

/* The last installed package, to tell after a crash what became of it. */
#define ATTEMPT_MAGIC 0xA77E3948u
static __attribute__((section(".noinit"))) struct { uint32_t magic, id, version; } attempt;

static uint32_t incoming; /* index in modules[] */
static bool is_used(uint32_t id) {
    for (incoming = 0; incoming < MODULES; incoming++)
        if (modules[incoming].id == id) return true;
    return false;
}
static void ready(void) {
    show_rows();
    draw_now();
    module_prepare();
    kprintf("app: stack used so far: %u bytes\n", stack_peak());
    kprintf("@ready\n");
}
/* A touched row: the module does some work, and the screen shows the result. */
static void use_module(uint32_t i) {
    static char text[48];
    if (i >= MODULES || !module_running_version(modules[i].id, &(uint32_t){0})) return;
    const void *exports = module_find(modules[i].id, 1);
    if (!exports) return;
    if (modules[i].id == MODULE_ID_COUNTER) {
        snprintf(text, sizeof text, "One more: %d", ((const counter_api_t *)exports)->apply(COUNTER_ADD, 1));
    } else if (modules[i].id == MODULE_ID_MBEDTLS) {
        uint8_t h[32];
        uint32_t t = cycles();
        ((const mbedtls_api_t *)exports)->sha256((const void *)SLOT_ADDR, 0x4000, h);
        t = (cycles() - t) / (CPU_HZ / 1000000);
        snprintf(text, sizeof text, "SHA-256 of 16 KB took %u us", (unsigned)t);
    } else {
        snprintf(text, sizeof text, "It draws this, with %u KB of heap", (unsigned)mallinfo().uordblks / 1024);
    }
    kprintf("app: %s: %s\n", modules[i].name, text);
    say(SCREEN_INFO, modules[i].name, text);
}
static void ask(void) {
    static char text[48];
    snprintf(text, sizeof text, "Update for %s", incoming < MODULES ? modules[incoming].name : "this device");
    kprintf("app: waiting for an answer on the screen\n");
    asking = true;
    say(SCREEN_BUSY, text, "");
    screen->progress(101);
    screen->ask(text);
}
static void answer(void) { asking = false; if (screen) screen->ask(NULL); }
static void install(void) {
    install_result_t r = module_stream_end();
    if (r == INSTALL_OK) {
        kprintf("@installed\n");
        attempt.magic = ATTEMPT_MAGIC;
        attempt.id = modules[incoming].id;
        replace(incoming);
        attempt.magic = 0;
        say(SCREEN_GOOD, "Update installed", "It runs already, without a restart.");
        ready();
    } else if (r == INSTALL_NONE) {
        kprintf("@refused not newer\n");
        say(SCREEN_WARN, "Update refused", "Not newer, or it failed before.");
    } else {
        kprintf(incoming == MODULES ? "@refused module not used here\n" : "@refused\n");
        say(SCREEN_WARN, "Update refused", "Damaged, not trusted, or no room.");
    }
}

#define ASK_MS 120000u /* then the answer is no */
/* A debugger can touch the screen as well (tools/board.py touch): 1 << 31 | x << 16 | y; 0 = released */
volatile uint32_t touch_test;
static void touch_poll(void) {
    static uint32_t last;
    static bool was_down;
    if (!can_touch || !screen || !HAS_TOUCH(screen) || ms - last < 15) return;
    last = ms;
    int x = 0, y = 0;
    bool down = false;
#ifdef BOARD_HAS_TOUCH
    down = touch_read(&x, &y);
#endif
    uint32_t test = touch_test;
    if (!down && test) down = true, x = test >> 16 & 0x7FFF, y = test & 0xFFFF;
    if (!down && !was_down) return;
    if (down && !was_down) kprintf("app: touched at %d, %d\n", x, y);
    was_down = down;
    screen->touch(x, y, down);
    next_draw = ms; /* a pressed button looks different */
}

int main(void) {
    static update_t update;
    uint32_t asked = 0;
    stack_fill();
    board_init();
    kprintf("\n--- boot ---\n");
    board_watchdog_start();
    board_tick_start(1000);
#if defined BOARD_HAS_LCD_MEMORY
    lcd_init();
#elif defined BOARD_HAS_LCD
    frame = lcd_init_rgb565();
    if (!frame) {
        kprintf("app: the external RAM does not work\n");
        board_exit(false);
    }
#else
    static uint16_t memory[WIDTH * HEIGHT];
    frame = memory;
#endif
#ifdef BOARD_HAS_TOUCH
    can_touch = touch_init();
    if (!can_touch) kprintf("app: the touch panel does not answer\n");
#endif
    registry_load(1);
    for (uint32_t i = 0; i < MODULES; i++) start(i);
    if (attempt.magic == ATTEMPT_MAGIC)
        say(SCREEN_WARN, "Update failed", "It crashed. The old version is back.");
    else say(shown.tone, shown.text, shown.detail);
    attempt.magic = 0;
    update_init_direct(&update, is_used);
    ready();

    uint32_t busy = 0, sampled = ms, percent = 101, last_byte = ms;
    for (;;) {
        board_watchdog_feed();
        uint32_t begin = cycles();
        bool worked = false;
        int c = asking ? -1 : board_getc(); /* the sender repeats itself meanwhile */
        if (c >= 0) {
            worked = true;
            last_byte = ms;
            switch (update_feed(&update, (uint8_t)c)) {
            case UPDATE_NONE:
                break;
            case UPDATE_COMPLETE:
                if (ask_first && screen && percent == 100) { /* otherwise it was refused already */
                    ask();
                    asked = ms;
                } else {
                    install();
                }
                percent = 101;
                break;
            case UPDATE_QUERY:
                for (uint32_t i = 0; i < MODULES; i++) {
                    uint32_t version;
                    if (module_running_version(modules[i].id, &version)) kprintf("@module %u %u %s\n", modules[i].id, version, module_contents(modules[i].id));
                }
                kprintf("@end\n");
            }
            if (update.total) {
                uint32_t now = (uint32_t)((uint64_t)update.received * 100 / update.total);
                if (now < percent) say(SCREEN_BUSY, "Receiving an update", "This screen keeps working.");
                if (now != percent && screen) screen->progress(now);
                percent = now;
            }
        }
        if (update.total && percent <= 100 && ms - last_byte > 4000) {
            percent = 101; /* the sender may still go on where it stopped */
            kprintf("app: the transfer stopped\n");
            say(SCREEN_WARN, "Update interrupted", "Nothing has changed. Send it again.");
        }
        touch_poll();
#ifdef BOARD_HAS_LCD_MEMORY
        lcd_service();
#endif
        if (asking && (tap == SCREEN_TAP_INSTALL || tap == SCREEN_TAP_LATER || ms - asked > ASK_MS)) {
            answer();
            if (tap == SCREEN_TAP_INSTALL) {
                install();
            } else {
                kprintf("@refused not now\n");
                say(SCREEN_INFO, "Update not installed", "Nothing has changed. Send it again.");
            }
            last_byte = ms;
        } else if (tap == SCREEN_TAP_ASK_FIRST) {
            ask_first = !ask_first;
            kprintf("app: ask first: %s\n", ask_first ? "on" : "off");
            if (screen) screen->ask_first(ask_first);
        } else if (tap >= SCREEN_TAP_ROW && !asking && !update.total) {
            use_module((uint32_t)tap - SCREEN_TAP_ROW);
        }
        if (tap >= 0) next_draw = ms;
        tap = -1;
        if ((int32_t)(ms - next_draw) >= 0) {
            worked = true;
            draw_now();
        }
        if (worked) busy += cycles() - begin;
        if (ms - sampled >= 200) {
            uint32_t load = busy / (CPU_HZ / 1000) * 100 / (ms - sampled);
            if (screen) screen->sample((int)(load < 100 ? load : 100));
            sampled = ms;
            busy = 0;
        }
    }
}
