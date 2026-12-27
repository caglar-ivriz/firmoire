#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""Updates over Ethernet: net.py ELF (in QEMU), or --board for the connected board and its network
(tools/board.py flash build/stm32f746-qspi/net.elf --overwrite)."""
import argparse, pathlib, random, re, subprocess, sys, tempfile, time

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import qemu, update, update_server

COUNTER, MBEDTLS, LWIP = 1, 2, 7
ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument("elf", nargs="?")
ap.add_argument("--board", action="store_true")
ap.add_argument("--machine", default="mps2-an385")
ap.add_argument("--port")
ap.add_argument("--verbose", action="store_true")
a = ap.parse_args()
if bool(a.elf) == a.board:
    ap.error("choose a firmware for QEMU or --board")
SLOW = 4 if a.board else 1
log, requests, failures, checks, began = [], [], 0, 0, time.time()


def note(line):
    log.append(line)
    if a.verbose:
        print("      |", line, flush=True)


def check(good, what):
    global failures, checks
    checks += 1
    print(f"{'ok   ' if good else 'FAIL '} {time.time() - began:5.1f} s  {what}", flush=True)
    if not good:
        failures += 1
        print("\n".join("  | " + s for s in (log + requests)[-30:]))


def package(name):
    return (ROOT / "build" / f"{name}.emod").read_bytes()


def until(text, seconds, count=1):
    """Waits for the text in the device's log."""
    end = time.time() + seconds * SLOW
    while sum(text in s for s in log) < count and time.time() < end:
        dev.line(0.2)
    return sum(text in s for s in log) >= count


folder = tempfile.TemporaryDirectory()


def publish(name, data=None):
    log.clear()
    requests.clear()
    part = pathlib.Path(folder.name, name + ".part")
    part.write_bytes(data or package(name))
    part.rename(part.with_suffix(".emod"))


def withdraw(name):
    pathlib.Path(folder.name, name + ".emod").unlink()


def start_server(**ports):
    return update_server.Server(folder.name, address="" if a.board else "127.0.0.1", log=requests.append, **ports)


server = start_server(port=0, udp_port=4343 if a.board else 0)
ports = {"port": server.port, "udp_port": server.udp_port}
proc = None
if a.elf:
    proc = subprocess.Popen(["qemu-system-arm", "-M", a.machine, "-display", "none", "-monitor", "none", "-serial", "stdio",
                             "-semihosting", "-nic", "user,model=lan9118",
                             "-device", f"loader,addr=0x200000,data={server.udp_port},data-len=4", "-kernel", a.elf],
                            stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    rx, tx = proc.stdout.fileno(), proc.stdin.fileno()
else:
    rx = tx = update.open_serial(a.port)
dev = update.Device(rx, tx, note, paced=a.board)
try:
    check(dev.status() == {}, "no modules at first")
    # A new device gets the network over the serial port
    check(dev.update(package("lwip-v1"))[1] == {LWIP: 1}, "lwIP 2.2.0 installed over the serial port")
    if not until("in touch with the update server", 25):
        hint = (" On macOS, the program that runs this test may need permission: System Settings, Privacy & Security, "
                "Local Network. Without DHCP, build with NET_ADDRESS=...") if a.board else ""
        raise update.UpdateError("the device does not reach the update server." + hint)
    check(any("lwIP 2.2.0" in s for s in log), "it finds the update server")
    check(dev.update(package("mbedtls"))[1] == {LWIP: 1, MBEDTLS: 1}, "mbedTLS installed over the serial port")

    publish("counter-v1")
    check(until("starting module 1 v1", 30), "counter v1 arrives over Ethernet")
    check(dev.status() == {LWIP: 1, MBEDTLS: 1, COUNTER: 1}, "all three run")

    # The TCP/IP library replaces itself over its own connection
    for name in "lwip-v1", "mbedtls":
        publish(name)
    publish("lwip-v2")
    check(until("lwIP v2 has reached the update server: confirmed", 60), "lwIP 2.2.0 -> 2.2.1, confirmed after reaching the server")
    check(any("lwIP 2.2.1" in s for s in log), "the new library runs")
    check(any("/7-1-2.edelta" in s for s in requests) and not any("/7-2.emod" in s for s in requests), "only the difference was sent")
    check(not any("boot" in s for s in log), "without a restart")

    publish("mbedtls-v2")
    check(until("mbedTLS v2 has reached the update server: confirmed", 60), "mbedTLS v1 -> v2, confirmed the same way")
    check(not any("boot" in s for s in log), "without a restart")
    check(dev.status() == {LWIP: 2, MBEDTLS: 2, COUNTER: 1}, "the new versions run")

    # A library that starts, but cannot send TCP
    publish("lwip-v3")
    check(until("lwIP v3 does not reach the update server", 100 / SLOW + 20, 2), "faulty lwIP v3 does not reach the server, twice")
    check(until("marked bad", 10) and until("in touch with the update server", 40), "the old version is back and reaches the server")
    check(dev.status() == {LWIP: 2, MBEDTLS: 2, COUNTER: 1}, "running: lwIP v2")
    log.clear()
    requests.clear()
    until("nothing", 8 if a.elf else 10)
    check(sum("/7-" in s for s in requests) <= 1, "it is not downloaded again and again")
    withdraw("lwip-v3")

    changed = bytearray(package("counter-v2"))
    at, reason = (-1, "bad signature") if qemu.signing(a.machine) != "none" else (200, "bad payload CRC")
    changed[at] ^= 1
    publish("counter-v2", bytes(changed))
    check(until(reason, 30) and until("counter v2 refused", 5), f"a changed package is refused: {reason}")

    # The server disappears and comes back
    server.close()
    withdraw("counter-v2")
    publish("counter-v5", package("counter-v5"))
    log.clear()
    check(until("net: no update server answers", 40), "server gone: the device notices")
    check(dev.status() == {LWIP: 2, MBEDTLS: 2, COUNTER: 1}, "and keeps running, without a restart")
    server = start_server(**ports)
    check(until("in touch with the update server", 40), "server back: found again")
    check(until("counter v5 refused", 30), "a damaged package is refused")
    check(dev.status() == {LWIP: 2, MBEDTLS: 2, COUNTER: 1}, "same versions at the end")
except update.UpdateError as e:
    check(False, str(e))
finally:
    if proc:
        proc.kill()
        proc.wait()
    server.close()
print(f"net: {checks} checks, {failures} failed\n{'FAIL' if failures else 'PASS'}")
sys.exit(bool(failures))
