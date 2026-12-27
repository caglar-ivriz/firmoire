#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""The other half of hmac_check.c, for --sign-command: reads the bytes to sign, writes the signature."""
import hashlib, hmac, sys

key = b"an example key that all can read"
sys.stdout.buffer.write(hmac.new(key, hashlib.sha256(sys.stdin.buffer.read()).digest(), hashlib.sha256).digest())
