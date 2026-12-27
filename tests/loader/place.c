/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Prints random slot tables and where the loader puts a new version, for tests/plan_test.py. */
#include "harness.h"
int main(void) {
    board_init();
    for (int round = 0; round < 1500; round++) {
        wipe();
        registry_load(1);
        for (uint32_t i = 0, v = 1; i < SLOT_COUNT; v++) {
            uint32_t n = rnd() % 3 ? 1 : 1 + rnd() % 4;
            if (rnd() % 3 == 0) { i++; continue; }
            if (i + n > SLOT_COUNT) break;
            mk(1 + rnd() % 4, v, 64, 0);
            for (uint32_t k = 0; k < 40; k++) W(slot_addr(i) + 4 * k) = pkbuf[k];
            for (uint32_t k = 1; k < n; k++) reg.slot[i + k].state = SLOT_MORE;
            reg.slot[i] = (slot_t){.state = SLOT_GOOD, .slots = (uint8_t)n, .module_id = pkbuf[2], .version = v};
            i += n;
        }
        use_t use[SLOT_COUNT];
        classify(use);
        uint32_t id = 1 + rnd() % 5, n = 1 + rnd() % 4;
        P("place %u %u %d", id, n, pick_run(use, id, n));
        for (uint32_t i = 0; i < SLOT_COUNT; i++) {
            const slot_t *s = &reg.slot[head(i)];
            if (s->state == SLOT_EMPTY) P(" 0:0:0");
            else P(" %u:%u:%u", s->module_id, s->version, s->slots);
        }
        P("\n");
    }
    board_exit(true);
}
