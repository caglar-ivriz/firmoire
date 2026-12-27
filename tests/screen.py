#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""Replaces the screen of a running device: another design, and one that crashes while it draws.
screen.py ELF (in QEMU), or --board for the connected board."""
import argparse, os, pathlib, re, subprocess, sys, time

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import qemu, update

COUNTER, SCREEN = 1, 5
ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument("elf", nargs="?")
ap.add_argument("--board", action="store_true")
ap.add_argument("--touch", metavar="ELF", help="with --board: also touch the screen of this running firmware, through the debugger")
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
        print("\n".join("  | " + s for s in log[-25:]))


def package(name):
    return (qemu.packages(a.machine) / f"{name}.emod").read_bytes()


def send(name, running, *lines, old=()):
    log.clear()
    result = dev.update(package(name), old=old)
    check(result == ("installed", running), f"{name}: {result[0]}, running {result[1]} ({dev.sent} bytes)")
    for s in lines:
        found = [re.search(s, t) for t in log if re.search(s, t)]
        check(bool(found), f"log: {found[0].string if found else s}")


def touch(place, answer):
    """Without waiting for the end: the debugger is slow, and the answer is read here."""
    log.clear()
    tool = subprocess.Popen([sys.executable, ROOT / "tools/board.py", "touch", a.touch, *map(str, place)], stdout=subprocess.DEVNULL)
    check(dev.wait(answer, 20) is not None, f"touched {place}: {answer}")
    check(tool.wait() == 0, "debugger")


def ask_first():
    """The user decides when an update takes over."""
    touch(ROW_3, r"app: Counter: One more: .*")
    touch(SWITCH, r"app: ask first: on")
    for place, answer, running in ((LATER, "@refused not now", 1), (INSTALL, "@installed", 2)):
        new = package("counter-v2")
        dev.ask(r"@at 0", "S", len(new))
        dev.ask(f"@at {len(new)}", "D", 0, new)
        dev.frame("E", len(new))
        check(dev.wait("app: waiting for an answer on the screen", 5) is not None, "it asks")
        touch(place, answer)
        if running == 2:
            check(dev.wait("@ready", 30) is not None, "ready")
        time.sleep(0.5)
        check(dev.status().get(COUNTER) == running, f"counter v{running} runs")
    touch(SWITCH, r"app: ask first: off")


proc = None
if a.elf:
    proc = subprocess.Popen(qemu.command(a.machine, a.elf), stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    rx, tx = proc.stdout.fileno(), proc.stdin.fileno()
else:
    rx = tx = update.open_serial()
dev = update.Device(rx, tx, log.append, paced=a.board)
# The same pixels on every processor, although the module is at another address
PICTURE = {1: "0x31cc1a41", 2: "0x3c04cf1c"}
PIXELS = 130560
SWITCH, INSTALL, LATER, ROW_3 = (445, 27), (120, 239), (360, 239), (340, 135)
if os.environ.get("FIRMOIRE_CHIP") == "f405":  # smaller display
    PICTURE = {1: "0x3cfe9949", 2: "0x7f017496"}
    PIXELS = 76800
    SWITCH, INSTALL, LATER, ROW_3 = (285, 27), (90, 206), (230, 206), (230, 110)
try:
    check(dev.status() == {}, "no modules at first")
    send("counter-v1", {COUNTER: 1})
    send("screen-v1", {COUNTER: 1, SCREEN: 1}, f"{PIXELS} pixels, checksum {PICTURE[1]}")
    send("screen-v2", {COUNTER: 1, SCREEN: 2}, f"{PIXELS} pixels, checksum {PICTURE[2]}", "left 0 blocks behind", "without a restart",
         old=[package("screen-v1")])
    check(not any("boot" in s for s in log), "no restart")
    check(dev.sent < (8000 if a.machine == qemu.RISCV else 5000), "the new design was sent as a delta")
    new = package("screen-v3")
    dev.ask("@at 0", "S", len(new))
    dev.ask("@at 1000", "D", 0, new[:1000])
    # The cable was pulled out. After 4 s on the device; QEMU's time is slower
    check(dev.wait("app: the transfer stopped", 30) is not None, "a transfer that stops is noticed")
    dev.ask("@at 2000", "D", 1000, new[1000:2000])
    check(True, "and can go on")
    send("screen-v3", {COUNTER: 1, SCREEN: 2}, "pc is in module 5 v3", "module 5 v3 marked bad", PICTURE[2])
    send("screen-v4", {COUNTER: 1, SCREEN: 2}, "the buttons do not react", "module 5 v4 marked bad", PICTURE[2])
    if a.touch:
        ask_first()
except update.UpdateError as e:
    check(False, str(e))
finally:
    if proc:
        proc.kill()
        proc.wait()
print(f"screen: {failed} failed\n{'FAIL' if failed else 'PASS'}")
sys.exit(bool(failed))
