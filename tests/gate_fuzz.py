#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""Random calls into tasks-protected on FreeRTOS, by a task that is made for it (rogue v28). Another task must go on undisturbed, the firmware
must answer, never restart, and lose no memory. gate_fuzz.py [--minutes M] ELF (in QEMU), or --board."""
import argparse, collections, pathlib, re, subprocess, sys, tempfile, time
from device import ROOT, Tested, qemu, update

ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument("elf", nargs="?")
ap.add_argument("--board", action="store_true")
ap.add_argument("--minutes", type=float, default=0.8)
ap.add_argument("--machine", default="mps2-an385")
a = ap.parse_args()
if bool(a.elf) == a.board:
    ap.error("choose a firmware for QEMU or --board")
PACKAGES = qemu.packages(a.machine)
log, calls, ends, version = [], 0, collections.Counter(), 0


def fail(what):
    print(f"FAIL: {what}\n" + "\n".join("  | " + s for s in log[-50:]))
    dev.close()
    sys.exit(1)


def memory():
    """Bytes free while only primes runs."""
    log.clear()
    dev.remove(101)
    dev.update((PACKAGES / "primes.emod").read_bytes())
    return [int(m[1]) for s in log if (m := re.search(r"heap free: (\d+)", s))][-1:]


dev = Tested(a.elf, log.append, a.machine)
tmp = tempfile.TemporaryDirectory()
try:
    if a.elf and dev.wait("@ready", 30) is None:
        fail("does not start")
    free = memory()
    begin = time.time()
    while time.time() - begin < 60 * a.minutes:
        version += 1
        out = pathlib.Path(tmp.name, "p.emod")
        subprocess.run([sys.executable, ROOT / "tools/pack.py", PACKAGES / "rogue-v28.elf", out, "--id", "104", "--version", str(version),
                        "--key", ROOT / "keys/test_private.pem"], check=True, stdout=subprocess.DEVNULL)
        log.clear()
        result, _ = dev.update(out.read_bytes())
        if result != "installed":
            fail(result)
        until = time.time() + 4
        while time.time() < until:  # as long as it lives
            dev.line(0.2)
            if any("left out" in s or "no usable" in s for s in log):
                break
        if not dev.remove(104):
            fail("cannot be removed")
        if (running := dev.status()) != {101: 1}:
            fail(f"running: {running}")
        mark = len(log)
        dev.wait("primes: .*", 10)
        if not any(s.startswith("primes: ") for s in log[mark:]):
            fail("the other task does not work any more")
        if bad := [s for s in log if "--- boot" in s or "assert" in s or s.startswith("core:")]:
            fail(bad[0])
        calls += 500 * sum(s == "rogue: 500 calls" for s in log)
        ends.update(m[1] for s in log if (m := re.match(r"app: rogue: (.*?), stopped", s)))
    if not calls:
        fail("it has not called anything")
    if not free or (now := memory()) != free:
        fail(f"memory lost: {free}, now {now} bytes free")
except update.UpdateError as e:
    fail(str(e))
dev.close()
print(f"{version} rounds, over {calls} calls, stopped for: {dict(ends)}, no memory lost: {free[0]} bytes free\nPASS")
