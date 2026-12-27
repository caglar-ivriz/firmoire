#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""Adds, replaces and removes tasks of a running firmware that knows none of them.
tasks.py ELF (in QEMU), or --board for the connected board. With --protected, for firmware that protects its memory: no task,
whatever it does, may cause a restart. --rogues then tries that out. --libraries: tasks that use library modules.
--mutexes: tasks that share mutexes; needs room for five modules."""
import argparse, os, pathlib, re, subprocess, sys, time

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import crash, qemu, update

COUNTER, MBEDTLS = 1, 2
BLINK, PRIMES, SENSOR, MONITOR, ROGUE, DIGEST, TALLY, SECOND = 100, 101, 102, 103, 104, 105, 106, 107
ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument("elf", nargs="?")
ap.add_argument("--board", action="store_true")
ap.add_argument("--protected", action="store_true")
ap.add_argument("--rogues", action="store_true")
ap.add_argument("--libraries", action="store_true")
ap.add_argument("--mutexes", action="store_true")
ap.add_argument("--machine", default="mps2-an385")
a = ap.parse_args()
if bool(a.elf) == a.board:
    ap.error("choose a firmware for QEMU or --board")
log, history, failed = [], [], 0


def check(good, what):
    global failed
    print(("ok    " if good else "FAIL  ") + what, flush=True)
    if not good:
        failed += 1
        print("\n".join("  | " + s for s in log[-25:]))


def package(name):
    return (qemu.packages(a.machine) / f"{name}.emod").read_bytes()


def send(name, result, running, *lines, restart=False):
    restart = restart and not a.protected
    log.clear()
    got = dev.update(package(name))
    check(got == (result, running), f"{name}: {got[0]}, running {got[1]}")
    for s in lines:
        found = [t for t in log if re.search(s, t)]
        check(bool(found), f"log: {found[0] if found else s}")
    check(any("boot" in s for s in log) == restart, "restart" if restart else "no restart")


def works(*names):
    """Each of these tasks prints something, again and again."""
    log.clear()
    left = {n for n in names}
    end = time.time() + 30
    while left and time.time() < end:
        line = dev.line(1) or ""
        left -= {n for n in left if line.startswith(n + ": ")}
    check(not left, f"at work: {', '.join(names)}")


def said(pattern):
    return [int(m[1]) for s in log if (m := re.search(pattern, s))]


def queues():
    """Two tasks from different modules exchange data through a queue, while one after the other is replaced."""
    check(dev.remove(BLINK) and dev.remove(PRIMES), "room for two other tasks")
    send("sensor-v1", "installed", {SENSOR: 1})
    log.clear()
    check(dev.wait("sensor: the queue is full: nobody reads it", 30) is not None, "a full queue does not stop the sender")
    send("monitor-v1", "installed", {SENSOR: 1, MONITOR: 1}, "monitor: first sample: 1$")
    works("monitor")
    send("monitor-v2", "installed", {SENSOR: 1, MONITOR: 2})
    last, first = said(r"last sample: (\d+)"), said(r"first sample: (\d+)")
    check(len(last) == 1 and first == [last[0] + 1], f"nothing lost while the reader was replaced: last {last}, then first {first}")
    works("monitor")
    check(any(re.search(r"C, gaps: 0$", s) for s in log), "no gaps: " + next((s for s in log if "gaps" in s), "?"))
    send("sensor-v2", "installed", {SENSOR: 2, MONITOR: 2}, "task sensor ended after")
    log.clear()
    check(dev.wait(r"monitor: .*, gaps: 1", 15) is not None, "the reader goes on with the new sender, which counts from 1 again")
    check(dev.remove(SENSOR) and dev.status() == {MONITOR: 2}, "sender removed, the reader waits")
    check(dev.remove(MONITOR) and dev.status() == {}, "reader removed")
    send("primes", "installed", {PRIMES: 1})
    check(said(r"heap free: (\d+)") == empty, f"no memory lost: {empty} bytes free")


def rogues():
    """Version 1 + N of the module rogue does harm number N (modules/rogue/rogue.c)."""
    fault, pointer = r"rogue: FAULT, stopped \(pc", "rogue: gives a bad pointer to a service, stopped"
    send("primes", "installed", {PRIMES: 1})
    empty = said(r"heap free: (\d+)")
    works("primes")
    send("rogue-v1", "installed", {PRIMES: 1, ROGUE: 1}, "rogue: all services work")
    for version, what, *lines in (
            (2, "writes to the firmware", fault, "pc is in module 104 v2"), (3, "writes to another module", fault, "pc is in module 104 v3"),
            (4, "writes to the flash", fault, "pc is in module 104 v4"), (5, "writes through a null pointer", fault),
            (6, "resets the chip", fault), (7, "disables interrupts and hangs", fault if a.machine == qemu.RISCV else "rogue: hangs, stopped"),
            (8, "uses too much stack", "rogue: stack overflow, stopped"), (9, "runs code from RAM", fault, "lr is in module 104 v9"),
            (10, "gives away a bad pointer", pointer), (11, "logs a bad string", pointer),
            (12, "invents a queue", "rogue: queue refused", fault), (13, "reads the firmware", fault),
            (14, "faults in init()", fault), (15, "hangs in init()", "rogue: hangs, stopped"),
            (16, "init() fails", r"init\(\) reports an error, stopped", "v16 init failed$")):
        print(f"--- {what}")
        send(f"rogue-v{version}", "installed", {PRIMES: 1, ROGUE: 1}, *lines, f"module 104 v{version} marked bad")
        if version in (2, 8, 13):  # tools/crash.py finds the place, and who had called it
            text = crash.explain(log, [qemu.packages(a.machine)], a.elf) or "no crash"
            print("\n".join("      " + s for s in text.splitlines()))
            wanted = "stack overflow|forbidden write" if version == 8 else "(forbidden|nothing).*at    harm at .*rogue.c"
            if a.elf or version == 8:  # else only the module is known, and not what had called it
                wanted = f"({wanted}).*called from.*{'deep at .*rogue.c' if version == 8 else 'body at .*main.c'}"
            check(re.search(wanted, text, re.S) is not None, "the crash report leads to the source")
        check(not any("got away" in s for s in log), "without success")
        works("primes", "rogue")
    print("--- faults in deinit(), then writes past its heap")
    send("rogue-v17", "installed", {PRIMES: 1, ROGUE: 17})
    send("rogue-v18", "installed", {PRIMES: 1, ROGUE: 17}, fault, "pc is in module 104 v17|cause was probably just before", "pc is in module 104 v18")
    print("--- does not end")
    send("rogue-v19", "installed", {PRIMES: 1, ROGUE: 19})
    send("rogue-v20", "installed", {PRIMES: 1, ROGUE: 20}, "rogue: does not end, stopped")
    print("--- fails only after it was confirmed")
    log.clear()
    check(dev.wait(r"app: module 104 v20 failed 3 times, .*", 60) is not None, "left out in the end")
    check(dev.status() == {PRIMES: 1} and not any("boot" in s for s in log), "no restart")
    works("primes")
    send("rogue-v21", "installed", {PRIMES: 1, ROGUE: 21}, "rogue: all services work")
    for version, what in (22, "wants a frame inside the firmware"), (23, "sends memory of the firmware as a frame"):
        print(f"--- {what}")
        send(f"rogue-v{version}", "installed", {PRIMES: 1, ROGUE: 21}, pointer, f"module 104 v{version} marked bad")
        check(not any("got away" in s for s in log), "without success")
        works("primes", "rogue")
    print("--- says in init() that it has ended")
    send("rogue-v25", "installed", {PRIMES: 1, ROGUE: 21}, "rogue: .*, stopped", "module 104 v25 marked bad")
    works("primes", "rogue")
    print("--- pretends to be the firmware in its messages")
    send("rogue-v26", "installed", {PRIMES: 1, ROGUE: 26}, "rogue: forged @module 104 99 @ready$")
    print("--- sleeps for ever: that is allowed")
    send("rogue-v27", "installed", {PRIMES: 1, ROGUE: 27})
    works("primes")
    check(dev.status() == {PRIMES: 1, ROGUE: 27} and not any("hangs" in s for s in log), "still there")
    print("--- leaves the secure state")
    send("rogue-v29", "installed", {PRIMES: 1, ROGUE: 27}, "rogue: FAULT, stopped", "module 104 v29 marked bad")
    works("primes")
    print("--- asks the RTOS itself to run a function with privileges")
    send("rogue-v30", "installed", {PRIMES: 1, ROGUE: 27}, "rogue: .*, stopped", "module 104 v30 marked bad")
    check(not any("got away with privileges" in s for s in log), "without success")
    works("primes")
    if a.machine == qemu.RISCV:
        print("--- calls the firmware with nonsense in the stack pointer and the global pointer")
        send("rogue-v31", "installed", {PRIMES: 1, ROGUE: 27}, "rogue: nonsense in the registers does no harm", fault, "module 104 v31 marked bad")
        works("primes")
    check(dev.remove(ROGUE) and dev.remove(PRIMES), "both removed")
    send("primes", "installed", {PRIMES: 1})
    check(said(r"heap free: (\d+)") == empty, f"no memory lost: {empty} bytes free")


def libraries():
    """The STM32F746 has three slots: two modules and room for an update. So there without primes, and without what needs more modules."""
    few = a.board and os.environ.get("FIRMOIRE_CHIP", "f746") == "f746"
    base, others = ({}, ()) if few else ({PRIMES: 1}, ("primes",))
    if not few:
        send("primes", "installed", base)
        empty = said(r"heap free: (\d+)")
    print("--- a task and its library")
    send("counter-v1", "installed", {**base, COUNTER: 1}, "library 1 v1 is ready$")
    send("tally-v1", "installed", {**base, COUNTER: 1, TALLY: 1}, "tally: starts at 100$")
    works(*others, "tally")
    check(not dev.remove(COUNTER) and dev.status() == {**base, COUNTER: 1, TALLY: 1}, "a library in use cannot be removed")
    now = {**base, COUNTER: 2, TALLY: 1}
    send("counter-v2", "installed", now, "task tally ended after", "library 1 v2 is ready, on trial", "tally: starts at 100$", "library 1 v2 works")
    log.clear()
    check(dev.wait(r"tally: total \d*[1-9]\d0", 10) is not None, "the task uses the new version")
    print("--- bad versions of the library: the older one comes back, and the task is not to blame")
    for version, what, *lines in (
            (3, "crashes in init()", "pc is in module 1 v3"), (4, "init() fails"), (7, "hangs in init()", "library: hangs"),
            (8, "crashes only in use", "pc is in module 1 v8", "library 1 v8 is ready, on trial")):
        print(f"--- {what}")
        send(f"counter-v{version}", "installed", now, *lines, f"module 1 v{version} marked bad", "library 1 v2 is ready$", "tally: starts at 100$", restart=True)
        check(not any(re.search(r"module 106 .*(marked bad|not confirmed|left out)|library 1 v8 works", s) for s in log), "nothing against the task")
        works(*others, "tally")
    print("--- the task damages its library: the older task comes back, with a clean library")
    send("tally-v2", "installed", now, "tally: has damaged the library", "pc is in module 1 v2", "module 106 v2 marked bad", "tally: starts at 100$", restart=True)
    check(not any(re.search(r"tally: starts at (?!100$)|module 1 .*(marked bad|left out)", s) for s in log), "nothing against the library, and nothing left of the damage")
    works(*others, "tally")
    if not few:
        print("--- what is not possible")
        now[MBEDTLS] = 1
        send("mbedtls", "installed", now, "library 2 v1 is ready$")
        send("tally-v3", "installed", now, "module 106 v3 needs more than one library", "tally: starts at 100$")
        send("fingerprint-v1", "installed", now, "library 3 v1 needs another one")
        check(dev.remove(3), "removed")
    print("--- two tasks want the same library")
    now[TALLY] = 4
    send("tally-v4", "installed", now)
    send("second", "installed", now, "module 107 v1 has to wait: library 1 belongs to the task tally")
    works(*others, "tally")
    if few:
        log.clear()
        check(dev.remove(TALLY) and any("second: starts at 100" in s for s in log), "the first one is removed, the other has the library, as new")
        works("second")
        check(dev.remove(SECOND), "removed")
    print("--- a confirmed task keeps failing inside its library: it is left out" + ("" if few else ", and the next one gets the library"))
    now[TALLY] = 5
    send("tally-v5", "installed", now)
    log.clear()
    check(dev.wait(r"app: module 106 v5 failed 3 times, .*", 60) is not None, "left out in the end")
    if not few:
        check(dev.wait(r"second: starts at 100", 30) is not None, "the other task has the library, as new")
    if not a.protected:
        check(dev.wait("@ready", 30) is not None, "started completely")
    check(any("boot" in s for s in log) != a.protected, "no restart" if a.protected else "restarts")
    del now[TALLY]
    if not few:
        works(*others, "second")
        now[SECOND] = 1
    check(dev.status() == now, f"running: {now}")
    check(dev.remove(TALLY) and (few or dev.remove(SECOND)) and dev.remove(COUNTER), "all removed")
    print("--- mbedTLS")
    if few:
        send("mbedtls", "installed", {MBEDTLS: 1}, "library 2 v1 is ready$")
    now = {**base, MBEDTLS: 1, DIGEST: 1}
    send("digest", "installed", now, "digest: hashes, encryption, random numbers and TLS work")
    works(*others, "digest")
    send("mbedtls-v2", "installed", {**now, MBEDTLS: 2}, "library 2 v2 works", "digest: hashes, encryption, random numbers and TLS work")
    works(*others, "digest")
    print("--- a new version of the task finds out itself that it does not work: no crash, no restart")
    send("digest-v2", "installed", {**now, MBEDTLS: 2}, "digest: fails on purpose", "app: digest: ended without success", "module 105 v2 marked bad",
         "digest: hashes, encryption, random numbers and TLS work")
    works(*others, "digest")
    check(dev.remove(DIGEST) and dev.remove(MBEDTLS) and (few or dev.remove(PRIMES)) and dev.status() == {}, "everything removed")
    if not few:
        send("primes", "installed", {PRIMES: 1})
        check(said(r"heap free: (\d+)") == empty, f"no memory lost: {empty} bytes free")


def exclusive(*mutual):
    """Nobody was inside the mutex X together with another one. If the owner did not leave it properly, the next one must have been told."""
    holder, told, turns, wrong = "?", False, dict.fromkeys(mutual, 0), []
    for s in history:
        if "--- boot ---" in s:
            holder = None
        m = re.match(r"(alice|bob): (abandoned|in|out)$", s)
        if not m:
            continue
        name, what = m.groups()
        if what == "abandoned":
            told = True
            if not holder:
                wrong.append(f"{name} was told, for no reason")
        elif what == "in":
            if holder not in (None, "?") and not told:
                wrong.append(f"{name} is in, and {holder} has not left")
            holder, told = name, False
            turns[name] = turns.get(name, 0) + 1
        else:
            if holder not in (name, "?"):
                wrong.append(f"{name} leaves, but {holder} was in")
            holder = None
    check(not wrong and all(turns[n] for n in mutual), f"one at a time: {turns} {wrong[:3] or ''}")
    history.clear()


def mutexes():
    """alice and bob share the mutex X (modules/locker/locker.c). What one of them does wrong must not stop the other."""
    ALICE, BOB, THIEF, LOW, HOG, LINK, HIGH = range(110, 117)
    late = "holds a mutex for too long"
    send("primes", "installed", {PRIMES: 1})
    empty = said(r"heap free: (\d+)")
    check(dev.remove(PRIMES), "removed")
    send("locker-alice-v1", "installed", {ALICE: 1})
    print("--- the second one comes while the first one has the mutex")
    send("locker-bob-v1", "installed", {ALICE: 1, BOB: 1})
    works("alice", "bob")
    exclusive("alice", "bob")
    print("--- an update of the owner")
    send("locker-alice-v2", "installed", {ALICE: 2, BOB: 1}, "alice: out", "alice: ends")
    works("alice", "bob")
    check(not any("abandoned" in s for s in history), "it has unlocked before it ended")
    exclusive("alice", "bob")
    for version, what, line in ((2, "crashes", r"pc is in module 111 v2"), (3, "keeps the mutex", f"bob: {late}"), (4, "hangs", "bob: hangs")):
        print(f"--- the owner {what}")
        send(f"locker-bob-v{version}", "installed", {ALICE: 2, BOB: 1}, line, f"module 111 v{version} marked bad", restart=True)
        works("alice", "bob")
        check(any(re.match("(alice|bob): abandoned", s) for s in history) == a.protected, "the next one is told" if a.protected else "all start again")
        exclusive("alice", "bob")
    print("--- one that waits only for a short time")
    send("locker-bob-v5", "installed", {ALICE: 2, BOB: 5})
    check(dev.wait("bob: had to give up", 20) is not None, "gives up in time")
    history.clear()
    works("alice")
    print("--- each waits for the other")
    send("locker-alice-v3", "installed", {ALICE: 3, BOB: 5}, "alice: in both")
    send("locker-bob-v6", "installed", {ALICE: 3, BOB: 5}, f"bob: {late}", "module 111 v6 marked bad", restart=True)
    works("alice")
    log.clear()
    check(dev.wait("alice: in both", 20) is not None, "the other one goes on")
    print("--- one that has never locked it unlocks and closes it")
    history.clear()
    send("locker-bob-v8", "installed", {ALICE: 3, BOB: 8})
    send("locker-thief-v1", "installed", {ALICE: 3, BOB: 8, THIEF: 1})
    works("alice", "bob", "thief")
    works("alice", "bob", "thief")
    exclusive("alice", "bob")
    check(dev.remove(THIEF), "removed")
    print("--- the only one that uses it crashes, and is told itself")
    check(dev.remove(ALICE), "removed")
    history.clear()
    send("locker-bob-v9", "installed", {BOB: 8}, "pc is in module 111 v9", restart=True)
    works("bob")
    check(any("bob: abandoned" in s for s in history) == a.protected, "told" if a.protected else "started again")
    exclusive("bob")
    check(dev.remove(BOB) and dev.status() == {}, "both removed")
    print("--- a task with high priority waits for one with low priority, and one in between needs the CPU")
    send("locker-low-v1", "installed", {LOW: 1})
    send("locker-hog-v1", "installed", {LOW: 1, HOG: 1})
    log.clear()
    works("low", "hog")
    works("low", "hog")
    check(not any(late in s or "hangs" in s for s in log), "that the other one keeps it from running is not its fault")

    def wait_is_short():
        log.clear()
        for _ in range(3):
            dev.wait(r"high: longest wait \d+", 60)
        longest = said(r"high: longest wait (\d+)")
        check(len(longest) >= 3 and 20 < max(longest) < 500, f"longest wait: {longest} ms; the one in between takes 800")
    send("locker-high-v1", "installed", {LOW: 1, HOG: 1, HIGH: 1})
    wait_is_short()
    check(dev.remove(HIGH), "removed")
    dev.wait("hog: still here", 30)
    log.clear()
    dev.wait("hog: still here", 30)
    slow = sum(s == "low: in" for s in log)
    check(slow <= 8, f"then the one with low priority has it again: {slow} rounds while the one in between has 5")
    send("locker-high-v1", "installed", {LOW: 1, HOG: 1, HIGH: 1})
    print("--- the same through a third task, which waits for a second mutex")
    send("locker-low-v2", "installed", {LOW: 2, HOG: 1, HIGH: 1})
    send("locker-link-v1", "installed", {LOW: 2, HOG: 1, HIGH: 1, LINK: 1})
    wait_is_short()
    check(all(dev.remove(i) for i in (HIGH, HOG, LINK, LOW)) and dev.status() == {}, "all removed")
    print("--- the owner returns without unlocking")
    send("locker-alice-v1", "refused not newer", {})  # signed, but older than the one that was removed
    send("locker-alice-v4", "installed", {ALICE: 4})
    history.clear()
    log.clear()
    send("locker-bob-v10", "installed", {ALICE: 4, BOB: 10})
    check(dev.wait("alice: abandoned", 60) is not None, "the next one is told")
    works("alice")
    exclusive("alice", "bob")
    check(dev.remove(ALICE) and dev.remove(BOB), "both removed")
    send("primes", "installed", {PRIMES: 1})
    check(said(r"heap free: (\d+)") == empty, f"no memory lost: {empty} bytes free")


def tasks():
    global empty
    send("primes", "installed", {PRIMES: 1}, "task primes runs")
    empty = said(r"heap free: (\d+)")
    works("primes")
    send("blink-v1", "installed", {PRIMES: 1, BLINK: 1}, "task blink runs")
    works("primes", "blink")
    send("blink-v2", "installed", {PRIMES: 1, BLINK: 2}, "blink: ends", "task blink ended after")
    free = [int(m[1]) for s in log if (m := re.search(r"heap free: (\d+)", s))]
    works("primes", "blink")
    send("blink-v3", "installed", {PRIMES: 1, BLINK: 2}, "pc is in module 100 v3", "module 100 v3 marked bad", restart=True)
    works("primes", "blink")
    send("blink-v4", "installed", {PRIMES: 1, BLINK: 2}, "blink: hangs", "module 100 v4 marked bad", restart=True)
    works("primes", "blink")
    send("foreign", "refused module not used here", {PRIMES: 1, BLINK: 2})
    send("blink-v5", "installed", {PRIMES: 1, BLINK: 5})
    send("blink-v6", "installed", {PRIMES: 1, BLINK: 6}, "blink: does not end", restart=True)  # v5 does not
    log.clear()
    check(dev.remove(BLINK) and dev.status() == {PRIMES: 1}, "blink removed")
    check(not any("boot" in s for s in log), "no restart")
    check(dev.remove(BLINK), "removing it again does no harm")
    works("primes")
    send("blink-v7", "installed", {PRIMES: 1, BLINK: 7})
    now = [int(m[1]) for s in log if (m := re.search(r"heap free: (\d+)", s))]
    check(now == free, f"no memory lost: {free} and {now} bytes free")
    works("primes", "blink")
    send("blink-v8", "installed", {PRIMES: 1, BLINK: 8})  # crashes later, when it is confirmed
    log.clear()
    check(dev.wait(r"app: module 100 v8 failed 3 times, .*", 90) is not None, "a confirmed task that keeps crashing is left out")
    check((a.protected or dev.wait("@ready", 30) is not None) and dev.status() == {PRIMES: 1}, "the others go on")
    check(any("boot" in s for s in log) != a.protected, "no restart" if a.protected else "restarts")
    works("primes")
    send("blink-v9", "installed", {PRIMES: 1, BLINK: 9})
    works("primes", "blink")
    send("blink-v10", "installed", {PRIMES: 1, BLINK: 9}, "blink: hangs", "module 100 v10 marked bad", restart=True)  # not primes
    queues()

proc = None
if a.elf:
    proc = subprocess.Popen(qemu.command(a.machine, a.elf), stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    rx, tx = proc.stdout.fileno(), proc.stdin.fileno()
else:
    rx = tx = update.open_serial()
dev = update.Device(rx, tx, lambda s: (log.append(s), history.append(s)), paced=a.board)
try:
    check(dev.status() == {}, "no tasks at first")
    rogues() if a.rogues else libraries() if a.libraries else mutexes() if a.mutexes else tasks()
except update.UpdateError as e:
    check(False, str(e))
finally:
    if proc:
        proc.kill()
        proc.wait()
print(f"tasks: {failed} failed\n{'FAIL' if failed else 'PASS'}")
sys.exit(bool(failed))
