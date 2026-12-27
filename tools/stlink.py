# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""Finds the right ST-LINK if several boards are connected. Only reads: a debugger with another chip is left
alone. FIRMOIRE_CHIP=f746 (default) or f405; FIRMOIRE_STLINK=serial number chooses one by hand."""
import collections, functools, glob, os, re, subprocess, sys


Chip = collections.namedtuple("Chip", "target device")
CHIPS = {"f746": Chip("target/stm32f7x.cfg", 0x449), "f405": Chip("target/stm32f4x.cfg", 0x413)}


def chip_name():
    return os.environ.get("FIRMOIRE_CHIP", "f746")


def chip():
    return CHIPS[chip_name()]


def connected():
    """{serial number: [its serial ports]}"""
    if sys.platform == "darwin":
        text = subprocess.run(["ioreg", "-p", "IOUSB", "-l", "-w0"], capture_output=True, text=True, errors="replace").stdout
        found = {}
        for entry in re.split(r"\+-o ", text)[1:]:
            place, serial = re.match(r"STM32 STLink@(\w+)", entry), re.search(r'"USB Serial Number" = "(\w+)"', entry)
            if place and serial:
                found[serial[1]] = glob.glob(f"/dev/cu.usbmodem{place[1].strip('0')}[0-9]")  + \
                                   glob.glob(f"/dev/cu.usbmodem{place[1].strip('0')}[0-9][0-9]")
        return found
    return {m[1]: [os.path.realpath(p)] for p in glob.glob("/dev/serial/by-id/*STLink*")
            if (m := re.search(r"_(\w+)-if", p))}


@functools.cache
def find():
    """(serial number, serial port or None), or (None, None) if nothing is known about the connected debuggers"""
    boards = connected()
    chosen = os.environ.get("FIRMOIRE_STLINK")
    if chosen:
        return chosen, next(iter(boards.get(chosen, [])), None)
    if len(boards) > 1:
        def is_right(serial):
            r = subprocess.run(["openocd", "-f", "interface/stlink.cfg", "-c", f"adapter serial {serial}", "-c", "transport select hla_swd",
                                "-f", chip().target, "-c", "reset_config none", "-c", "init", "-c", "mdw 0xE0042000",
                                "-c", "shutdown"], capture_output=True, text=True, timeout=30)
            m = re.search(r"^0xe0042000: (\w+)", r.stdout + r.stderr, re.M)
            return bool(m) and int(m[1], 16) & 0xFFF == chip().device
        boards = {s: p for s, p in boards.items() if is_right(s)}
        if len(boards) != 1:
            sys.exit(f"found {len(boards)} boards with the chip {chip_name()}: choose the debugger with FIRMOIRE_STLINK=serial number")
    return next(((s, next(iter(p), None)) for s, p in boards.items()), (None, None))


def options():
    """For openocd, before the transport"""
    serial = find()[0]
    return ["-c", f"adapter serial {serial}"] if serial else []
