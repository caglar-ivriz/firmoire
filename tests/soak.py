#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""Many updates in a row on a device that never restarts: firmware/ota or firmware/screen.
Two builds of a module take turns under rising version numbers, mostly sent as deltas, and
now and then a forged one. Not part of `make test`.
soak.py [--updates N] ota|screen ELF, or --board instead of ELF."""
import argparse, pathlib, random, re, subprocess, sys, tempfile, time

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import update

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("kind", choices=["ota", "screen"])
ap.add_argument("elf", nargs="?")
ap.add_argument("--board", action="store_true")
ap.add_argument("--updates", type=int, default=100)
ap.add_argument("--seed", type=int, default=1)
a = ap.parse_args()
if bool(a.elf) == a.board:
    ap.error("choose a firmware for QEMU or --board")
rng = random.Random(a.seed)
MODULE, BUILDS = {"ota": (2, ("mbedtls", "mbedtls-v2")), "screen": (5, ("screen-v1", "screen-v2"))}[a.kind]
log, all_log = [], []


def pack(version):
    out = pathlib.Path(tmp, "p.emod")
    subprocess.run([sys.executable, ROOT / "tools/pack.py", ROOT / f"build/{BUILDS[version % 2]}.elf", out, "--id", str(MODULE),
                    "--version", str(version), "--key", ROOT / "keys/test_private.pem"], check=True, stdout=subprocess.DEVNULL)
    return out.read_bytes()


def fail(what):
    print(f"FAIL: {what}\n" + "\n".join("  | " + s for s in all_log[-40:]))
    sys.exit(1)


proc = None
if a.elf:
    proc = subprocess.Popen(["qemu-system-arm", "-M", "mps2-an500", "-display", "none", "-monitor", "none", "-serial", "stdio",
                             "-semihosting", "-kernel", a.elf], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    rx, tx = proc.stdout.fileno(), proc.stdin.fileno()
else:
    rx = tx = update.open_serial()
dev = update.Device(rx, tx, lambda s: (log.append(s), all_log.append(s)), paced=a.board)
begin, sent, forged, slots, longest = time.time(), 0, 0, {}, 0
try:
    with tempfile.TemporaryDirectory() as tmp:
        old = None
        for version in range(1, a.updates + 1):
            package = pack(version)
            if rng.random() < 0.1:
                bad = bytearray(package)
                bad[-rng.randrange(1, 65)] ^= 1 << rng.randrange(8)
                if (answer := dev.send(bytes(bad))) != "refused":
                    fail(f"forged v{version}: {answer}")
                forged += 1
            log.clear()
            result, running = dev.update(package, old=[old] if old and rng.random() < 0.9 else [])
            sent += dev.sent
            if result != "installed" or running.get(MODULE) != version:
                fail(f"v{version}: {result}, running {running}")
            if version > 1 and any("boot" in s for s in log):
                fail(f"v{version}: restarted")
            text = "\n".join(log)
            if left := re.search(r"left ([1-9]\d*) blocks", text):
                fail(f"v{version}: {left.group()}")
            if m := re.search(rf"install: module {MODULE} v\d+ -> slot (\d+)", text):
                slots[m[1]] = slots.get(m[1], 0) + 1
            if m := re.search(r"replaced without a restart, (\d+) ms", text):
                longest = max(longest, int(m[1]))
            old = package
except update.UpdateError as e:
    fail(str(e))
finally:
    if proc:
        proc.kill()
        proc.wait()
print(f"{a.updates} updates of module {MODULE} without a restart in {time.time() - begin:.0f} s, {forged} forged ones refused, "
      f"{sent // a.updates} bytes each, longest replacement {longest} ms, uses of the slots: {dict(sorted(slots.items()))}\nPASS")
