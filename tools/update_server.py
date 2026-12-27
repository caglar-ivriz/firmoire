#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""Offers the packages in a folder to devices on the local network (firmware/net).

  update_server.py FOLDER

Copy a package (*.emod) into the folder to publish it. Devices get the highest version of each
module, as a small difference if their version is in the folder too.

Devices ask by broadcast (UDP port 4343) where the server is, then connect with HTTPS:
  /modules.txt   lines with "module version from path"; from: 0 for a whole package, or the
                 version that the difference is for
The certificate below is the public TEST certificate: everybody has its key. The packages are
protected by their own signature in any case. A product needs its own (--cert, --key), and any
HTTPS server can offer the same files."""
import argparse, http.server, pathlib, re, socket, ssl, struct, subprocess, sys, tempfile, threading

import delta

ROOT = pathlib.Path(__file__).resolve().parent.parent
QUESTION, ANSWER = b"firmoire update server?", "firmoire update server {}"


def scan(folder):
    """{module: {version: package}}"""
    found = {}
    for path in sorted(pathlib.Path(folder).glob("*.emod")):
        data = path.read_bytes()
        if len(data) > 128 and data[:4] in (b"EMO2", b"EMV2"):
            module, version = struct.unpack_from("<2I", data, 8)
            found.setdefault(module, {})[version] = data
    return found


class Files:
    def __init__(self, folder):
        self.folder, self.deltas, self.lock = folder, {}, threading.Lock()

    def difference(self, old, new):
        with self.lock:
            if (old, new) not in self.deltas:
                self.deltas[old, new] = delta.make(old, new)
            return self.deltas[old, new]

    def get(self, path):
        """The content, or None"""
        found = scan(self.folder)
        if path == "/modules.txt":
            lines = []
            for module, versions in found.items():
                top = max(versions)
                lines.append(f"{module} {top} 0 /{module}-{top}.emod\n")
                for v in versions:
                    if v != top and len(self.difference(versions[v], versions[top])) < len(versions[top]):
                        lines.append(f"{module} {top} {v} /{module}-{v}-{top}.edelta\n")
            return "".join(lines).encode()
        if m := re.fullmatch(r"/(\d+)-(\d+)\.emod", path):
            return found.get(int(m[1]), {}).get(int(m[2]))
        if m := re.fullmatch(r"/(\d+)-(\d+)-(\d+)\.edelta", path):
            versions = found.get(int(m[1]), {})
            old, new = versions.get(int(m[2])), versions.get(int(m[3]))
            return self.difference(old, new) if old and new else None
        return None


def test_certificate(folder):
    """PEM file with the certificate and key from firmware/baremetal/certs.h"""
    text = (ROOT / "firmware/baremetal/certs.h").read_text()
    out = b""
    for name, kind in ("server_der", "x509"), ("server_key_der", "ec"):
        der = bytes(int(h, 16) for h in re.findall(r"0x(\w\w)", re.search(rf"{name}\[\] = {{(.*?)}}", text, re.S)[1]))
        out += subprocess.run(["openssl", kind, "-inform", "DER"], input=der, capture_output=True, check=True).stdout
    path = pathlib.Path(folder, "server.pem")
    path.write_bytes(out)
    return path


class Server:
    """port, udp_port: 0 for any. log: gets a line per request. address: only on this interface."""

    def __init__(self, folder, address="", port=4343, udp_port=4343, cert=None, key=None, log=print):
        files = Files(folder)

        class Handler(http.server.BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"
            timeout = 20

            def do_GET(self):
                data = files.get(self.path)
                log(f"{self.client_address[0]} {self.path} {'not found' if data is None else f'{len(data)} bytes'}")
                self.send_response(404 if data is None else 200)
                self.send_header("Content-Length", str(len(data or b"")))
                self.send_header("Connection", "close")
                self.end_headers()
                self.wfile.write(data or b"")

            def log_message(self, *args):
                pass

        class Https(http.server.ThreadingHTTPServer):
            daemon_threads = True

            def finish_request(self, request, client):  # in the thread of the connection
                request.settimeout(20)
                try:
                    with context.wrap_socket(request, server_side=True) as s:
                        self.RequestHandlerClass(s, client, self)
                except OSError as e:
                    log(f"{client[0]}: {e}")

        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        with tempfile.TemporaryDirectory() as tmp:
            context.load_cert_chain(cert or test_certificate(tmp), key)
        self.https = Https((address, port), Handler)
        self.port = self.https.server_address[1]
        self.udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.udp.bind((address, udp_port))
        self.udp_port = self.udp.getsockname()[1]
        for work in self.https.serve_forever, self.answer:
            threading.Thread(target=work, daemon=True).start()

    def answer(self):
        while True:
            try:
                data, sender = self.udp.recvfrom(100)
                if data == QUESTION:
                    self.udp.sendto(ANSWER.format(self.port).encode(), sender)
            except OSError:
                if self.udp.fileno() < 0:
                    return

    def close(self):
        self.https.shutdown()
        self.https.server_close()
        self.udp.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("folder")
    ap.add_argument("--port", type=int, default=4343, help="HTTPS port (default: %(default)s)")
    ap.add_argument("--cert", help="PEM, ECDSA P-256")
    ap.add_argument("--key")
    a = ap.parse_args()
    if not pathlib.Path(a.folder).is_dir():
        sys.exit(f"no such folder: {a.folder}")
    server = Server(a.folder, port=a.port, cert=a.cert, key=a.key, log=lambda s: print(s, flush=True))
    offer = ", ".join(f"module {m} v{max(v)}" for m, v in scan(a.folder).items())
    print(f"port {server.port}, offering {offer or 'nothing yet'}. Stop with Ctrl-C.", flush=True)
    try:
        threading.Event().wait()
    except KeyboardInterrupt:
        server.close()


if __name__ == "__main__":
    main()
