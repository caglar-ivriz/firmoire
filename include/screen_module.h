/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* API of the screen module: LVGL together with the design of the screen. The firmware only
 * says what to show. Calls must not overlap. */
#ifndef SCREEN_MODULE_H
#define SCREEN_MODULE_H
#include <stdint.h>

#define MODULE_ID_SCREEN 5u
#define SCREEN_ROWS 4u /* rows for modules */

enum { SCREEN_ABSENT, SCREEN_STARTING, SCREEN_RUNNING };              /* states of a row */
typedef enum { SCREEN_INFO, SCREEN_BUSY, SCREEN_GOOD, SCREEN_WARN } screen_tone_t;

/* Copies a rectangle of RGB565 pixels, without gaps between the lines, to the display. */
typedef void (*screen_draw_fn)(void *ctx, int x, int y, int w, int h, const uint16_t *pixels);

/* What the user did. Rows: SCREEN_TAP_ROW + index */
enum { SCREEN_TAP_INSTALL, SCREEN_TAP_LATER, SCREEN_TAP_ASK_FIRST, SCREEN_TAP_ROW = 16 };
typedef void (*screen_event_fn)(void *ctx, int event);

typedef struct {
    uint32_t size;
    int (*open)(int width, int height, screen_draw_fn draw, void *ctx); /* 0 = success */
    void (*close)(void);        /* frees everything; also without a successful open() */
    /* Draws what has changed. Call it again after the returned number of ms, or earlier. */
    uint32_t (*update)(void);
    void (*row)(unsigned index, const char *name, int state, uint32_t version);
    void (*message)(screen_tone_t tone, const char *text, const char *detail);
    void (*progress)(unsigned percent); /* above 100: hides it */
    void (*curve)(const char *name);
    void (*sample)(int value);  /* next point of the curve, 0 to 100 */
    /* Touch. Added later: use it only if size covers it. Without listen() the screen shows nothing to touch. */
    void (*listen)(screen_event_fn fn, void *ctx); /* fn is called inside touch(): it may only take a note */
    void (*touch)(int x, int y, int down);         /* for every change, and regularly while down */
    void (*ask_first)(int on);                     /* sets the switch, which does not change by itself */
    void (*ask)(const char *question);             /* shows the buttons "Install" and "Not now"; NULL hides them */
} screen_api_t;
#endif
