#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""Writes the PUBLIC test key's private number as C, for firmware/torture, which signs
packages on the device. Never point this at a real key: usage: test_key.py OUT.c"""
import pathlib
import subprocess
import sys

KEY = pathlib.Path(__file__).resolve().parent.parent / "keys/test_private.pem"
der = subprocess.run(["openssl", "ec", "-in", KEY, "-outform", "DER"], capture_output=True, check=True).stdout
assert der[2:7] == bytes.fromhex("0201010420"), "not a P-256 private key"  # version 1, 32-byte string
with open(sys.argv[1], "w") as f:
    f.write("extern const unsigned char test_key[32];\nconst unsigned char test_key[32] = {"
            + ",".join(map(str, der[7:39])) + "};\n")
