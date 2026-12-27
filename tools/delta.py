#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""Makes a small update from the package that a device has to a new one.

  delta.py OLD.emod NEW.emod OUT.edelta

The device rebuilds exactly NEW.emod, and only then checks its signature. Format: see
include/firmoire_delta.h."""
import struct, sys

LITERAL, COPY, SEEK, REPLACE = range(4)


def kept(package):
    """What the device has of an installed package: all but the signature, whatever its size."""
    image_size, = struct.unpack_from("<I", package, 16)
    relocs, = struct.unpack_from("<I", package, 36)
    return package[:64 + image_size + 4 * relocs]


def varint(n):
    out = bytearray()
    while n > 127:
        out.append(n & 127 | 128)
        n >>= 7
    return bytes(out + bytes([n]))


def zigzag(n):
    return n << 1 if n >= 0 else -n * 2 - 1


def extend(old, new, o, n):
    """How far old[o:] and new[n:] are similar: (score, length). Scattered differences are
    normal, because branch distances change when code moves."""
    score = best = length = 0
    for k in range(min(len(old) - o, len(new) - n)):
        score += 1 if old[o + k] == new[n + k] else -1.5
        if score > best:
            best, length = score, k + 1
        elif score < best - 24:
            break
    return best, length


def matches(old, new, seed=8):
    """[(new position, old position, length)]"""
    index = {}
    for i in range(0, len(old) - seed + 1, 2):
        index.setdefault(old[i:i + seed], []).append(i)
    found, n, shift = [], 0, 0
    while n < len(new):
        candidates = index.get(new[n:n + seed], [])[:60]
        if 0 <= n + shift < len(old):
            candidates = [n + shift] + candidates
        best = (0, 0, 0)
        for o in candidates:
            score, length = extend(old, new, o, n)
            best = max(best, (score + 6 * (o - n == shift), length, o))
        if best[0] >= 12:
            found.append((n, best[2], best[1]))
            shift = best[2] - n
            n += best[1]
        else:
            n += 1
    return found


def step(kind, length):
    return varint(length << 2 | kind)


def copy(old, new, o, n, length):
    """Copy steps with replaced bytes in between. Equal runs under 3 bytes are not worth a step."""
    out, k = b"", 0
    while k < length:
        run = k
        while run < length and old[o + run] == new[n + run]:
            run += 1
        if run > k:
            out += step(COPY, run - k)
            k = run
        end = k
        while end < length and old[o + end:o + end + 3] != new[n + end:n + end + 3]:
            end += 1
        if end > k:
            out += step(REPLACE, end - k) + new[n + k:n + end]
            k = end
    return out


def make(old_package, new):
    _, _, _, module, version = struct.unpack_from("<I2H2I", old_package)
    if old_package[:4] not in (b"EMO2", b"EMV2") or new[:4] != old_package[:4] or struct.unpack_from("<I", new, 8)[0] != module:
        raise ValueError("not two packages of the same module")
    old = kept(old_package)
    out = struct.pack("<4s4I", b"EDLT", module, version, struct.unpack_from("<I", old, 60)[0], len(new))
    at_new = at_old = 0
    for n, o, length in matches(old, new) + [(len(new), None, 0)]:
        if n > at_new:
            out += step(LITERAL, n - at_new) + new[at_new:n]
        if o is None:
            break
        if o != at_old:
            out += step(SEEK, zigzag(o - at_old))
        out += copy(old, new, o, n, length)
        at_new, at_old = n + length, o + length
    if apply(old_package, out) != new:
        raise AssertionError("the delta does not rebuild the package")
    return out


def apply(old_package, delta):
    old, out, p, at = kept(old_package), b"", 20, 0
    while p < len(delta):
        v = shift = 0
        while True:
            v |= (delta[p] & 127) << shift
            shift += 7
            p += 1
            if delta[p - 1] < 128:
                break
        kind, n = v & 3, v >> 2
        if kind == SEEK:
            at += n >> 1 if n % 2 == 0 else -(n >> 1) - 1
        elif kind == COPY:
            out += old[at:at + n]
            at += n
        else:
            out += delta[p:p + n]
            p += n
            at += n if kind == REPLACE else 0
    return out


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    old, new = (open(p, "rb").read() for p in sys.argv[1:3])
    delta = make(old, new)
    open(sys.argv[3], "wb").write(delta)
    print(f"{sys.argv[3]}: {len(delta)} bytes instead of {len(new)}")
