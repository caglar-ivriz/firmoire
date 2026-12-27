/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* For modules with constructors of global objects (C++). Call this first in init().
 * tools/pack.py refuses modules that have constructors but do not call it. */
#ifndef FIRMOIRE_CONSTRUCTORS_H
#define FIRMOIRE_CONSTRUCTORS_H
typedef void (*module_constructor_t)(void);
#ifdef __cplusplus
extern "C" {
#endif
extern const module_constructor_t module_constructors[], module_constructors_end[]; /* module.ld */
#ifdef __cplusplus
}
#endif
__attribute__((noinline, unused)) static void module_run_constructors(void) {
    for (const module_constructor_t *c = module_constructors; c < module_constructors_end; c++) (*c)();
}
#endif
