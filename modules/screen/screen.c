/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* LVGL as a module, with the design of the screen. DESIGN 1 and 2 look different, so that an
 * update can be seen. */
#include <stdbool.h>
#include <string.h>
#include "lvgl/lvgl.h"
#include "firmoire_abi.h"
#include "screen_module.h"

#ifndef DESIGN
#define DESIGN 1
#endif
#if DESIGN == 1
enum { BACK = 0x10141C, CARD = 0x222C3C, TEXT = 0xF0F3F8, DIM = 0x98A2B4, LINE = 0x5A9BFF };
#else
enum { BACK = 0xE9EDF3, CARD = 0xFFFFFF, TEXT = 0x1B2430, DIM = 0x5D6878, LINE = 0x7A3FF2 };
#endif
enum { GREEN = 0x2FA84F, AMBER = 0xD98E1F, RED = 0xE0503F, BLUE = 0x3D7FEA };
#define LINES 24 /* of the display are drawn at a time */

static const core_api_t *core;
static screen_draw_fn draw;
static void *draw_ctx, *buffer;
static struct { lv_obj_t *dot, *name, *version; } rows[SCREEN_ROWS];
static lv_obj_t *stripe, *text, *detail, *bar, *title, *chart;
static lv_chart_series_t *curve;
static int size_x;
static screen_event_fn listener;
static void *listener_ctx;
static struct { int x, y, down; } finger;
static lv_obj_t *question, *knob, *track; /* only with touch */
static lv_indev_t *pointer;

/* --- memory: the core has no realloc, so each block starts with its size --- */
#define BLOCK_HEAD 8u
void lv_mem_init(void) {}
void lv_mem_deinit(void) {}
lv_mem_pool_t lv_mem_add_pool(void *mem, size_t bytes) { (void)mem; (void)bytes; return NULL; }
void lv_mem_remove_pool(lv_mem_pool_t pool) { (void)pool; }
void lv_mem_monitor_core(lv_mem_monitor_t *m) { (void)m; }
lv_result_t lv_mem_test_core(void) { return LV_RESULT_OK; }
void *lv_malloc_core(size_t size) {
    if (size > SIZE_MAX - BLOCK_HEAD) return NULL;
    uint32_t *p = core->calloc(1, size + BLOCK_HEAD);
    if (!p) return NULL;
    *p = size;
    return p + BLOCK_HEAD / 4;
}
void lv_free_core(void *p) { if (p) core->free((uint32_t *)p - BLOCK_HEAD / 4); }
void *lv_realloc_core(void *p, size_t size) {
    void *q = lv_malloc_core(size);
    if (q && p) {
        size_t old = ((uint32_t *)p)[-(int)(BLOCK_HEAD / 4)];
        memcpy(q, p, old < size ? old : size);
        lv_free_core(p);
    }
    return q;
}

/* --- design --- */
static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color, int radius) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    return o;
}
static lv_obj_t *label(lv_obj_t *parent, int x, int y, uint32_t color, const lv_font_t *font, const char *s) {
    lv_obj_t *o = lv_label_create(parent);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_style_text_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(o, font, 0);
    lv_label_set_text(o, s);
    return o;
}
/* One line; dots at the end if it is too long */
static lv_obj_t *line_label(lv_obj_t *parent, int x, int y, int w, uint32_t color) {
    lv_obj_t *o = label(parent, x, y, color, &lv_font_montserrat_14, "");
    lv_obj_set_size(o, w, lv_font_get_line_height(&lv_font_montserrat_14));
    lv_label_set_long_mode(o, LV_LABEL_LONG_MODE_DOTS);
    return o;
}
static void build(int width, int height) {
    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, lv_color_hex(BACK), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    label(screen, 16, 12, TEXT, &lv_font_montserrat_24, "Modules");

    const int gap = 12, half = (width - 3 * gap) / 2, top = 52, low = 68, high = height - top - low - 2 * gap;
#if DESIGN == 1
    const int left = gap, right = 2 * gap + half;
#else /* the other way round */
    const int left = 2 * gap + half, right = gap;
#endif
    lv_obj_t *card = box(screen, left, top, half, high, CARD, 10);
    for (int i = 0; i < (int)SCREEN_ROWS; i++) {
        int y = 8 + i * (high - 12) / (int)SCREEN_ROWS;
        bool narrow = half < 180;
        int from = narrow ? 30 : 36, at = narrow ? half - 28 : half - 56;
        rows[i].dot = box(card, narrow ? 12 : 14, y + 4, 10, 10, DIM, LV_RADIUS_CIRCLE);
        rows[i].name = line_label(card, from, y, at - from - 4, TEXT);
        rows[i].version = label(card, at, y, DIM, &lv_font_montserrat_14, "");
        lv_obj_set_hidden(rows[i].dot, true);
    }
    card = box(screen, right, top, half, high, CARD, 10);
    chart = lv_chart_create(card);
    title = label(card, 12, 8, DIM, &lv_font_montserrat_14, "");
    lv_obj_set_pos(chart, 10, 30);
    lv_obj_set_size(chart, half - 20, high - 40);
    lv_chart_set_type(chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(chart, 40);
    lv_chart_set_axis_range(chart, LV_CHART_AXIS_PRIMARY_Y, 0, 100);
    lv_obj_set_style_line_color(chart, lv_color_hex(DIM), LV_PART_MAIN);
    lv_obj_set_style_line_opa(chart, LV_OPA_30, LV_PART_MAIN);
    lv_obj_set_style_line_width(chart, 1, LV_PART_MAIN);
    lv_obj_set_style_line_width(chart, 3, LV_PART_ITEMS);
    curve = lv_chart_add_series(chart, lv_color_hex(LINE), LV_CHART_AXIS_PRIMARY_Y);

    card = box(screen, gap, height - low - gap, width - 2 * gap, low, CARD, 10);
    stripe = box(card, 0, 0, 6, low, BLUE, 3);
    text = line_label(card, 20, 10, width - 2 * gap - 30, TEXT);
    detail = line_label(card, 20, 34, width - 2 * gap - 30, DIM);
    bar = lv_bar_create(card);
    lv_obj_set_pos(bar, 20, low - 12);
    lv_obj_set_size(bar, width - 2 * gap - 40, 6);
    for (int part = 0; part < 2; part++) {
        lv_style_selector_t selector = part ? LV_PART_INDICATOR : LV_PART_MAIN;
        lv_obj_set_style_bg_color(bar, lv_color_hex(part ? LINE : DIM), selector);
        lv_obj_set_style_bg_opa(bar, part ? LV_OPA_COVER : LV_OPA_30, selector);
        lv_obj_set_style_radius(bar, 3, selector);
    }
    lv_obj_set_hidden(bar, true);
}

/* --- touch --- */
#ifndef DEAF
static void clicked(lv_event_t *e) {
    if (listener) listener(listener_ctx, (int)(intptr_t)lv_event_get_user_data(e));
}
#endif
static lv_obj_t *button(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color, int event) {
    lv_obj_t *o = box(parent, x, y, w, h, color, 6);
    lv_obj_set_style_bg_opa(o, LV_OPA_60, LV_STATE_PRESSED);
    lv_obj_set_ext_click_area(o, 4);
#ifdef DEAF
    (void)event;
#else
    lv_obj_add_event_cb(o, clicked, LV_EVENT_CLICKED, (void *)(intptr_t)event);
#endif
    return o;
}
static void read_finger(lv_indev_t *indev, lv_indev_data_t *data) {
    (void)indev;
    data->point.x = finger.x;
    data->point.y = finger.y;
    data->state = finger.down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}
static void ask_first(int on) {
    if (!track) return;
    lv_obj_set_style_bg_color(track, lv_color_hex(on ? LINE : DIM), 0);
    lv_obj_set_x(knob, on ? 23 : 3);
}
static void ask(const char *s) {
    if (!question) return;
    lv_obj_set_hidden(question, !s);
    lv_obj_set_hidden(detail, s != NULL);
    if (s) lv_label_set_text(text, s);
    lv_obj_update_layout(question); /* can be touched before it is drawn */
}
static void listen(screen_event_fn fn, void *ctx) {
    if (!chart || pointer || !fn) return;
    listener = fn;
    listener_ctx = ctx;
    if (!(pointer = lv_indev_create())) return;
    lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(pointer, read_finger);
    lv_indev_set_mode(pointer, LV_INDEV_MODE_EVENT); /* read in touch() */

    lv_obj_t *screen = lv_screen_active();
    track = button(screen, size_x - 58, 14, 46, 26, DIM, SCREEN_TAP_ASK_FIRST);
    lv_obj_set_style_radius(track, 13, 0);
    lv_obj_set_ext_click_area(track, 12);
    knob = box(track, 3, 3, 20, 20, 0xFFFFFF, LV_RADIUS_CIRCLE);
    lv_obj_set_clickable(knob, false);
    lv_obj_t *o = label(screen, 0, 0, DIM, &lv_font_montserrat_14, "Ask first");
    lv_obj_align_to(o, track, LV_ALIGN_OUT_LEFT_MID, -10, 0);

    lv_obj_t *card = lv_obj_get_parent(rows[0].name);
    int w = lv_obj_get_style_width(card, 0), h = (lv_obj_get_style_height(card, 0) - 12) / (int)SCREEN_ROWS;
    for (int i = 0; i < (int)SCREEN_ROWS; i++) {
        o = button(card, 4, 4 + i * h, w - 8, h, TEXT, SCREEN_TAP_ROW + i);
        lv_obj_set_ext_click_area(o, 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_20, LV_STATE_PRESSED);
    }
    card = lv_obj_get_parent(text);
    w = (size_x - 24 - 40) / 2;
    question = box(card, 16, 30, 2 * w + 16, 36, CARD, 0);
    for (int i = 0; i < 2; i++) {
        o = button(question, 4 + i * (w + 8), 1, w, 32, i ? DIM : GREEN, i ? SCREEN_TAP_LATER : SCREEN_TAP_INSTALL);
        lv_obj_center(label(o, 0, 0, 0xFFFFFF, &lv_font_montserrat_14, i ? "Not now" : "Install"));
    }
    ask(NULL);
}
static void touch(int x, int y, int down) {
    if (!pointer) return;
    if (down) finger.x = x, finger.y = y; /* a finger leaves where it was last */
    finger.down = down;
    lv_indev_read(pointer);
}

/* --- API --- */
static void flush(lv_display_t *display, const lv_area_t *a, uint8_t *pixels) {
    draw(draw_ctx, a->x1, a->y1, lv_area_get_width(a), lv_area_get_height(a), (const uint16_t *)pixels);
    lv_display_flush_ready(display);
}
static void close(void) {
    if (lv_is_initialized()) lv_deinit();
    core->free(buffer);
    buffer = NULL;
    chart = NULL;
    question = knob = track = NULL;
    pointer = NULL;
    listener = NULL;
}
static int open(int width, int height, screen_draw_fn fn, void *ctx) {
    if (chart || width < 320 || height < 200 || !fn) return -1;
    uint32_t size = (uint32_t)width * 2 * LINES;
    if (!(buffer = core->calloc(1, size))) return -1;
    draw = fn;
    draw_ctx = ctx;
    size_x = width;
    finger.down = 0;
    lv_init();
    lv_tick_set_cb(core->uptime_ms);
    lv_display_t *display = lv_display_create(width, height);
    if (!display) {
        close();
        return -1;
    }
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
    lv_display_set_flush_cb(display, flush);
    lv_display_set_buffers(display, buffer, NULL, size, LV_DISPLAY_RENDER_MODE_PARTIAL);
    build(width, height);
    return 0;
}
static uint32_t update(void) {
    if (!chart) return UINT32_MAX;
#ifdef CRASH_WHILE_DRAWING
    if (core->uptime_ms() > 0) __builtin_trap(); /* a wild write is not an error on every chip */
#endif
    return lv_timer_handler();
}
static void row(unsigned i, const char *name, int state, uint32_t version) {
    if (!chart || i >= SCREEN_ROWS) return;
    static const uint32_t colors[] = { DIM, AMBER, GREEN };
    lv_obj_set_hidden(rows[i].dot, false);
    lv_obj_set_style_bg_color(rows[i].dot, lv_color_hex(colors[state <= SCREEN_RUNNING ? state : 0]), 0);
    lv_label_set_text(rows[i].name, name);
    if (state == SCREEN_RUNNING) lv_label_set_text_fmt(rows[i].version, "v%u", (unsigned)version);
    else lv_label_set_text(rows[i].version, state == SCREEN_STARTING ? "..." : "-");
}
static void message(screen_tone_t tone, const char *t, const char *d) {
    if (!chart) return;
    static const uint32_t colors[] = { BLUE, AMBER, GREEN, RED };
    lv_obj_set_style_bg_color(stripe, lv_color_hex(colors[tone <= SCREEN_WARN ? tone : SCREEN_INFO]), 0);
    lv_label_set_text(text, t);
    lv_label_set_text(detail, d);
}
static void progress(unsigned percent) {
    if (!chart) return;
    lv_obj_set_hidden(bar, percent > 100);
    if (percent <= 100) lv_bar_set_value(bar, (int)percent, LV_ANIM_OFF);
}
static void curve_name(const char *name) {
    if (chart) lv_label_set_text(title, name);
}
static void sample(int value) {
    if (chart) lv_chart_set_next_value(chart, curve, value);
}

static int init(const core_api_t *api) {
    core = api;
    return 0;
}
static const screen_api_t exports = { sizeof exports, open, close, update, row, message, progress, curve_name, sample,
                                      listen, touch, ask_first, ask };
#define TEXT_OF(x)  #x
#define VERSION(a, b, c) TEXT_OF(a) "." TEXT_OF(b) "." TEXT_OF(c)
MODULE_CONTAINS("LVGL " VERSION(LVGL_VERSION_MAJOR, LVGL_VERSION_MINOR, LVGL_VERSION_PATCH))
const module_entry_t module_entry = { init, close, &exports };
