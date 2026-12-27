#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""tools/plan.py must place modules as the loader does. plan_test.py LOADER-PLACE.elf PACKAGE..."""
import pathlib, subprocess, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import plan

out = subprocess.run([sys.executable, ROOT / "tools/run_qemu.py", sys.argv[1]], capture_output=True, text=True).stdout
count = refused = 0
for line in out.splitlines():
    if not line.startswith("place "):
        continue
    module, n, first, *slots = line.split()[1:]
    module, n, first = int(module), int(n), int(first)
    table = [tuple(map(int, s.split(":"))) for s in slots]
    versions = {}  # all are confirmed: the newest is current, the next one the backup
    for m, v, _ in table:
        versions.setdefault(m, set()).add(v)
    kind = {(m, v): ("current", "backup", "old")[min(i, 2)] for m, vs in versions.items() if m
            for i, v in enumerate(sorted(vs, reverse=True))}
    use = [(m, kind[m, v]) if m else None for m, v, _ in table]
    largest = max([size for m, v, size in table if m and kind[m, v] == "current"] + [n])
    mine = plan.place(use, module, n, largest)
    if first != (-1 if mine is None else mine):
        sys.exit(f"FAIL: the loader chose {first}, plan.py {mine}: {line}")
    count, refused = count + 1, refused + (mine is None)
if count < 1000 or not 50 < refused < count - 500:
    sys.exit(f"FAIL: {count} tables, {refused} without room")


def run(*args):
    r = subprocess.run([sys.executable, ROOT / "tools/plan.py", *args], capture_output=True, text=True)
    return r.returncode, r.stdout


screen, mbedtls, counter = sys.argv[2:]
for expect, *args in ((0, "--slots", "13"), (1, "--slots", "7"), (0, "--slot-size", "256K", "--slots", "4"),
                      (1, "--slot-size", "256K", "--slots", "3"), (1, "--ram", "512"), (0, "--ram", "32K")):
    code, text = run(*args, screen, mbedtls, counter)
    if code != expect or "module 5 v1 (LVGL 9.6.1): " not in text:
        sys.exit(f"FAIL: plan.py {args}: exit {code}\n{text}")
print(f"plan.py agrees with the loader on {count} slot tables, {refused} of them without room\nPASS")
