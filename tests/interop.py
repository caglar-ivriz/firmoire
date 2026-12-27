#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""The mbedTLS module against OpenSSL (Python's ssl) and LibreSSL (macOS), as client and
as server, with good, wrong and hostile peers. usage: interop.py ELF PACKAGE"""
import atexit, argparse, os, pathlib, random, re, select, socket, ssl, struct, subprocess, sys, tempfile, threading, time

ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument("elf")
ap.add_argument("package")
ap.add_argument("--machine", default="mps2-an385")
ap.add_argument("--mutations", type=int, default=150, help="connections with one damaged byte (default: %(default)s)")
ap.add_argument("--workers", type=int, default=4)
a = ap.parse_args()

HOST = "device.firmoire.test"
CLIENT, SERVER = 0, 1
CERT_REJECTED, CLOSE_NOTIFY, TRUNCATED = 0x2700, 0x7880, 0x7280
EXPIRED, WRONG_HOST, NOT_TRUSTED = 1, 4, 8
failures = checks = 0
tmp = tempfile.TemporaryDirectory()
T = pathlib.Path(tmp.name)


def check(good, what, detail=""):
    global failures, checks
    checks += 1
    failures += not good
    if not good or not what.startswith("damaged"):
        print(("ok    " if good else "FAIL  ") + what + (f": {detail}" if detail and not good else ""), flush=True)


# --- certificates ---
def openssl(*args):
    subprocess.run(["openssl", *map(str, args)], check=True, capture_output=True, cwd=T)


def certificate(name, issuer=None, san=None, ca=False, start=None, end=None):
    openssl("ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", f"{name}.key")
    if start:  # "req" takes dates only since OpenSSL 3.4, "ca" always did
        (T / "index").write_text("")
        (T / "ca.cnf").write_text("[ca]\ndefault_ca=d\n[d]\ndatabase=index\nserial=serial\nnew_certs_dir=.\ndefault_md=sha256\n"
                                  f"policy=p\n[p]\ncommonName=supplied\n[v3]\nsubjectAltName=DNS:{san}\n")
        openssl("req", "-new", "-key", f"{name}.key", "-subj", f"/CN={name}", "-out", f"{name}.csr")
        openssl("ca", "-batch", "-notext", "-config", "ca.cnf", "-rand_serial", "-extensions", "v3",
                "-cert", f"{issuer}.pem", "-keyfile", f"{issuer}.key", "-startdate", start, "-enddate", end,
                "-in", f"{name}.csr", "-out", f"{name}.pem")
        return
    ext = [f"basicConstraints=critical,CA:{'TRUE' if ca else 'FALSE'}"] + ([f"subjectAltName=DNS:{san}"] if san else [])
    cmd = ["req", "-x509", "-new", "-key", f"{name}.key", "-sha256", "-subj", f"/CN={name}", "-out", f"{name}.pem"]
    if issuer:
        cmd += ["-CA", f"{issuer}.pem", "-CAkey", f"{issuer}.key"]
    for e in ext:
        cmd += ["-addext", e]
    openssl(*cmd, "-days", "365")


def pem(name):
    return (T / f"{name}.pem").read_bytes() + b"\0"


def key(name):
    return (T / f"{name}.key").read_bytes() + b"\0"


certificate("ca", ca=True)
certificate("other", ca=True)
certificate("middle", "ca", ca=True)
certificate("server", "ca", HOST)
certificate("leaf", "middle", HOST)
certificate("expired", "ca", HOST, start="20200101000000Z", end="20210101000000Z")
certificate("client", "ca", "client.firmoire.test")
(T / "chain.pem").write_bytes((T / "leaf.pem").read_bytes() + (T / "middle.pem").read_bytes())
(T / "chain.key").write_bytes((T / "leaf.key").read_bytes())


# --- the device ---
class Device:
    def __init__(self, n):
        listener = socket.create_server(("127.0.0.1", 0))
        self.proc = subprocess.Popen(
            ["qemu-system-arm", "-M", a.machine, "-display", "none", "-monitor", "none", "-serial", "stdio",
             "-serial", f"tcp:127.0.0.1:{listener.getsockname()[1]}", "-kernel", a.elf,
             "-device", f"loader,file={a.package},addr=0x200000,force-raw=on"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        atexit.register(self.proc.kill)  # also if something fails before close()
        self.net, _ = listener.accept()
        self.net.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.console = b""
        self.log = []
        self.until("@ready")

    def until(self, word, idle=None, timeout=30):
        """Runs idle() repeatedly until a console line starts with the word."""
        end = time.time() + timeout
        fd = self.proc.stdout.fileno()
        while time.time() < end:
            if idle:
                idle()
            if fd in select.select([fd, self.net] if idle else [fd], [], [], 0.01)[0]:
                data = os.read(fd, 4096)
                if not data:
                    raise RuntimeError("the simulator ended")
                self.console += data
            while b"\n" in self.console:
                line, self.console = self.console.split(b"\n", 1)
                line = line.decode(errors="replace")
                self.log.append(line)
                if line.startswith(word):
                    return line
                if "FAULT" in line:
                    raise RuntimeError(line)
        raise RuntimeError(f"timeout waiting for {word}")

    def run(self, peer, role, size=0, host=HOST, ca="ca", cert=None, now=None):
        """One connection. Returns the numbers of the @done line."""
        parts = [host.encode() + b"\0", pem(ca) if ca else b"", pem(cert) if cert else b"", key(cert) if cert else b""]
        marker = random.getrandbits(32)
        order = struct.pack("<8I", role, size, int(now or time.time()), marker, *map(len, parts))
        self.log.clear()
        os.write(self.proc.stdin.fileno(), b"O" + order + b"".join(parts))
        self.net.sendall(struct.pack("<I", marker))
        self.until("@start")
        late = b""  # bytes of the last connection may still arrive: skip up to the marker
        while not late.endswith(struct.pack("<I", marker)):
            byte = self.net.recv(1)
            if not byte:
                raise RuntimeError("the simulator closed the network")
            late += byte
        ended, active, sent = False, time.time(), 0

        def step():
            nonlocal ended, active, sent
            data = self.net.recv(65536) if select.select([self.net], [], [], 0)[0] else b""
            answer = peer.step(data)
            if answer:
                self.net.sendall(answer)
                sent += len(answer)
            if data or answer:
                active = time.time()
            self.quiet = time.time() - active
            # A damaged length can leave both sides waiting: hang up, as a real one would.
            # Without damage a long silence only means that this computer is busy.
            peer.ended |= time.time() > active + (1.5 if getattr(peer, "damaged", None) else 15)
            if peer.ended and not ended:
                ended = True
                os.write(self.proc.stdin.fileno(), b"E" + struct.pack("<I", sent))
        line = self.until("@done", step)
        d = {k: int(v) for k, v in re.findall(r"(\w+) (-?\d+)", line)}
        assert d["leaked"] == 0, line
        return d

    def close(self):
        self.proc.kill()
        self.proc.wait()
        self.net.close()


# --- the other side ---
class OpenSSL:
    """Echoes as server. As client sends `data` and collects the echo."""

    def __init__(self, server, data=b"", hostname=None, close=True, damage=None, vanish_after=None, **context):
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER if server else ssl.PROTOCOL_TLS_CLIENT)
        ctx.maximum_version = context.get("max", ssl.TLSVersion.MAXIMUM_SUPPORTED)
        ctx.minimum_version = context.get("min", ssl.TLSVersion.TLSv1_2)
        if "cert" in context:
            ctx.load_cert_chain(T / f"{context['cert']}.pem", T / f"{context['cert']}.key")
        if "ciphers" in context:
            ctx.set_ciphers(context["ciphers"])
        if "ca" in context:
            ctx.load_verify_locations(T / f"{context['ca']}.pem")
            ctx.verify_mode = ssl.CERT_REQUIRED
        elif not server:
            ctx.check_hostname = False
            ctx.verify_mode = ssl.CERT_NONE
        self.i, self.o = ssl.MemoryBIO(), ssl.MemoryBIO()
        self.s = ctx.wrap_bio(self.i, self.o, server_side=server, server_hostname=hostname)
        self.server, self.data, self.close, self.damage, self.vanish_after = server, data, close, damage, vanish_after
        self.shaken = self.ended = False
        self.sent, self.got, self.error, self.total, self.cipher = 0, b"", None, 0, None

    def step(self, data):
        self.i.write(data)
        try:
            if not self.shaken:
                self.s.do_handshake()
                self.shaken, self.cipher = True, self.s.cipher()[0]
            if not self.server and self.sent < len(self.data):
                self.sent += self.s.write(self.data[self.sent:self.sent + 40000])
            while not self.ended:
                got = self.s.read(65536)
                if not got:  # close_notify
                    self.ended = True
                    break
                if self.server:
                    self.s.write(got)
                self.got += got
                if not self.server and len(self.got) >= len(self.data):
                    break
            if not self.server and self.sent == len(self.data) == len(self.got) and not self.ended:
                self.ended = True
                if self.close:
                    self.s.unwrap()
        except ssl.SSLWantReadError:
            pass
        except (ssl.SSLZeroReturnError, ssl.SSLEOFError):
            self.ended = True
        except ssl.SSLError as e:
            self.error, self.ended = e.reason or str(e), True
        out = self.o.read()
        if self.vanish_after is not None and self.total + len(out) >= self.vanish_after:
            out, self.ended = out[:self.vanish_after - self.total], True
        if self.damage is not None and self.total <= self.damage < self.total + len(out):
            at = self.damage - self.total
            start = 0  # of the TLS record that contains this byte
            while start + 5 + int.from_bytes(out[start + 3:start + 5], "big") <= at:
                start += 5 + int.from_bytes(out[start + 3:start + 5], "big")
            self.damaged = "version" if at - start in (1, 2) else "yes"
            out = out[:at] + bytes([out[at] ^ self.flip]) + out[at + 1:]
        self.total += len(out)
        return out
    flip, damaged = 1, None


class Raw:
    """Sends fixed bytes, then hangs up."""
    def __init__(self, data):
        self.data, self.ended = data, False

    def step(self, _):
        self.ended, out, self.data = True, self.data, b""
        return out


class Program:
    """A command-line TLS program behind a TCP socket."""
    def __init__(self, sock):
        self.sock, self.ended = sock, False
        sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)

    def step(self, data):
        try:
            if data:
                self.sock.sendall(data)
            if select.select([self.sock], [], [], 0)[0]:
                out = self.sock.recv(65536)
                self.ended |= not out
                return out
        except OSError:
            self.ended = True
        return b""


pattern = bytes((i * 31 + (i >> 8)) & 0xFF for i in range(200000))


def functional(dev):
    def connect(what, peer, expect, **kw):
        d = dev.run(peer, **kw)
        good = all(d[k] == v if v is not True else d[k] != 0 for k, v in expect.items())
        check(good, what, f"{d}, peer: {getattr(peer, 'error', None)}, log {dev.log}")
        return d

    # The device as client
    peer = OpenSSL(True, cert="server", max=ssl.TLSVersion.TLSv1_2)
    connect("client: 100 KB there and back", peer, dict(handshake=0, flags=0, result=0, echoed=100000), role=CLIENT, size=100000)
    check(peer.cipher.startswith("ECDHE-ECDSA-AES"), f"cipher {peer.cipher}")
    connect("client: server that prefers TLS 1.3", OpenSSL(True, cert="server"),
            dict(handshake=0, result=0, echoed=5000), role=CLIENT, size=5000)
    connect("client: certificate chain with an intermediate CA", OpenSSL(True, cert="chain"),
            dict(handshake=0, flags=0, result=0, echoed=10), role=CLIENT, size=10)
    for suite in ("ECDHE-ECDSA-AES128-GCM-SHA256",):
        connect(f"client: {suite}", OpenSSL(True, cert="server", max=ssl.TLSVersion.TLSv1_2, ciphers=suite),
                dict(handshake=0, echoed=10), role=CLIENT, size=10)
    connect("client: wrong host name", OpenSSL(True, cert="server"),
            dict(handshake=CERT_REJECTED, flags=WRONG_HOST), role=CLIENT, host="other.firmoire.test")
    connect("client: untrusted CA", OpenSSL(True, cert="server"),
            dict(handshake=CERT_REJECTED, flags=NOT_TRUSTED), role=CLIENT, ca="other")
    connect("client: expired certificate", OpenSSL(True, cert="expired"),
            dict(handshake=CERT_REJECTED, flags=EXPIRED), role=CLIENT)
    connect("client: missing intermediate certificate", OpenSSL(True, cert="leaf"),
            dict(handshake=CERT_REJECTED, flags=NOT_TRUSTED), role=CLIENT)
    connect("client: server insists on TLS 1.3", OpenSSL(True, cert="server", min=ssl.TLSVersion.TLSv1_3),
            dict(handshake=True, echoed=0), role=CLIENT)
    connect("client: no common cipher", OpenSSL(True, cert="server", max=ssl.TLSVersion.TLSv1_2, ciphers="ECDHE-ECDSA-CHACHA20-POLY1305"),
            dict(handshake=True, echoed=0), role=CLIENT)
    connect("client: with a client certificate", OpenSSL(True, cert="server", ca="ca"),
            dict(handshake=0, result=0, echoed=1000), role=CLIENT, size=1000, cert="client")
    peer = OpenSSL(True, cert="server", ca="ca", max=ssl.TLSVersion.TLSv1_2)
    connect("client: server wants a certificate, none given", peer, dict(echoed=0), role=CLIENT, size=1000)
    check(not peer.shaken, "        and the server refuses")

    # The device as server
    for size in (1, 16384, 100000):
        peer = OpenSSL(False, pattern[:size], hostname=HOST, ca="ca")
        connect(f"server: {size} bytes there and back", peer, dict(handshake=0, result=CLOSE_NOTIFY, echoed=size), role=SERVER, ca=None, cert="server")
        check(peer.got == pattern[:size], "        and they are the same")
    peer = OpenSSL(False, b"x", hostname="other.firmoire.test", ca="ca")
    connect("server: client expects another name", peer, dict(echoed=0), role=SERVER, ca=None, cert="server")
    check(not peer.shaken, "        and the client refuses")
    connect("server: verified client certificate", OpenSSL(False, b"x" * 500, hostname=HOST, ca="ca", cert="client"),
            dict(handshake=0, flags=0, echoed=500), role=SERVER, cert="server")
    connect("server: client certificate missing", OpenSSL(False, b"x", hostname=HOST, ca="ca"),
            dict(handshake=True, echoed=0), role=SERVER, cert="server")
    connect("server: client certificate from another CA", OpenSSL(False, b"x", hostname=HOST, ca="ca", cert="other"),
            dict(handshake=CERT_REJECTED, echoed=0), role=SERVER, cert="server")
    connect("server: client insists on TLS 1.3", OpenSSL(False, b"x", hostname=HOST, ca="ca", min=ssl.TLSVersion.TLSv1_3),
            dict(handshake=True, echoed=0), role=SERVER, ca=None, cert="server")
    connect("server: connection ends without close_notify", OpenSSL(False, b"x" * 100, hostname=HOST, ca="ca", close=False),
            dict(handshake=0, result=TRUNCATED, echoed=100), role=SERVER, ca=None, cert="server")
    for name, data in {"nothing": b"", "HTTP": b"GET / HTTP/1.1\r\n\r\n", "a huge record": b"\x16\x03\x03\xff\xff" + b"A" * 70000,
                       "an endless handshake message": b"\x16\x03\x03\x40\x00\x01\xff\xff\xff" + b"A" * 60000,
                       "random bytes": random.Random(1).randbytes(20000)}.items():
        for role in (CLIENT, SERVER):
            connect(f"{['client', 'server'][role]}: peer sends {name}", Raw(data), dict(handshake=True, echoed=0),
                    role=role, ca="ca" if role == CLIENT else None, cert=None if role == CLIENT else "server")
    for at in (3, 60, 400, 600):
        connect(f"client: server vanishes after {at} bytes", OpenSSL(True, cert="server", max=ssl.TLSVersion.TLSv1_2, vanish_after=at),
                dict(handshake=True, echoed=0), role=CLIENT, size=1000)

    # A second implementation, if this computer has it
    exe = "/usr/bin/openssl"
    if not os.path.exists(exe) or b"LibreSSL" not in subprocess.run([exe, "version"], capture_output=True).stdout:
        print("skip  LibreSSL: not found")
        return
    with socket.create_server(("127.0.0.1", 0)) as free:
        port = free.getsockname()[1]
    p = subprocess.Popen([exe, "s_server", "-accept", str(port), "-cert", "server.pem", "-key", "server.key", "-tls1_2", "-quiet"],
                         cwd=T, bufsize=0, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    threading.Thread(target=lambda: [p.stdin.write(x) for x in iter(lambda: os.read(p.stdout.fileno(), 65536), b"")], daemon=True).start()
    for _ in range(100):
        try:
            sock = socket.create_connection(("127.0.0.1", port))
            break
        except OSError:
            time.sleep(0.05)
    connect("client: LibreSSL server", Program(sock), dict(handshake=0, flags=0, result=0, echoed=2000), role=CLIENT, size=2000)
    p.kill()
    with socket.create_server(("127.0.0.1", 0)) as listener:
        p = subprocess.Popen([exe, "s_client", "-connect", f"127.0.0.1:{listener.getsockname()[1]}", "-servername", HOST, "-CAfile", "ca.pem",
                              "-tls1_2", "-quiet", "-verify_return_error"], cwd=T, bufsize=0, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        sock, _ = listener.accept()
        p.stdin.write(pattern[:3000])
        got = b""

        def collect():
            nonlocal got
            while len(got) < 3000 and (x := os.read(p.stdout.fileno(), 4096)):
                got += x
            p.kill()
        threading.Thread(target=collect, daemon=True).start()
        connect("server: LibreSSL client", Program(sock), dict(handshake=0, echoed=3000), role=SERVER, ca=None, cert="server")
        check(got == pattern[:3000], "        and it got the same bytes back")


def damaged(dev, seeds):
    """One flipped bit anywhere before the end of the data. The device must notice it, and
    never crash or leak memory. Exception: TLS 1.2 does not protect the version field in the
    header of unencrypted records. The pattern check in the firmware reports result 1."""
    unnoticed = 0
    for seed in seeds:
        rng = random.Random(seed)
        role = rng.randrange(2)
        if role == CLIENT:
            peer = OpenSSL(True, cert="server", max=ssl.TLSVersion.TLSv1_2)
        else:
            peer = OpenSSL(False, pattern[:300], hostname=HOST, ca="ca", max=ssl.TLSVersion.TLSv1_2)
        peer.damage, peer.flip = rng.randrange(1050 if role == CLIENT else 640), 1 << rng.randrange(8)
        d = dev.run(peer, role=role, size=300, ca="ca" if role == CLIENT else None, cert=None if role == CLIENT else "server")
        complete = d["echoed"] == 300 and d["handshake"] == 0
        unnoticed += complete
        check(peer.damaged and d["result"] != 1 and (not complete or peer.damaged == "version"),
              f"damaged connection {seed}", f"{d}, byte {peer.damage} of {peer.total}, {peer.damaged}, peer: {getattr(peer, 'error', None)}, {dev.quiet:.1f} s quiet")
    return unnoticed


start = time.time()
results = []


def worker(n):
    dev = None
    try:
        dev = Device(n)
        if n == 0:
            functional(dev)
        else:
            results.append(damaged(dev, range(n, a.mutations + 1, a.workers - 1)))
    except Exception as e:
        check(False, f"worker {n}", f"{type(e).__name__}: {e}; log: {dev and dev.log[-8:]}")
    finally:
        if dev:
            dev.close()


threads = [threading.Thread(target=worker, args=(n,)) for n in range(a.workers)]
for t in threads:
    t.daemon = True
    t.start()
for t in threads:
    t.join()
print(f"damaged connections: {a.mutations}, noticed: all but {sum(results)}, where only an unprotected version field changed")
print(f"interop: {checks} checks, {failures} failed, {time.time() - start:.0f} s\n{'FAIL' if failures else 'PASS'}")
sys.exit(bool(failures))
