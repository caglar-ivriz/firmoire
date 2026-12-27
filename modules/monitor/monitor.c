/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* A task that takes temperatures from a queue and shows them, as a number and as a curve. */
#include <stddef.h>
#include "firmoire_abi.h"
#include "task_module.h"
#include "samples_queue.h"
#include "font8x8_basic.h"

#define RGB(r, g, b) (uint16_t)((r) >> 3 << 11 | (g) >> 2 << 5 | (b) >> 3)
#ifndef LIGHT
enum { BACK = RGB(16, 20, 28), TEXT = RGB(240, 243, 248), DIM = RGB(90, 100, 120), LINE = RGB(90, 155, 255) };
#else
enum { BACK = RGB(233, 237, 243), TEXT = RGB(27, 36, 48), DIM = RGB(160, 170, 185), LINE = RGB(122, 63, 242) };
#endif
#define POINTS 60
#define TOP 110 /* of the curve */

static const core_api_t *core;
static const task_services_t *os;
static int width, height;
static uint16_t pixels[8 * 8 * 5 * 5]; /* one letter at the largest scale */
static int32_t history[POINTS];
static uint32_t have;

static void fill(int x, int y, int w, int h, uint16_t color) {
    const int most = (int)(sizeof pixels / sizeof pixels[0]);
    for (int i = 0; i < most && i < w * h; i++) pixels[i] = color;
    while (h > 0) { /* as many lines at a time as fit */
        int part = w > most ? most : w, lines = w > most ? 1 : most / w;
        if (lines > h) lines = h;
        for (int at = 0; at < w; at += part) os->draw(x + at, y, w - at < part ? w - at : part, lines, pixels);
        y += lines;
        h -= lines;
    }
}
static void text(int x, int y, int scale, uint16_t color, const char *s) {
    int size = 8 * scale;
    for (; *s && x + size <= width; s++, x += size) {
        for (int i = 0; i < size * size; i++) {
            int row = i / size / scale, column = i % size / scale;
            pixels[i] = font8x8_basic[*s & 127][row] >> column & 1 ? color : BACK;
        }
        os->draw(x, y, size, size, pixels);
    }
}
static char *number(char *s, uint32_t v) {
    char digits[10];
    int n = 0;
    do digits[n++] = (char)('0' + v % 10); while (v /= 10);
    while (n) *s++ = digits[--n];
    return s;
}
static char *words(char *s, const char *w) {
    while (*w) *s++ = *w++;
    *s = 0;
    return s;
}
static char *celsius(char *s, int32_t milli) {
    uint32_t tenths = (uint32_t)(milli < 0 ? -milli : milli) / 100;
    if (milli < 0) *s++ = '-';
    s = number(s, tenths / 10);
    *s++ = '.';
    s = number(s, tenths % 10);
    return words(s, " C");
}
static void curve(void) {
    int32_t low = history[0], high = history[0];
    for (uint32_t i = 1; i < have; i++) {
        if (history[i] < low) low = history[i];
        if (history[i] > high) high = history[i];
    }
    if (high - low < 2000) high = (high + low) / 2 + 1000, low = high - 2000; /* do not magnify noise */
    int step = (width - 32) / POINTS, tall = height - TOP - 16, before = 0;
    for (uint32_t i = 0; i < have; i++) {
        int x = 16 + (int)i * step, y = (int)((high - history[i]) * (tall - 3) / (high - low));
        int from = i && before < y ? before : y, to = i && before > y ? before : y;
        fill(x, TOP, step, from, BACK);
        fill(x, TOP + from, step, to - from + 3, LINE);
        fill(x, TOP + to + 3, step, tall - to - 3, BACK);
        before = y;
    }
}
static void show(const sample_t *s) {
    char line[24], *end = celsius(line, s->milli_celsius);
    while (end < line + 7) *end++ = ' '; /* over a longer number */
    *end = 0;
    text(16, 48, 5, TEXT, line);
    curve();
}
static void run(const task_services_t *services) {
    os = services;
    void *q = os->queue_open(QUEUE_SAMPLES, sizeof(sample_t), QUEUE_SAMPLES_LENGTH);
    if (!q) {
        core->log("no queue");
        return;
    }
    bool screen = os->display(&width, &height);
    if (screen) {
        fill(0, 0, width, height, BACK);
        text(16, 16, 2, DIM, "Chip temperature");
    }
    char line[64];
    sample_t s, last = {0};
    uint32_t lost = 0, logged = core->uptime_ms();
    while (os->sleep(0)) {
        if (!os->queue_receive(q, &s, 1000)) continue; /* nobody sends, or the task shall end */
        if (!last.number) {
            words(number(words(line, "first sample: "), s.number), "");
            core->log(line);
        } else if (s.number != last.number + 1) {
            lost++;
        }
        last = s;
        if (have == POINTS) for (uint32_t i = 1; i < POINTS; i++) history[i - 1] = history[i];
        else have++;
        history[have - 1] = s.milli_celsius;
        if (screen) show(&s);
        if (core->uptime_ms() - logged < 3000) continue;
        logged = core->uptime_ms();
        words(number(words(celsius(line, s.milli_celsius), ", gaps: "), lost), "");
        core->log(line);
    }
    words(number(words(line, "last sample: "), last.number), "");
    core->log(line);
    os->queue_close(q);
}
static int init(const core_api_t *api) {
    core = api;
    return 0;
}
static void deinit(void) {}
static const task_module_t exports = {
    .size = sizeof exports, .services = offsetof(task_services_t, ethernet), .name = "monitor", .stack = 1536, .priority = 2,
    .busy_ms = 2000, .run = run,
};
const module_entry_t module_entry = { init, deinit, &exports };
