#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""Signing with tools/pack.py: keys, commands, ECDSA signatures in both notations, and failures. sign_test.py PACKAGE"""
import pathlib, random, shutil, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import pack

failed = 0


def check(good, what):
    global failed
    failed += not good
    print(("ok    " if good else "FAIL  ") + what)


def integer(n):
    b = n.to_bytes(n.bit_length() // 8 + 1, "big")
    return bytes([2, len(b)]) + b


rnd, wrong = random.Random(1), 0
for i in range(20000):
    r, s = (rnd.getrandbits(rnd.choice((8, 128, 248, 255, 256))) for _ in "rs")
    body = integer(r) + integer(s)
    der = bytes([0x30, len(body)]) + body
    wrong += pack.raw_ecdsa(der) != r.to_bytes(32, "big") + s.to_bytes(32, "big")
    wrong += pack.raw_ecdsa(der[:-1]) is not None or pack.raw_ecdsa(der + b"\0") is not None
    wrong += pack.raw_ecdsa(b"\x30" + rnd.randbytes(63)) is not None  # looks similar, must stay as it is
check(not wrong, "ECDSA signatures from other tools are converted, and nothing else is")

key = ROOT / "keys/test_private.pem"
with tempfile.TemporaryDirectory() as tmp:
    package = pathlib.Path(tmp) / "x.emod"
    shutil.copy(sys.argv[1], package)
    body = package.read_bytes()
    body = body[:pack.signed_size(body)]

    def sign(*options):
        r = subprocess.run([sys.executable, ROOT / "tools/pack.py", "sign", package, *options], capture_output=True, text=True)
        now = package.read_bytes()
        check(now.startswith(body), "the package itself is unchanged")
        return r.returncode, now[len(body):]

    def genuine(raw):
        der = b"".join(integer(int.from_bytes(raw[i:i + 32], "big")) for i in (0, 32))
        (pathlib.Path(tmp) / "sig").write_bytes(bytes([0x30, len(der)]) + der)
        return subprocess.run(["openssl", "dgst", "-sha256", "-prverify", key, "-signature", f"{tmp}/sig"], input=body, capture_output=True).returncode == 0

    code, end = sign("--key", key)
    check(code == 0 and len(end) == 64 and genuine(end), "signed with a key file")
    code, end = sign("--sign-command", f"openssl dgst -sha256 -sign '{key}'")
    check(code == 0 and len(end) == 64 and genuine(end), "signed by a command that knows the key")
    code, end = sign("--sign-command", f"'{sys.executable}' '{ROOT}/tests/signing/hmac_sign.py'")
    check(code == 0 and len(end) == 32, "signed with another scheme, of another size")
    before = end
    for what, command in ("fails", "cat >/dev/null; echo x; exit 3"), ("writes nothing", "cat >/dev/null"):
        code, end = sign("--sign-command", command)
        check(code != 0 and end == before, f"a command that {what}: an error, and the package stays as it was")
print("PASS" if not failed else "FAIL")
sys.exit(failed > 0)
