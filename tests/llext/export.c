/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* What Zephyr's EXPORT_SYMBOL(module_entry) makes, without its headers */
#include "firmoire_abi.h"
extern const module_entry_t module_entry;
static const struct { const char *name; const void *address; } exported __attribute__((section(".exported_sym"), used)) = {
    "module_entry", &module_entry
};
