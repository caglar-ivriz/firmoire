#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""STM32F746G-DISCO or ST25DV-DISCOVERY (STM32F405) over its ST-LINK USB port.

  info                     identify the chip (writes nothing)
  backup                   save the internal flash to backups/ (writes nothing)
  backup-qspi --overwrite  save the external flash too (replaces the internal firmware
                           with a reader; writes nothing to the external flash)
  run FIRMWARE --overwrite flash a test firmware and check its serial output
  torture FIRMWARE --overwrite   run the torture firmware, which resets at random times
  flash FIRMWARE --overwrite     write a firmware and start it, for tools/update.py
  screen FIRMWARE OUT.png        save what the running firmware shows
  touch FIRMWARE X Y       touch the screen of the running firmware/screen, without a finger
  usb-reset                revive a stuck ST-LINK, like replugging the cable (writes nothing)
  restore --overwrite      write the backup of this board back

Which board: from the path of the firmware (build/stm32f405/...), otherwise FIRMOIRE_CHIP=f746 (default)
or f405. Whatever writes refuses to work unless the chip is the right one and a backup of this very
chip exists.
"""
import argparse, collections, ctypes, ctypes.util, hashlib, os, pathlib, re, select, struct, subprocess, sys, tempfile, time, zlib

import stlink, update

ROOT = pathlib.Path(__file__).resolve().parent.parent
BACKUPS = ROOT / "backups"
FLASH, FLASH_SIZE = 0x08000000, 0x100000
Chip = collections.namedtuple("Chip", "name uid size writable registry noinit")
CHIPS = {  # writable: boot stub, firmware
    "f746": Chip("stm32f746", 0x1FF0F420, 0x1FF0F442, [(0x08000000, 0x08008000), (0x08020000, 0x08040000)],
                 "0x08008000 0x10000", 0x20008000),
    "f405": Chip("stm32f405", 0x1FFF7A10, 0x1FFF7A22, [(0x08000000, 0x08004000), (0x08010000, 0x08040000)],
                 "0x08004000 0x8000", 0x10008000),
}


def openocd(*commands, timeout=180, tries=1):
    cmd = ["openocd", "-f", "interface/stlink.cfg", *stlink.options(), "-c", "transport select hla_swd", "-f", stlink.chip().target,
           # The chip's own system reset. The ST-LINK's reset pin can stop working after an interrupted
           # run; OpenOCD does not notice, and new firmware is written but never started.
           "-c", "reset_config none"]
    for c in commands:
        cmd += ["-c", c]
    for _ in range(tries):
        r = subprocess.run(cmd + ["-c", "shutdown"], capture_output=True, text=True, timeout=timeout)
        if not r.returncode:
            break
    if r.returncode:
        sys.exit(f"openocd failed:\n{r.stdout}{r.stderr}")
    return r.stdout + r.stderr


def word(log, addr):
    m = re.search(rf"^0x{addr:08x}: ((?:[0-9a-f]+ ?)+)", log, re.M)
    if not m:
        sys.exit(f"cannot read {addr:#x} from the chip:\n{log}")
    return m.group(1).split()


def identify():
    # Only reads, so it may be repeated: firmware that keeps resetting itself disturbs it.
    log = openocd("init", "halt", "mdw 0xE0042000", f"mdh {CHIP.size:#x}", f"mdw {CHIP.uid:#x} 3", "resume", tries=8)
    device = int(word(log, 0xE0042000)[0], 16) & 0xFFF
    kbytes = int(word(log, CHIP.size)[0], 16)
    uid = "".join(word(log, CHIP.uid))
    print(f"chip: device id {device:#x}, {kbytes} KB flash, unique id {uid}")
    if device != stlink.chip().device or kbytes != 1024:
        sys.exit(f"this is not an {CHIP.name.upper()} with 1 MB of flash: stopping, nothing was written")
    return BACKUPS / f"{CHIP.name}-{uid}.bin"


def backup(path):
    if path.exists():
        print(f"backup exists already, left alone: {path}")
        return
    BACKUPS.mkdir(exist_ok=True)
    part = path.with_suffix(".part")
    openocd("init", "reset halt", f"dump_image {{{part}}} {FLASH:#x} {FLASH_SIZE:#x}",
            f"verify_image {{{part}}} {FLASH:#x} bin", "reset run")
    data = part.read_bytes()
    if len(data) != FLASH_SIZE:
        sys.exit(f"backup has the wrong size: {len(data)} bytes")
    part.rename(path)
    print(f"saved and verified: {path}\nsha256 {hashlib.sha256(data).hexdigest()}")


def backup_qspi(a):
    if stlink.chip_name() != "f746":
        sys.exit("only the STM32F746G-DISCO has this flash")
    path = identify()
    path = path.with_name(path.stem + "-qspi.bin")
    if path.exists():
        sys.exit(f"backup exists already, left alone: {path}")
    a.firmware, a.port, a.quiet = ROOT / "build/stm32f746/qspi.elf", None, True
    fd, out, end = launch(a), "", time.time() + 60
    while "=== EXIT" not in out and time.time() < end:
        out = read(fd, out)
    os.close(fd)
    crc = re.search(r"crc 0x([0-9a-f]+)", out)
    if "=== EXIT 0" not in out or not crc:
        sys.exit(f"the reader failed:\n{out}")
    part = path.with_suffix(".part")
    openocd("init", f"dump_image {{{part}}} 0x90000000 0x1000000", timeout=600)
    data = part.read_bytes()
    if len(data) != 1 << 24 or zlib.crc32(data) != int(crc.group(1), 16):
        sys.exit("the copy does not match the checksum from the chip")
    part.rename(path)
    print(f"saved, checksum matches: {path}\nsha256 {hashlib.sha256(data).hexdigest()}")


def require_backup(path, overwrite):
    if not path.exists() or path.stat().st_size != FLASH_SIZE:
        sys.exit(f"no complete backup of this board ({path}): run 'backup' first")
    if not overwrite:
        sys.exit("this erases what is on the board: add --overwrite to confirm")


def check_segments(path):
    """The firmware may only contain the boot stub and its own sectors."""
    b = pathlib.Path(path).read_bytes()
    phoff, = struct.unpack_from("<I", b, 28)
    size, count = struct.unpack_from("<HH", b, 42)
    for i in range(count):
        kind, _, _, paddr, filesz = struct.unpack_from("<5I", b, phoff + i * size)
        if kind == 1 and filesz and not any(lo <= paddr and paddr + filesz <= hi for lo, hi in CHIP.writable):
            sys.exit(f"{path} would write {paddr:#x}+{filesz:#x}, outside the firmware area")


def launch(a):
    check_segments(a.firmware)
    path = identify()
    require_backup(path, a.overwrite)
    if "stm32f746-qspi" in str(a.firmware) and not path.with_name(path.stem + "-qspi.bin").exists():
        sys.exit("this firmware writes to the external flash: run 'backup-qspi' first")
    try:
        fd = update.open_serial(a.port)
    except update.UpdateError as e:
        sys.exit(str(e))
    openocd("init", "reset halt", tries=8)  # firmware that keeps resetting itself may disturb it
    # Start from an empty registry and cleared .noinit, like a fresh board, unless told otherwise.
    fresh = [] if getattr(a, "keep_modules", False) else [f"flash erase_address {CHIP.registry}", f"mww {CHIP.noinit:#x} 0 0x2000"]
    openocd("init", "reset halt", f"flash write_image erase {{{a.firmware}}}", f"verify_image {{{a.firmware}}}",
            *fresh,
            # Not "reset run": OpenOCD fails if the firmware resets itself right away.
            "reset halt", "resume")
    return fd


def read(fd, out):
    if select.select([fd], [], [], 0.2)[0]:
        text = os.read(fd, 4096).decode(errors="replace").replace("\r", "")
        if not a.quiet:
            print(text, end="", flush=True)
        out += text
    return out


def usb_reset():
    """After an interrupted run the ST-LINK may stop passing on serial input and reset pin pulses."""
    name = ctypes.util.find_library("usb-1.0") or "/opt/homebrew/lib/libusb-1.0.dylib"
    try:
        usb = ctypes.CDLL(name)  # OpenOCD needs it too
    except OSError:
        sys.exit("libusb not found: unplug the USB cable and plug it in again")
    void = ctypes.c_void_p
    usb.libusb_get_device_list.argtypes = [void, ctypes.POINTER(ctypes.POINTER(void))]
    usb.libusb_get_device_list.restype = ctypes.c_ssize_t
    usb.libusb_get_device_descriptor.argtypes = [void, ctypes.c_char_p]
    usb.libusb_open.argtypes = [void, ctypes.POINTER(void)]
    usb.libusb_get_string_descriptor_ascii.argtypes = [void, ctypes.c_uint8, ctypes.c_char_p, ctypes.c_int]
    usb.libusb_close.argtypes = usb.libusb_reset_device.argtypes = [void]
    wanted = stlink.find()[0]
    if usb.libusb_init(None):
        sys.exit("libusb does not start")
    devices, device = ctypes.POINTER(void)(), None
    for i in range(usb.libusb_get_device_list(None, ctypes.byref(devices))):
        head, serial, handle = ctypes.create_string_buffer(18), ctypes.create_string_buffer(64), void()
        if usb.libusb_get_device_descriptor(devices[i], head) or struct.unpack_from("<2H", head, 8) != (0x0483, 0x374B):
            continue
        if usb.libusb_open(devices[i], ctypes.byref(handle)):
            continue
        usb.libusb_get_string_descriptor_ascii(handle, head.raw[16], serial, 64)
        if serial.value.decode(errors="replace") == wanted:
            device = handle
            break
        usb.libusb_close(handle)
    if not device:
        sys.exit("no ST-LINK/V2-1 found, or no permission to open it")
    result = usb.libusb_reset_device(device)
    if result not in (0, -5):  # -5: it came back as a new device
        sys.exit(f"USB reset failed ({result}): unplug the USB cable and plug it in again")
    time.sleep(3)  # until the serial port is back
    print("ST-LINK reset")


def torture(a):
    """The firmware lets the watchdog reset the chip at random moments; this only listens. The ST-LINK
    is no help: its reset pin can stop working unnoticed, and a reset requested by the debugger does
    not get through while the internal flash is erased."""
    fd = launch(a)
    out, resets, end = "", [], time.time() + 60 + 6 * a.resets
    while len(resets) < a.resets and "=== EXIT" not in out and time.time() < end:
        out = read(fd, out)
        resets = re.findall(r"torture: reset by the watchdog, (inside|between)", out)
    os.close(fd)
    seen = re.findall(r"torture: boot (\d+) runs v(\d+), (\d+) updates finished", out)
    boots, version, updates = seen[-1] if seen else (0, 0, 0)
    cut = resets.count("inside")
    print(f"\n{len(resets)} random resets, {cut} of them inside an update; "
          f"{boots} boots, {updates} updates finished, last version v{version}")
    bad = re.findall(r".*(?:VIOLATION|FAULT|rejected|removed|write failed).*", out)
    failed = len(resets) < a.resets or "=== EXIT" in out or not int(updates)
    if a.resets >= 20 and cut < a.resets // 10:
        failed = True
        print("too few resets inside an update")
    print("\n".join(["notable lines:"] + bad[:20]) if bad else "no faults, rejections or lost images logged")
    print("FAIL" if failed else "PASS")
    sys.exit(failed)


def run(a):
    fd = launch(a)
    out, end, code = "", time.time() + a.timeout, None
    while code is None and time.time() < end:
        out = read(fd, out)
        m = re.search(r"=== EXIT (\d) ===", out)
        code = m and int(m.group(1))
    os.close(fd)
    errors = [f"no result after {a.timeout:g} s"] if code is None else [f"exit code {code}"] if code else []
    if a.expect:
        sys.path.insert(0, str(ROOT / "tools"))
        import expect
        errors += expect.check(out, a.expect)
    print("\n".join(["FAIL:"] + errors) if errors else "PASS")
    sys.exit(bool(errors))


def symbols(firmware):
    return subprocess.run([ROOT / "third_party/toolchain/bin/arm-none-eabi-nm", firmware],
                          capture_output=True, text=True, check=True).stdout


def touch(firmware, x, y):
    m = re.search(r"^(\w+) \w touch_test$", symbols(firmware), re.M)
    if not m:
        sys.exit(f"{firmware} does not use the touch panel")
    openocd("init", f"mww 0x{m[1]} {1 << 31 | x << 16 | y:#x}", "sleep 100", f"mww 0x{m[1]} 0", "sleep 50")


def read_display(nm):
    """What the display of the ST25DV-DISCOVERY has in its own memory: the firmware reads it line by line."""
    wanted, line = (re.search(rf"^(\w+) \w {name}$", nm, re.M)[1] for name in ("lcd_wanted", "lcd_line"))
    with tempfile.TemporaryDirectory() as tmp:
        openocd("init", f"for {{set y 1}} {{$y <= 240}} {{incr y}} {{ mww 0x{wanted} $y; set n 0; "
                f"while {{[lindex [read_memory 0x{wanted} 32 1] 0] != 0}} {{ if {{[incr n] > 200}} {{ error {{no answer}} }}; sleep 2 }}; "
                f"dump_image {tmp}/$y 0x{line} 640 }}")
        return b"".join(pathlib.Path(tmp, str(y)).read_bytes() for y in range(1, 241))


def screen(firmware, out):
    nm = symbols(firmware)
    addr = {name: int(a, 16) for a, name in re.findall(r"^(\w+) \w (frame|palette)$", nm, re.M)}
    w, h = 480, 272
    true_color = "lcd_init_rgb565" in nm  # in the external RAM
    if own_memory := " lcd_wanted" in nm:
        w, h, true_color = 320, 240, True
    if not true_color and len(addr) != 2:
        sys.exit(f"{firmware} does not use the screen")
    with tempfile.TemporaryDirectory() as tmp:
        if own_memory:
            pathlib.Path(tmp, "frame").write_bytes(read_display(nm))
        elif true_color:
            log = openocd("init", f"dump_image {{{tmp}/frame}} 0xC0000000 {2 * w * h}", "mdw 0x40016884")
            # The picture comes from memory, so it would not show this fault of the display controller.
            if int(word(log, 0x40016884)[0], 16) & 16:
                sys.exit("the color table is on in true-color mode: the colors on the glass are wrong")
        else:
            openocd("init", f"dump_image {{{tmp}/frame}} {addr['frame']:#x} {w * h}",
                    f"dump_image {{{tmp}/palette}} {addr['palette']:#x} 32")
            colors = struct.unpack("<8I", pathlib.Path(tmp, "palette").read_bytes())
        pixels = pathlib.Path(tmp, "frame").read_bytes()
    if true_color:
        pixels = b"".join(bytes(((p >> 11) * 255 // 31, (p >> 5 & 63) * 255 // 63, (p & 31) * 255 // 31))
                          for p, in struct.iter_unpack("<H", pixels))
    else:
        pixels = b"".join(colors[p].to_bytes(3, "big") for p in pixels)

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    rows = b"".join(b"\0" + pixels[3 * y * w:3 * (y + 1) * w] for y in range(h))
    pathlib.Path(out).write_bytes(
        b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">2I5B", w, h, 8, 2, 0, 0, 0)) +
        chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))
    print(f"saved {out}")


ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
sub = ap.add_subparsers(dest="cmd", required=True)
sub.add_parser("info")
sub.add_parser("backup")
sub.add_parser("usb-reset")
p = sub.add_parser("backup-qspi")
p.add_argument("--overwrite", action="store_true")
p = sub.add_parser("run")
p.add_argument("firmware")
p.add_argument("--expect")
p.add_argument("--port")
p.add_argument("--timeout", type=float, default=300)
p.add_argument("--overwrite", action="store_true")
p.add_argument("--quiet", action="store_true")
p = sub.add_parser("torture")
p.add_argument("firmware")
p.add_argument("--resets", type=int, default=60)
p.add_argument("--port")
p.add_argument("--overwrite", action="store_true")
p.add_argument("--quiet", action="store_true")
p = sub.add_parser("flash")
p.add_argument("firmware")
p.add_argument("--keep-modules", action="store_true", help="like an update of the firmware alone")
p.add_argument("--port")
p.add_argument("--overwrite", action="store_true")
p = sub.add_parser("screen")
p.add_argument("firmware")
p.add_argument("out")
p = sub.add_parser("touch")
p.add_argument("firmware")
p.add_argument("x", type=int)
p.add_argument("y", type=int)
p = sub.add_parser("restore")
p.add_argument("--overwrite", action="store_true")
a = ap.parse_args()
if m := re.search(r"stm32(f\d+)", str(getattr(a, "firmware", ""))):
    os.environ["FIRMOIRE_CHIP"] = m[1]
if stlink.chip_name() not in CHIPS:
    sys.exit(f"unknown chip {stlink.chip_name()}")
CHIP = CHIPS[stlink.chip_name()]
if a.cmd == "info":
    identify()
elif a.cmd == "usb-reset":
    usb_reset()
elif a.cmd == "backup":
    backup(identify())
elif a.cmd == "backup-qspi":
    backup_qspi(a)
elif a.cmd == "run":
    run(a)
elif a.cmd == "flash":
    os.close(launch(a))
elif a.cmd == "screen":
    screen(a.firmware, a.out)
elif a.cmd == "touch":
    touch(a.firmware, a.x, a.y)
elif a.cmd == "torture":
    torture(a)
else:
    path = identify()
    require_backup(path, a.overwrite)
    openocd("init", "reset halt", f"flash write_image erase {{{path}}} {FLASH:#x} bin",
            f"verify_image {{{path}}} {FLASH:#x} bin", "reset run")
    print("restored and verified")
