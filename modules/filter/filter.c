/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* The same source, built for every Cortex-M3 and up, or for the FPU. Pointers and integers in
 * the API: with -mfloat-abi=softfp, float arguments would work as well. */
#include "firmoire_abi.h"
#include "filter_module.h"

#ifdef USES_FPU
extern const module_need_t module_needs[];
const module_need_t module_needs[] = {{FIRMOIRE_CPU_FPU, 1}, {0, 0}};
#endif

/* Butterworth, 4th order, cutoff at 1/10 of the sample rate */
static const struct { float b0, b1, b2, a1, a2; } stages[] = {
    {0.0619f, 0.1238f, 0.0619f, -1.0486f, 0.2961f},
    {0.0779f, 0.1559f, 0.0779f, -1.3209f, 0.6327f},
};
static void low_pass(const float *in, float *out, uint32_t count) {
    float z[2][2] = {{0}};
    for (uint32_t i = 0; i < count; i++) {
        float x = in[i];
        for (int s = 0; s < 2; s++) {
            float y = stages[s].b0 * x + z[s][0];
            z[s][0] = stages[s].b1 * x - stages[s].a1 * y + z[s][1];
            z[s][1] = stages[s].b2 * x - stages[s].a2 * y;
            x = y;
        }
        out[i] = x;
    }
}
static const char *kind(void) {
#ifdef USES_FPU
    return "FPU";
#else
    return "software";
#endif
}
static int init(const core_api_t *core) { (void)core; return 0; }
static void deinit(void) {}
static const filter_api_t exports = { sizeof exports, kind, low_pass };
const module_entry_t module_entry = { init, deinit, &exports };
