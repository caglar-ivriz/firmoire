#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""What firmware/tasks starts after a reset: confirmed tasks all at once, and if one of them crashes then, only that one goes back to its
older version. restart.py ELF (in QEMU), or --board."""
import argparse, re, sys, time
from device import Tested, qemu, update

ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument("elf", nargs="?")
ap.add_argument("--board", action="store_true")
ap.add_argument("--slots", type=int, default=16, help="how many the device has: 3, 6 or more")
ap.add_argument("--machine", default="mps2-an385")
a = ap.parse_args()
if bool(a.elf) == a.board:
    ap.error("choose a firmware for QEMU or --board")
log, failed = [], 0


def check(good, what):
    global failed
    print(("ok    " if good else "FAIL  ") + what, flush=True)
    if not good:
        failed += 1
        print("\n".join("  | " + s for s in log[-40:]))


def restart():
    """Seconds until everything runs, and what does then."""
    log.clear()
    dev.reset()
    if not dev.wait("--- boot ---", 10):
        return 99, {}
    begin = time.time()
    return (time.time() - begin if dev.wait("@ready", 30) else 99), dev.status()


begin = time.time()
dev = Tested(a.elf, log.append, a.machine)
try:
    check(dev.status() == {}, "no modules at first")
    # rogue v24 crashes at its start in the first 3 seconds after a reset, so not when it is installed
    names = ["counter-v1", "mbedtls", "blink-v1", "rogue-v21", "digest", "tally-v1"]
    if a.slots <= 6:
        names = [n for n in names if n not in ("mbedtls", "digest")]
    if a.slots <= 3:
        names = ["blink-v1", "rogue-v21"]
    for name in names:
        result, running = dev.update((qemu.packages(a.machine) / f"{name}.emod").read_bytes())
        check(result == "installed", f"{name}: {result}")
    good = running
    check(len(good) == len(names), f"running: {good}")
    took, running = restart()
    check(running == good, "after a reset all of them run")
    check(took < 3, f"at once: {took:.1f} s")
    for _ in range(8):  # 4 s on the device's own clock, which may be slow in QEMU
        dev.wait("rogue: still here", 5)
    result, running = dev.update((qemu.packages(a.machine) / "rogue-v24.emod").read_bytes())
    check((result, running) == ("installed", good | {104: 24}), f"rogue-v24: {result}")
    if a.slots <= 3:
        del good[104]  # its older version had to go, so that there is a free slot for the next update
    for i in range(3):
        _, running = restart()
        crashes = sum("in module 104 v24" in s for s in log)
        check(running == good, f"reset {i + 1}: it crashed {crashes} times, {'the older version runs' if 104 in good else 'it is left out'}, and all others run")
        check(crashes == (0 if i else 2), "twice after the first reset, then never again")
        check(not [s for s in log if re.search(r"module (?!104 )\d+ v\d+.*(marked bad|left out)|no usable version of module (?!104$)", s)], "nobody else is blamed")
    # Two resets in quick succession: nothing is lost
    dev.reset()
    time.sleep(0.7)
    took, running = restart()
    check(running == good, f"interrupted start: all of them run after {took:.1f} s")
    took, running = restart()
    check(running == good and took < 3, f"and the next time at once again: {took:.1f} s")
except update.UpdateError as e:
    check(False, str(e))
finally:
    dev.close()
print(f"restart: {failed} failed\n{'FAIL' if failed else 'PASS'}")
sys.exit(bool(failed))
