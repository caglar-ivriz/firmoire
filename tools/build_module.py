#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""Build a module package from C and C++ sources, in any project.

  build_module.py -o NAME.emod --id N --version N [--key KEY | --sign-command COMMAND] SOURCE... [-- COMPILER OPTIONS]

For a processor with FPU: -- -mcpu=cortex-m7 -mfpu=fpv5-sp-d16 -mfloat-abi=softfp
Such a module must say so in its module_needs (firmoire_abi.h).

Also writes NAME.elf, for tools/symbols.py and the debugger. Everything after -- goes to the
compiler, such as -I and -D. The compiler is arm-none-eabi-gcc from third_party/ or the PATH,
or --cc. Choose an ID that no other module of your product has.
"""
import argparse, pathlib, shutil, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
# See the Makefile (MODFLAGS, MODCXXFLAGS, MODLINK)
CPU = ["-mcpu=cortex-m3", "-mthumb"]
COMPILE = CPU + ["-Os", "-g", "-Wall", "-Wextra", "-ffunction-sections", "-fdata-sections", "-fno-common",
                 "-mword-relocations", f"-I{ROOT / 'include'}"]
CXX = ["-std=c++17", "-fno-exceptions", "-fno-rtti", "-fno-threadsafe-statics", "-fno-use-cxa-atexit"]
LINK = CPU + ["--specs=nano.specs", "-nostartfiles", "-Wl,--gc-sections", "-Wl,--fatal-warnings",
              "-Wl,--no-warn-rwx-segments", "-Wl,--emit-relocs", "-T", str(ROOT / "modules/module.ld")]


def run(*cmd):
    if subprocess.run([str(c) for c in cmd]).returncode:
        sys.exit(f"build_module.py: failed: {' '.join(map(str, cmd))}")


args, options = sys.argv[1:], []
if "--" in args:
    args, options = args[:args.index("--")], args[args.index("--") + 1:]
ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("sources", nargs="+", type=pathlib.Path)
ap.add_argument("-o", dest="out", required=True, type=pathlib.Path)
ap.add_argument("--id", required=True)
ap.add_argument("--version", required=True)
how = ap.add_mutually_exclusive_group()
how.add_argument("--key", help="private key; keys/test_private.pem is for tests only. Without it, the package is not signed")
how.add_argument("--sign-command", help="instead of a key, see tools/pack.py")
ap.add_argument("--cc")
a = ap.parse_args(args)
bundled = ROOT / "third_party/toolchain/bin/arm-none-eabi-gcc"
cc = a.cc or (bundled if bundled.exists() else shutil.which("arm-none-eabi-gcc"))
if not cc:
    sys.exit("build_module.py: no arm-none-eabi-gcc: run 'make deps' or use --cc")

with tempfile.TemporaryDirectory() as tmp:
    objects, cxx = [], False
    for i, source in enumerate(a.sources):
        if source.suffix == ".o":  # compiled by tools/library_module.py
            objects.append(str(source))
            continue
        is_cxx = source.suffix in (".cpp", ".cc", ".cxx")
        cxx |= is_cxx
        objects.append(f"{tmp}/{i}.o")
        run(cc, *COMPILE, *(CXX if is_cxx else ["-std=gnu11"]), *options, "-c", source, "-o", objects[-1])
    elf = a.out.with_suffix(".elf")
    run(cc, *LINK, *(o for o in options if o.startswith("-m")), *objects, *(["-lstdc++"] if cxx else []), "-o", elf)
run(sys.executable, ROOT / "tools/pack.py", elf, a.out, "--id", a.id, "--version", a.version,
    *(["--key", a.key] if a.key else ["--sign-command", a.sign_command] if a.sign_command else []))
