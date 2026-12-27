/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* What the user sees. Does nothing on boards without a screen. */
#ifndef UI_H
#define UI_H
#include <stdint.h>
typedef enum { UI_INFO, UI_BUSY, UI_GOOD, UI_WARN } ui_tone_t;
void ui_init(void);
void ui_module(unsigned index, const char *name, const char *contents, uint32_t version, const char *state); /* version 0: none */
void ui_network(const char *text);                              /* 56 characters */
void ui_message(ui_tone_t tone, const char *text, const char *detail); /* 28 and 56 characters */
void ui_progress(unsigned percent);
#endif
