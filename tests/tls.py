#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""A TLS connection between two tasks: wire has the network and lwIP, fetch has mbedTLS (modules/wire, modules/fetch).
tls.py ELF (in QEMU), or --board for a connected board with Ethernet to this computer. With --protected, nothing may cause a restart.
With --trial: new versions that run, but do not work."""
import argparse, hashlib, pathlib, re, subprocess, sys, tempfile, time

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import update, update_server

MBEDTLS, LWIP, PRIMES, WIRE, FETCH = 2, 7, 101, 108, 109
ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument("elf", nargs="?")
ap.add_argument("--board", action="store_true")
ap.add_argument("--protected", action="store_true")
ap.add_argument("--trial", action="store_true")
ap.add_argument("--machine", default="mps2-an385")
a = ap.parse_args()
if bool(a.elf) == a.board:
    ap.error("choose a firmware for QEMU or --board")
log, failed, checks = [], 0, 0


def check(good, what):
    global failed, checks
    checks += 1
    print(("ok    " if good else "FAIL  ") + what, flush=True)
    if not good:
        failed += 1
        print("\n".join("  | " + s for s in (log + requests)[-30:]))


def package(name):
    sim = ROOT / "build" / f"{name}-sim.emod"
    return (sim if a.elf and sim.exists() else ROOT / "build" / f"{name}.emod").read_bytes()


def send(name, running, *lines, restart=False):
    restart = restart and not a.protected
    log.clear()
    got = dev.update(package(name))
    check(got == ("installed", running), f"{name}: {got[0]}, running {got[1]}")
    for s in lines:
        found = [t for t in log if re.search(s, t)]
        check(bool(found), f"log: {found[0] if found else s}")
    check(any("boot" in s for s in log) == restart, "restart" if restart else "no restart")


def digest(data):
    h = bytes(32)
    for i in range(0, len(data), 512):
        h = hashlib.sha256(h + data[i:i + 512]).digest()
    return h.hex()[:16]


def fetched(what):
    """Both files arrive completely, from now on."""
    log.clear()
    files = update_server.Files(folder.name)
    for path in "/modules.txt", "/2-1.emod":
        data = files.get(path)
        want = f"fetch: {path}: {len(data)} bytes, {digest(data)}"
        check(dev.wait(re.escape(want), 10 if failed else 60) is not None, f"{what}: {want[7:]}")


def start_server(port=0, **more):
    s = update_server.Server(folder.name, address="" if a.board else "127.0.0.1", port=port, udp_port=4343 if a.board else 0, log=requests.append, **more)
    return s


requests = []
folder, certs = tempfile.TemporaryDirectory(), tempfile.TemporaryDirectory()
pathlib.Path(folder.name, "mbedtls.emod").write_bytes(package("mbedtls"))
other = [f"{certs.name}/{n}" for n in ("cert.pem", "key.pem")]
subprocess.run(["openssl", "req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1", "-nodes", "-days", "3650", "-subj",
                "/CN=server.firmoire.test", "-addext", "subjectAltName=DNS:server.firmoire.test", "-out", other[0], "-keyout", other[1]],
               check=True, capture_output=True)
server = start_server()
proc = None
if a.elf:
    net = f"user,model=lan9118,guestfwd=tcp:10.0.2.100:4343-cmd:nc 127.0.0.1 {server.port}"
    proc = subprocess.Popen(["qemu-system-arm", "-M", a.machine, "-display", "none", "-monitor", "none", "-serial", "stdio", "-semihosting",
                             "-nic", net, "-kernel", a.elf], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    rx, tx = proc.stdout.fileno(), proc.stdin.fileno()
else:
    rx = tx = update.open_serial()
dev = update.Device(rx, tx, log.append, paced=a.board)


def trial():
    """New versions that run without any fault, but do nothing useful. Only the tasks themselves can notice."""
    log.clear()
    send("lwip-v2", {**now, LWIP: 2}, "library 7 v2 works")
    now[LWIP] = 2
    print("--- they come back after two attempts")
    late = "has not reported success in time"
    for name, blamed, *lines in (
            ("lwip-v3", "module 7 v3", f"wire: {late}", "that counts against library 7"),  # cannot send TCP
            ("wire-v4", "module 108 v4", f"wire: {late}"),                                 # hears nothing
            ("fetch-v4", "module 109 v4", "fetch: the certificate of the server is rejected", f"fetch: {late}")):
        send(name, now, *lines, f"loader: {blamed} marked bad")
        bad = {m[1] for t in log if (m := re.search(r"loader: (module \d+ v\d+) marked bad", t))}
        check(bad == {blamed}, f"nothing else is to blame: {bad}")
        check(sum(late in t for t in log) == 2, "two attempts")
        fetched("then")
    if a.protected:
        return
    print("--- a restart during the trial: wire can only prove itself after fetch was started, too")
    now[WIRE] = 5
    send("wire-v5", now, "task wire has 20000 ms to report success", restart=True)
    fetched("with the new wire")


now = {LWIP: 1, WIRE: 1, MBEDTLS: 1, FETCH: 1}


def replace():
    global server
    print("--- each of the four is replaced while the others go on")
    now[LWIP] = 2
    send("lwip-v2", now, "task wire ended", "wire: lwIP 2.2.1", "library 7 v2 works")
    check(not any("task fetch ended" in s for s in log), "fetch goes on")
    fetched("with the new lwIP")
    now[MBEDTLS] = 2
    send("mbedtls-v2", now, "task fetch ended", "library 2 v2 works")
    check(not any("task wire ended" in s for s in log), "wire goes on")
    fetched("with the new mbedTLS")
    send("wire-v2", now, "module 108 v2 marked bad", restart=True)  # crashes in the middle of its work
    fetched("after wire v2 crashed")
    send("fetch-v2", now, "fetch: has sent nonsense", "module 109 v2 marked bad", restart=True)
    check(not any(re.search("wire: .*stopped", s) for s in log), "wire survives nonsense from the other task")
    fetched("after nonsense from fetch v2")
    now[WIRE] = now[FETCH] = 3
    send("wire-v3", {**now, FETCH: 1})
    send("fetch-v3", now)
    fetched("with new versions of both tasks")

    print("--- the server")
    port = server.port
    server.close()
    log.clear()
    check(dev.wait("fetch: (no connection|the transfer broke off|no answer|TLS handshake failed|sending failed)", 60) is not None, "gone: noticed")
    server = start_server(port, cert=other[0], key=other[1])
    log.clear()
    check(dev.wait("fetch: the certificate of the server is rejected", 60) is not None, "another one with the same name is rejected")
    check(not any(re.match("fetch: /", s) for s in log), "and nothing is fetched from it")
    server.close()
    server = start_server(port)
    fetched("the right one is back")
    check(dev.status() == now and not any("boot" in s for s in log), "all four run")

    check(all(map(dev.remove, (WIRE, LWIP))) and dev.status() == {MBEDTLS: 2, FETCH: 3}, "wire and lwIP removed, fetch goes on")
    log.clear()
    check(dev.wait("fetch: (no connection|the transfer broke off|no answer|TLS handshake failed|nobody takes care of the network)", 60) is not None, "and notices it")
    check(all(map(dev.remove, (FETCH, MBEDTLS))) and dev.status() == {}, "everything removed")


try:
    check(dev.status() == {}, "no tasks at first")
    send("lwip-v1", {LWIP: 1})
    send("wire-v1", {LWIP: 1, WIRE: 1}, "wire: lwIP 2.2.0")
    send("mbedtls", {LWIP: 1, WIRE: 1, MBEDTLS: 1})
    send("fetch-v1", now)
    fetched("two files over TLS")
    check(any("/2-1.emod" in s for s in requests), "the server has sent them")

    trial() if a.trial else replace()
except update.UpdateError as e:
    check(False, str(e))
finally:
    if proc:
        proc.kill()
        proc.wait()
    server.close()
print(f"tls: {checks} checks, {failed} failed\n{'FAIL' if failed else 'PASS'}")
sys.exit(bool(failed))
