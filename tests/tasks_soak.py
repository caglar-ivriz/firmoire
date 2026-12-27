#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""Many updates in a row of tasks and libraries on firmware/tasks, in random order. With --resets the chip is also reset at a random moment
during each update: no module may get lost, none may be blamed, and only the one that is being updated may change. Not part of `make test`.
tasks_soak.py [--minutes M] [--resets] ELF, or --board after flashing it. --slots: how many the device has."""
import argparse, collections, pathlib, random, re, subprocess, sys, tempfile, threading, time
from device import ROOT, Tested, update

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("elf", nargs="?")
ap.add_argument("--board", action="store_true")
ap.add_argument("--slots", type=int, default=16)
ap.add_argument("--resets", action="store_true")
ap.add_argument("--minutes", type=float, default=1)
ap.add_argument("--seed", type=int, default=1)
ap.add_argument("--machine", default="mps2-an385")
a = ap.parse_args()
if bool(a.elf) == a.board:
    ap.error("choose a firmware for QEMU or --board")
rng = random.Random(a.seed)
BUILDS = {1: ("counter-v1", "counter-v2"), 106: ("tally-v1", "tally-v4"), 100: ("blink-v1", "blink-v2"),  # libraries first
          2: ("mbedtls", "mbedtls-v2"), 105: ("digest",), 102: ("sensor-v1", "sensor-v2"), 103: ("monitor-v1", "monitor-v2")}
modules = list(BUILDS)[:{3: 2, 6: 4}.get(a.slots, len(BUILDS))]  # one slot must stay free
if a.slots == 6:
    modules = [1, 106, 100, 102]
log, version = [], dict.fromkeys(modules, 0)
tmp = tempfile.TemporaryDirectory()


def pack(module):
    version[module] += 1
    out = pathlib.Path(tmp.name, "p.emod")
    subprocess.run([sys.executable, ROOT / "tools/pack.py", ROOT / f"build/{rng.choice(BUILDS[module])}.elf", out, "--id", str(module),
                    "--version", str(version[module]), "--key", ROOT / "keys/test_private.pem"], check=True, stdout=subprocess.DEVNULL)
    return out.read_bytes()


def fail(what):
    print(f"FAIL: {what}, seed {a.seed}\n" + "\n".join("  | " + s for s in log[-60:]))
    sys.exit(1)


def progress(done, total):
    global phase
    phase = "transfer" if done < total else "installation or start"


def reset():
    hit[phase] += 1
    dev.reset()


dev = Tested(a.elf, log.append, a.machine)


def status():
    """After a reset, the device needs a while."""
    for _ in range(6):
        try:
            return dev.status()
        except update.UpdateError:
            pass
    fail("the device does not answer")


begin, updates, took, heap, phase, hit = time.time(), 0, 1.0, {}, "", collections.Counter()
try:
    if dev.status():
        fail("there are modules already")
    while time.time() - begin < 60 * a.minutes or updates < len(modules):
        module = modules[updates] if updates < len(modules) else rng.choice(modules)
        before = {m: v for m, v in version.items() if v}
        package = pack(module)
        after = {m: v for m, v in version.items() if v}
        del log[:-200]
        mark = len(log)
        timer, phase = None, "transfer"
        if a.resets and updates >= len(modules):
            timer = threading.Timer(rng.uniform(0, took), reset)
            timer.start()
        start = time.time()
        try:
            result = dev.update(package, progress)[0]
        except update.UpdateError as e:
            result = str(e)
            if not timer:
                fail(f"module {module} v{version[module]}: {e}")
        phase = "idle"
        if timer:
            timer.join()
            time.sleep(0.5)
        else:
            took = 0.7 * took + 0.3 * (time.time() - start)
        running = status()
        new = log[mark:]
        boots = sum("--- boot" in s for s in new)
        if timer and not boots:
            fail("the reset did not happen")
        if boots > bool(timer):
            fail(f"module {module} v{version[module]}: the device has restarted by itself")
        if running not in (before, after):
            fail(f"running {running} instead of {after}")
        if running == before != after:  # the reset came first: once more, undisturbed
            if (again := dev.update(package)) != ("installed", after):
                fail(f"module {module} v{version[module]}, once more: {again}")
        if bad := [s for s in new if re.search("marked bad|no usable|FAULT|stopped|left out|assert", s)]:
            fail(f"module {module} v{version[module]}: {bad[0]}")
        updates += 1
        if not timer and updates > 2 * len(modules):  # all of them run: the same amount each time
            free = [int(m[1]) for s in new if (m := re.search(r"heap free: (\d+)", s))][-1:]
            if free and heap.setdefault(module, free) != free:
                fail(f"memory lost: {heap[module]}, now {free} bytes free")
except update.UpdateError as e:
    fail(str(e))
finally:
    dev.close()
print(f"{updates} updates of the modules {modules} in {time.time() - begin:.0f} s, {hit.total()} resets",
      *(f"{n} during {p}" for p, n in sorted(hit.items())), sep=", ", end="\nPASS\n")
