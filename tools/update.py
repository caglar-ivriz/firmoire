#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""Update modules on a running device over its serial port (firmware/live).

  update.py status              show the running versions
  update.py send PACKAGE...     install packages and check that they really run
  update.py remove ID...        stop and remove modules, if the firmware allows it (firmware/tasks)
  With --old PACKAGE...: if the device runs one of these versions, send only the difference
"""
import argparse, glob, os, re, select, struct, sys, termios, time, zlib
import delta

BLOCK = 1024
STUCK = ("no answer from the device. Is firmware/live running? If so, the serial bridge may be stuck: "
         "run 'tools/board.py usb-reset' or replug the USB cable")


class UpdateError(Exception):
    pass


def open_serial(port=None):
    ports = [port] if port else glob.glob("/dev/cu.usbmodem*") + glob.glob("/dev/ttyACM*")
    if len(ports) > 1:
        import stlink  # other boards are connected as well
        ports = [stlink.find()[1]] if stlink.find()[1] else ports
    if len(ports) != 1:
        raise UpdateError(f"serial port: found {ports or 'none'}, choose one with --port")
    fd = os.open(ports[0], os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    a = termios.tcgetattr(fd)
    a[0] = a[1] = a[3] = 0
    a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
    a[4] = a[5] = termios.B115200
    termios.tcsetattr(fd, termios.TCSANOW, a)
    termios.tcflush(fd, termios.TCIOFLUSH)
    return fd


def contents(package):
    """What the module was made from, such as "Mbed TLS 3.6.8", or "": MODULE_CONTAINS() in include/firmoire_abi.h"""
    relocs, entry = struct.unpack_from("<2I", package, 36)
    m = re.compile(rb"@\(#\)([ -~]{1,31})\0").match(package, 64 + 4 * relocs + entry + 12)
    return m[1].decode() if m else ""


def named(module, version, what):
    return f"module {module} v{version}" + (f" ({what})" if what else "")


class Device:
    """rx, tx: file descriptors. damage: test hook, changes the bytes about to be sent.
    paced: for the board's serial port, see raw()."""

    def __init__(self, rx, tx, log=lambda line: None, damage=lambda data: data, paced=True):
        self.rx, self.tx, self.log, self.damage = rx, tx, log, damage
        self.paced = paced
        self.buf = b""
        self.resent = 0
        self.sent = 0  # size of the last package or delta

    def line(self, timeout):
        """Next complete line, or None."""
        end = time.time() + timeout
        while b"\n" not in self.buf:
            left = end - time.time()
            if left <= 0 or not select.select([self.rx], [], [], left)[0]:
                return None
            data = os.read(self.rx, 4096)
            if not data:
                raise UpdateError("connection closed")
            self.buf += data
        line, self.buf = self.buf.split(b"\n", 1)
        line = line.decode(errors="replace").strip("\r")
        if not line.startswith("@"):
            self.log(line)
        return line

    def wait(self, pattern, timeout):
        end = time.time() + timeout
        while (left := end - time.time()) > 0:
            line = self.line(left)
            if line and (m := re.fullmatch(pattern, line)):
                return m
        return None

    def raw(self, data):
        """The serial bridge of the ST-LINK (firmware V2J27) stops for good after a USB
        packet whose length is a multiple of 8. So send odd-sized pieces, with pauses
        that keep the computer from joining them."""
        end = time.time() + 5 + len(data) / 5000
        while data:
            n = min(63, len(data)) if self.paced else len(data)
            n -= self.paced and n % 8 == 0
            try:
                n = os.write(self.tx, data[:n])
            except BlockingIOError:
                if time.time() > end:
                    raise UpdateError(STUCK)
                n = 0
            data = data[n:]
            if self.paced:
                time.sleep(max(n, 10) / 10000)  # the line carries 11520 bytes/s

    def frame(self, kind, offset=0, data=b""):
        f = struct.pack("<2s2BHI", b"\xE5\x4D", ord(kind), 0, len(data), offset) + data
        self.raw(self.damage(f + struct.pack("<I", zlib.crc32(f))))

    def ask(self, pattern, *frame, timeout=0.5, tries=20):
        """Send a frame until something matching the pattern comes back."""
        for i in range(tries):
            if i:
                self.resent += 1
                while self.line(0.05) is not None:
                    pass  # late answers
            self.frame(*frame)
            m = self.wait(pattern + r"|@bad", timeout)
            if m and m.group() != "@bad":
                return m
        raise UpdateError(STUCK)

    def status(self):
        """{module id: version}"""
        for _ in range(20):
            running, self.contents = {}, {}
            line = self.ask(r"@module (\d+) (\d+)(?: .*)?|@end", "Q").group()
            while line and line.startswith("@module "):
                _, module, version, what = (line + " ").split(" ", 3)
                running[int(module)], self.contents[int(module)] = int(version), what.strip()
                line = getattr(self.wait(r"@.*", 1.5), "group", lambda: None)()
            if line == "@end":
                return running
        raise UpdateError("no complete status from the device")

    def remove(self, module):
        """False if the device refuses."""
        return self.ask("@removed|@refused remove", "R", module, timeout=70, tries=3).group() == "@removed"

    def send(self, package, progress=lambda done, total: None):
        """Returns "installed" or the reason for the refusal. The device restarts itself."""
        at = r"@at (\d+)|@refused.*"
        size, end = len(package), time.time() + 60 + len(package) / 1000
        self.sent = size
        self.complete = False
        m = self.ask(at, "S", size)
        while time.time() < end:
            if m.group(1) is None:
                return m.group()[1:]
            offset = int(m.group(1))
            progress(offset, size)
            if offset < size:
                # After a repetition there is one answer too many. "@at offset" is always such an
                # old one: taking it for the current one would send every later block twice.
                m = self.ask(rf"@at (?!{offset}$)(\d+)|@refused.*", "D", offset, package[offset:offset + BLOCK])
                continue
            m = self.ask(at + r"|@installed|@ready", "E", size, timeout=15)
            if m.group() == "@installed":
                return "installed"
            if m.group() == "@ready" or m.group(1) == "0":  # @ready: it was reset, no other answer will come
                self.complete = True  # perhaps installed, but the answer was lost
                m = self.ask(at, "S", size)  # the device restarted or lost its place
        raise UpdateError("the line is too unreliable")

    def update(self, package, progress=lambda done, total: None, old=()):
        """Send a package, as a delta if one of the old packages runs. Returns (result, versions
        running afterwards)."""
        result = "refused delta"
        running = self.status() if old else {}
        for o in old:
            module, version = struct.unpack_from("<2I", o, 8)
            if running.get(module) == version and o[8:12] == package[8:12]:
                small = delta.make(o, package)
                if len(small) < len(package):
                    result = self.send(small, progress)
                break
        if result == "refused delta":  # or none was sent
            result = self.send(package, progress)
        if result == "installed" and not self.wait("@ready", 90):
            raise UpdateError("the device did not come back after the update")
        running = self.status()
        module, version = struct.unpack_from("<2I", package, 8)
        if result == "refused not newer" and self.complete and running.get(module) == version:
            result = "installed"  # by the first attempt, whose answer was lost
        return result, running


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", choices=["status", "send", "remove"])
    ap.add_argument("packages", nargs="*", metavar="PACKAGE_OR_ID")
    ap.add_argument("--old", nargs="+", default=[], metavar="PACKAGE", help="packages the device may have now")
    ap.add_argument("--port", help="serial port (default: the only one, or the one of the chip in FIRMOIRE_CHIP, f746 if not set)")
    ap.add_argument("--quiet", action="store_true", help="do not show the device's log")
    a = ap.parse_args()
    fd = open_serial(a.port)
    dev = Device(fd, fd, (lambda s: None) if a.quiet else (lambda s: print("  |", s)))
    failed = False
    old = [open(path, "rb").read() for path in a.old]
    for module in a.packages if a.command == "remove" else []:
        good = dev.remove(int(module))
        failed |= not good
        print(f"module {module}: {'removed' if good else 'refused'}")
    for path in a.packages if a.command == "send" else []:
        with open(path, "rb") as f:
            package = f.read()
        if len(package) < 64 or package[:4] not in (b"EMO2", b"EMV2"):
            sys.exit(f"{path} is not a package")
        module, version = struct.unpack_from("<2I", package, 8)
        start = time.time()

        def progress(done, total):
            if sys.stdout.isatty():
                print(f"\r{path}: {100 * done // total} %", end="\n" if done == total else "", flush=True)
        result, running = dev.update(package, progress, old)
        now = running.get(module)
        if result == "installed":
            result = "runs" if now == version else "was installed but failed to start, rolled back"
        elif now == version:
            result = "runs already"
        good = result.startswith("runs")
        failed |= not good
        print(f"{path}: {named(module, version, contents(package))} {result} ({dev.sent} bytes sent, {time.time() - start:.1f} s)"
              + ("" if good else f"; running: {f'v{now}' if now is not None else 'none'}"))
    running = dev.status()
    print("running: " + (", ".join(named(m, v, dev.contents[m]) for m, v in sorted(running.items())) or "no modules"))
    sys.exit(failed)


if __name__ == "__main__":
    try:
        main()
    except UpdateError as e:
        sys.exit(f"error: {e}")
