#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""Updates a running device through its serial port: good, faulty, forged and damaged
packages, over a clean and a bad line. live.py ELF (in QEMU), or --board for the connected board
(tools/board.py flash build/stm32f746/live.elf --overwrite)."""
import argparse, pathlib, random, re, struct, subprocess, sys, time

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import crash, delta, qemu, update

COUNTER, MBEDTLS = 1, 2
ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument("elf", nargs="?")
ap.add_argument("--board", action="store_true")
ap.add_argument("--machine", default="mps2-an385")
ap.add_argument("--traffic", action="store_true", help="firmware/ota: TLS connections run all the time")
ap.add_argument("--port")
ap.add_argument("--seed", type=int, default=1)
a = ap.parse_args()
if bool(a.elf) == a.board:
    ap.error("choose a firmware for QEMU or --board")

rng = random.Random(a.seed)
log, failures, checks = [], 0, 0


def check(good, what):
    global failures, checks
    checks += 1
    print(("ok    " if good else "FAIL  ") + what, flush=True)
    if not good:
        failures += 1
        print("\n".join("  | " + s for s in log[-25:]))


def package(name):
    return (qemu.packages(a.machine) / f"{name}.emod").read_bytes()


def bad_line(data):
    """Damages about one frame in four."""
    data, kind = bytearray(data), rng.randrange(16)
    at = rng.randrange(len(data))
    if kind == 0:
        data[at] ^= 1 << rng.randrange(8)
    elif kind == 1:
        del data[at:at + rng.randrange(1, 20)]
    elif kind == 2:
        data[at:at] = rng.randbytes(rng.randrange(1, 20))
    elif kind == 3:
        return b""
    return bytes(data)


def expect(name, result, running, contains=None, old=()):
    log.clear()
    served = MBEDTLS in dev.status()
    wanted = struct.unpack_from("<2I", package(name), 8)
    start = time.time()
    got = dev.update(package(name), old=old)
    busy = [re.search(r"during the update: (\d+) connections, (\d+) errors", s) for s in log]
    busy = [(int(m[1]), int(m[2])) for m in busy if m]
    if a.traffic and result == "installed" and served:
        check(len(busy) == 1 and (busy[0][0] > 0 or len(package(name)) < 10000) and busy[0][1] == 0,
              f"TLS kept working: (connections, errors) = {busy}")
        for s in log:
            if "longest pause" in s or "unused stack" in s or "without a restart" in s:
                print("      " + s)
    if a.traffic and result == "installed" and running[wanted[0]] == wanted[1]:
        check(any("replaced without a restart" in s for s in log) and not any("boot" in s for s in log), "no restart")
    good = got == (result, running) and (contains is None or any(contains in s for s in log))
    check(good, f"{name}: {got[0]}, running {got[1]} ({dev.sent} bytes, {time.time() - start:.1f} s)")


proc = None
if a.elf:
    proc = subprocess.Popen(qemu.command(a.machine, a.elf), stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    rx, tx = proc.stdout.fileno(), proc.stdin.fileno()
else:
    rx = tx = update.open_serial(a.port)
dev = update.Device(rx, tx, log.append, paced=a.board)
try:
    check(dev.status() == {}, "no modules at first")
    expect("counter-v1", "installed", {COUNTER: 1}, "add 5")
    dev.damage = bad_line
    expect("mbedtls", "installed", {COUNTER: 1, MBEDTLS: 1}, "sha256 done")
    check(dev.contents[MBEDTLS].startswith("Mbed TLS 3.") and dev.contents[COUNTER] == "", f"it says what it contains: {dev.contents[MBEDTLS]}")
    dev.damage = lambda data: data
    check(dev.resent > 5, f"bad line: {dev.resent} frames sent again")
    expect("counter-v2", "installed", {COUNTER: 2, MBEDTLS: 1}, old=[package("counter-v1")])
    check(dev.sent < len(package("counter-v2")), "it was sent as a delta")
    expect("counter-v1", "refused not newer", {COUNTER: 2, MBEDTLS: 1})
    expect("counter-v3", "installed", {COUNTER: 2, MBEDTLS: 1}, "is in module 1 v3, offset")  # crashes: rolled back
    crashed = list(log)
    offset = next(re.search(r"pc is in .* offset (\w+)", s) for s in log if "pc is in" in s)[1]
    where = subprocess.run([sys.executable, ROOT / "tools/symbols.py", qemu.packages(a.machine) / "counter-v3.elf", offset],
                           capture_output=True, text=True).stdout
    check(where.startswith("init at ") and "counter.c:" in where, f"the log leads to the line that crashed: {where.split('/')[-1].strip()}")
    text = crash.explain(crashed, [qemu.packages(a.machine)], a.elf) or "no crash"
    print("\n".join("      " + s for s in text.splitlines()))
    check(re.search(r"at    init at .*counter.c:.*called from.*module_start", text, re.S) is not None or not a.elf, "the crash report leads to the source, and to the firmware that called it")
    expect("counter-v7", "installed", {COUNTER: 2, MBEDTLS: 1})            # hangs: rolled back
    # The firmware without a buffer sees the version first: v7 has failed, so v5 is too old.
    expect("counter-v5", "refused not newer" if a.traffic else "refused", {COUNTER: 2, MBEDTLS: 1},
           None if a.traffic else "bad payload CRC")
    expect("fingerprint-v1", "refused module not used here", {COUNTER: 2, MBEDTLS: 1})
    for at, reason in [(-1, "bad signature")] * (qemu.signing(a.machine) != "none") + [(30000, "bad payload CRC")]:
        changed = bytearray(package("mbedtls-v2"))
        changed[at] ^= 1
        log.clear()
        check(dev.send(bytes(changed)) == "refused" and any(reason in s for s in log), f"changed byte: {reason}")
    other = bytearray(package("mbedtls-v2"))
    other[2] ^= ord("O") ^ ord("V")  # "EMO2" for Arm, "EMV2" for RISC-V
    log.clear()
    check(dev.send(bytes(other)) == "refused" and any("for another processor" in s for s in log), "package for another processor is refused")
    new = package("mbedtls-v2")
    dev.ask("@at 0", "S", len(new))
    dev.ask("@at 1000", "D", 0, new[:1000])
    check(dev.ask(r"@at (\d+)", "E", len(new)).group(1) == "1000", "incomplete package is not installed")
    check(dev.status() == {COUNTER: 2, MBEDTLS: 1}, "still the old versions")
    old = package("mbedtls")
    other = bytearray(old)  # the device has another package under the same version
    other[60] ^= 1
    small = delta.make(bytes(other), package("mbedtls-v2"))
    check(dev.send(small) == "refused delta", "delta for another package is refused")
    small = bytearray(delta.make(old, package("mbedtls-v2")))
    small[-1 if qemu.signing(a.machine) != "none" else len(small) // 2] ^= 1  # the end is the signature: nobody would look at it
    check(dev.send(bytes(small)) == "refused", "damaged delta is refused")
    if a.traffic:  # replaces the module in use. The whole package, so that it takes a while
        expect("mbedtls-v2", "installed", {COUNTER: 2, MBEDTLS: 2}, "sha256 done")
    else:
        dev.damage = bad_line
        expect("mbedtls-v2", "installed", {COUNTER: 2, MBEDTLS: 2}, "sha256 done", old=[old])
        dev.damage = lambda data: data
        check(dev.sent < len(old) / 2, "as a delta over a bad line")
    dev.raw(rng.randbytes(3000))
    check(dev.status() == {COUNTER: 2, MBEDTLS: 2}, "still answers after random bytes")
    answer = dev.ask(r"@at.*|@refused.*", "S", 1 << 30).group()
    check(answer == ("@at 0" if a.traffic else "@refused size"), "too large a package is refused")  # without a buffer: later
    check(dev.status() == {COUNTER: 2, MBEDTLS: 2}, "same versions at the end")
except update.UpdateError as e:
    check(False, str(e))
finally:
    if proc:
        proc.kill()
        proc.wait()
print(f"live: {checks} checks, {failures} failed\n{'FAIL' if failures else 'PASS'}")
sys.exit(bool(failures))
