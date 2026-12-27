#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""Makes a module from a C library, with the functions that you choose.

  library_module.py NAME.library --list               the functions that can be chosen
  library_module.py NAME.library -o OUT.emod --version N [--key KEY | --sign-command COMMAND]

NAME.library describes the module, one entry in each line. Paths are relative to this file, and may have wildcards:

  id 8                          the module ID
  source lib/src/*.c            what to compile
  include lib/include           for the compiler; also: define NAME=VALUE, option -mcpu=...
  header lib/sha256.h           what a user of the functions includes, in this order
  export lib_sha256*            the functions, with wildcards; as many lines as you like
  setup setup.c                 optional: int module_setup(const core_api_t *core), 0 = healthy, and void module_cleanup(void)
  contains "Lib 1.2"            optional: what the module says about itself, a C string or a macro of the library

Beside it, the tool writes two files. Keep both, with your sources:
  NAME_module.h   for the firmware: the table with the functions
  NAME.lock       the order of the functions, and the layout of all types that they use. A new version of the module may only add
                  functions at the end. The tool refuses a change that would break firmware which is already in use.

malloc(), calloc() and free() of the library use the heap of the firmware. realloc() is not available. Arm only."""
import argparse, concurrent.futures, fnmatch, json, os, pathlib, re, shlex, shutil, struct, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent


def die(text):
    sys.exit(f"library_module.py: error: {text}")


# --- the types of the functions, from the debug information (DWARF 4) of the table ---
class Types:
    ARRAY, ENUM, MEMBER, POINTER, STRUCT, SUBROUTINE, TYPEDEF, UNION = 0x01, 0x04, 0x0D, 0x0F, 0x13, 0x15, 0x16, 0x17
    SUBRANGE, BASE, CONST, ENUMERATOR, VOLATILE, PARAMETER, MORE, RESTRICT = 0x21, 0x24, 0x26, 0x28, 0x35, 0x05, 0x18, 0x37
    NAME, SIZE, VALUE, DECLARATION, TYPE, OFFSET, BITS, UPPER, COUNT = 0x03, 0x0B, 0x1C, 0x3C, 0x49, 0x38, 0x0D, 0x2F, 0x37
    BIT_AT = 0x6B, 0x0C

    def __init__(self, path):
        b = pathlib.Path(path).read_bytes()
        start, = struct.unpack_from("<I", b, 32)
        size, count, names = struct.unpack_from("<3H", b, 46)
        heads = [struct.unpack_from("<10I", b, start + i * size) for i in range(count)]
        text = b[heads[names][4]:][:heads[names][5]]
        parts = {text[h[0]:text.index(b"\0", h[0])].decode(): b[h[4]:h[4] + h[5]] for h in heads if h[1] == 1}
        self.info, self.strings, abbrev = parts[".debug_info"], parts[".debug_str"], parts[".debug_abbrev"]
        self.dies, self.types = {}, {}
        length, version, _, address = struct.unpack_from("<IHIB", self.info)
        if version != 4 or address != 4 or length + 4 != len(self.info):
            die("unexpected debug information from the compiler")
        self.kinds, self.p = self.abbreviations(abbrev), 11
        self.top = self.read()

    def leb(self, signed=False):
        value = shift = 0
        while True:
            c = self.info[self.p]
            self.p += 1
            value |= (c & 127) << shift
            shift += 7
            if c < 128:
                return value - (1 << shift) if signed and c & 64 else value

    def abbreviations(self, data):
        self.info, keep, self.p, kinds = data, self.info, 0, {}
        while (code := self.leb()):
            tag, children = self.leb(), data[self.p]
            self.p += 1
            form = []
            while (pair := (self.leb(), self.leb())) != (0, 0):
                form.append(pair)
            kinds[code] = tag, children, form
        self.info = keep
        return kinds

    def value(self, form):
        fixed = {0x0B: "B", 0x0C: "B", 0x11: "B", 0x05: "H", 0x12: "H", 0x01: "I", 0x06: "I", 0x13: "I", 0x17: "I", 0x0E: "I", 0x07: "Q", 0x14: "Q", 0x20: "Q"}
        if form in fixed:
            v, = struct.unpack_from("<" + fixed[form], self.info, self.p)
            self.p += struct.calcsize(fixed[form])
            return self.strings[v:self.strings.index(b"\0", v)].decode() if form == 0x0E else v
        if form == 0x08:
            end = self.info.index(b"\0", self.p)
            v, self.p = self.info[self.p:end].decode(), end + 1
            return v
        if form in (0x0D, 0x0F, 0x15):
            return self.leb(form == 0x0D)
        if form == 0x19:
            return 1
        if form in (0x18, 0x09, 0x0A, 0x03, 0x04):
            n = self.leb() if form in (0x18, 0x09) else int.from_bytes(self.info[self.p:self.p + {0x0A: 1, 0x03: 2, 0x04: 4}[form]], "little")
            self.p += {0x0A: 1, 0x03: 2, 0x04: 4}.get(form, 0) + n
            return None
        die(f"unknown form {form:#x} in the debug information")

    def read(self):
        at, code = self.p, self.leb()
        if not code:
            return None
        tag, children, form = self.kinds[code]
        d = self.dies[at] = {"tag": tag, "in": []}
        for name, kind in form:
            d[name] = self.value(kind)
        while children and (child := self.read()):
            d["in"].append(child)
        return d

    def target(self, d):
        return self.dies[d[self.TYPE]] if self.TYPE in d else None

    def text(self, d, name=None):
        """A type in words. Structs and enums get a name here and their content in self.types."""
        if d is None:
            return "void"
        tag, own = d["tag"], d.get(self.NAME)
        if tag in (self.CONST, self.VOLATILE, self.RESTRICT):
            return self.text(self.target(d), name)
        if tag == self.TYPEDEF:
            return self.text(self.target(d), own)
        if tag == self.BASE:
            return f"{own}:{d[self.SIZE]}"
        if tag == self.POINTER:
            return "*" + self.text(self.target(d))
        if tag == self.ARRAY:
            n = [c.get(self.COUNT, c[self.UPPER] + 1 if c.get(self.UPPER) is not None else 0) for c in d["in"] if c["tag"] == self.SUBRANGE]
            return "".join(f"[{i}]" for i in n) + self.text(self.target(d))
        if tag == self.SUBROUTINE:
            args = ["..." if c["tag"] == self.MORE else self.text(self.target(c)) for c in d["in"] if c["tag"] in (self.PARAMETER, self.MORE)]
            return f"{self.text(self.target(d))}({', '.join(args)})"
        if tag not in (self.STRUCT, self.UNION, self.ENUM):
            die(f"unknown kind of type {tag:#x} in the debug information")
        key = f"{ {self.STRUCT: 'struct', self.UNION: 'union', self.ENUM: 'enum'}[tag]} {own}" if own else name
        if d.get(self.DECLARATION):
            return key
        if key and key in self.types:
            return key
        content = {"size": d[self.SIZE]}
        if key:
            self.types[key] = content  # first, because it may contain pointers to itself
        if tag == self.ENUM:
            content["values"] = {c[self.NAME]: c[self.VALUE] for c in d["in"] if c["tag"] == self.ENUMERATOR}
        else:
            content["members"] = [f"{c.get(self.OFFSET, 0)} {c.get(self.NAME, '')} {self.text(self.target(c))}"
                                  + (f" bits {[c.get(i) for i in self.BIT_AT]} {c[self.BITS]}" if self.BITS in c else "")
                                  for c in d["in"] if c["tag"] == self.MEMBER]
        return key or json.dumps(content)

    def table(self, name):
        """[(name, type)] of the functions in this struct"""
        t = next(d for d in self.top["in"] if d["tag"] == self.TYPEDEF and d.get(self.NAME) == name)
        return [(m[self.NAME], self.text(self.target(m))) for m in self.target(t)["in"][1:]]


# --- the description ---
class Library:
    MANY, ONE = ("source", "include", "define", "option", "header", "export"), ("id", "setup", "contains")

    def __init__(self, path):
        self.path = path
        self.name = path.stem
        if not re.fullmatch(r"[a-z][a-z0-9_]*", self.name):
            die(f"{self.name}: this becomes a name in C, so use small letters, digits and _")
        self.v = {k: [] for k in self.MANY} | {k: None for k in self.ONE}
        for n, line in enumerate(path.read_text().splitlines(), 1):
            line = line.strip()
            if not line or line[0] == "#":
                continue
            key, _, value = line.partition(" ")
            value = value.strip()
            if key not in self.v or not value:
                die(f"{path}:{n}: not understood: {line}")
            if key in self.MANY:
                self.v[key] += value.split() if key in ("header", "export", "source") else [value]
            elif self.v[key]:
                die(f"{path}:{n}: {key} is there twice")
            else:
                self.v[key] = value
        for key in "id", "source", "header":
            if not self.v[key]:
                die(f"{path}: no line with '{key}'")
        if not self.v["id"].isdigit():
            die(f"{path}: the ID must be a number")

    def files(self, pattern):
        found = sorted(self.path.parent.glob(pattern)) if not pathlib.Path(pattern).is_absolute() else [pathlib.Path(pattern)]
        if not found or not all(f.exists() for f in found):
            die(f"{self.path}: {pattern}: no such file")
        return found

    def sources(self):
        return list(dict.fromkeys(f for s in self.v["source"] for f in self.files(s))) + (self.files(self.v["setup"]) if self.v["setup"] else [])

    def options(self):
        return ([f"-I{(self.path.parent / i).resolve()}" for i in self.v["include"]] + [f"-I{self.path.parent.resolve()}"]
                + [f"-D{d}" for d in self.v["define"]] + [o for line in self.v["option"] for o in shlex.split(line)])


def header(lib, names, types):
    low, up = lib.name, lib.name.upper()
    sizes = "".join(f'{up}_SAME({k}, {t["size"]});\n' for k, t in types.items() if not k.split()[-1].startswith("_"))
    return f"""/* Made by tools/library_module.py from {lib.path.name}: do not change it by hand. The functions of module {lib.v["id"]}.
 * Include paths and options that change the library's types must be the same here as for the module.
 *
 *     const {low}_api_t *{low} = {low}_api(module_start(MODULE_ID_{up}, &core)); // NULL: no module, or it is older than this file
 *     {low}->{names[0]}(...);
 *
 * With {up}_ORIGINAL_NAMES defined before this is included, {names[0]}(...) calls the module as well, so existing code needs no change. For that,
 * define the variable: const {low}_api_t *{low};  Set it before the first call, and again after each update of the module. */
#ifndef {up}_MODULE_H
#define {up}_MODULE_H
#include <stddef.h>
#include <stdint.h>
#include "firmoire_abi.h"
{"".join(f'#include "{h}"{chr(10)}' for h in lib.v["header"])}
#define MODULE_ID_{up} {lib.v["id"]}u

#ifdef __cplusplus
#define {up}_TYPE(function) __typeof__(::function)
#else
#define {up}_TYPE(function) __typeof__(function)
#endif
/* New functions are only added at the end */
typedef struct {{
    uint32_t size;
{"".join(f"    {up}_TYPE({n}) *{n};{chr(10)}" for n in names)}}} {low}_api_t;

static inline const {low}_api_t *{low}_api(const module_entry_t *module) {{
    const {low}_api_t *api = module ? (const {low}_api_t *)module->exports : NULL;
    return api && api->size >= sizeof *api ? api : NULL;
}}
/* For firmware that also works with older modules: take module->exports, and ask before you call one of the newer functions */
#define {up}_HAS(api, function) ((api)->size >= sizeof(uint32_t) + {up}_AT_##function * sizeof(void *))
enum {{
{"".join(f"    {up}_AT_{n},{chr(10)}" if i else f"    {up}_AT_{n} = 1,{chr(10)}" for i, n in enumerate(names))}}};

/* The types must be as in the module */
#ifdef __cplusplus
#define {up}_SAME(type, bytes) static_assert(sizeof(type) == bytes, "compiled with other options than the module")
#else
#define {up}_SAME(type, bytes) _Static_assert(sizeof(type) == bytes, "compiled with other options than the module")
#endif
{sizes}
#ifdef {up}_ORIGINAL_NAMES
extern const {low}_api_t *{low};
{"".join(f"#define {n} ({low}->{n}){chr(10)}" for n in names)}#endif
#endif
"""


def table(lib, names):
    setup = lib.v["setup"]
    return f"""#include <stdlib.h>
#include "{lib.name}_module.h"
{"int module_setup(const core_api_t *core); void module_cleanup(void);" if setup else ""}
static const core_api_t *services;
void *malloc(size_t n) {{ return services->calloc(1, n); }}
void *calloc(size_t n, size_t size) {{ return services->calloc(n, size); }}
void free(void *p) {{ services->free(p); }}
static int init(const core_api_t *core) {{
    services = core;
    return {"module_setup(core)" if setup else "0"};
}}
static void deinit(void) {{ {"module_cleanup();" if setup else ""} }}
static const {lib.name}_api_t exports = {{ sizeof exports, {", ".join(names)} }};
{f"MODULE_CONTAINS({lib.v['contains']})" if lib.v["contains"] else ""}
const module_entry_t module_entry = {{ init, deinit, &exports }};
"""


def broken(old, new_functions, new_types):
    """What would no longer fit to firmware that was built with the old lock file"""
    out, new = [], dict(new_functions)
    for name, kind in old["functions"]:
        if name not in new:
            out.append(f"{name}() is missing")
        elif new[name] != kind:
            out.append(f"{name}() has changed: {kind} -> {new[name]}")
    for name, t in old["types"].items():
        now = new_types.get(name)
        if now is None:
            out.append(f"{name} is no longer used or known")
        elif now["size"] != t["size"]:
            out.append(f"{name} had {t['size']} bytes, now {now['size']}")
        elif "values" in t and any(now.get("values", {}).get(k) != v for k, v in t["values"].items()):
            out.append(f"{name} has other values")
        elif t.get("members") != now.get("members"):
            out.append(f"{name} has other members: " + "; ".join(sorted(set(t["members"]) ^ set(now["members"])))[:200])
    return out


def write(path, text):
    if not path.exists() or path.read_text() != text:
        path.write_text(text)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("library", type=pathlib.Path)
    ap.add_argument("--list", action="store_true")
    ap.add_argument("-o", dest="out", type=pathlib.Path)
    ap.add_argument("--version")
    how = ap.add_mutually_exclusive_group()
    how.add_argument("--key")
    how.add_argument("--sign-command")
    ap.add_argument("--cc")
    a = ap.parse_args()
    if not a.list and not (a.out and a.version):
        ap.error("-o and --version are needed")
    lib = Library(a.library)
    bundled = ROOT / "third_party/toolchain/bin/arm-none-eabi-gcc"
    cc = a.cc or (str(bundled) if bundled.exists() else shutil.which("arm-none-eabi-gcc"))
    if not cc:
        die("no arm-none-eabi-gcc: run 'make deps' or use --cc")
    build = [cc, "-mcpu=cortex-m3", "-mthumb", "-Os", "-g", "-std=gnu11", "-ffunction-sections", "-fdata-sections", "-fno-common", "-mword-relocations",
             f"-I{ROOT / 'include'}", *lib.options()]

    with tempfile.TemporaryDirectory() as tmp:
        tmp = pathlib.Path(tmp)

        def compile_one(job):
            i, source = job
            return subprocess.run([*build, "-Wall", "-c", source, "-o", tmp / f"{i}.o"], capture_output=True, text=True)

        sources = lib.sources()
        with concurrent.futures.ThreadPoolExecutor(max(1, (os.cpu_count() or 2) // 2)) as pool:
            for source, r in zip(sources, pool.map(compile_one, enumerate(sources))):
                sys.stderr.write(r.stderr)
                if r.returncode:
                    die(f"{source} does not compile")
        objects = [tmp / f"{i}.o" for i in range(len(sources))]
        r = subprocess.run([re.sub(r"gcc(?=[^/]*$)", "nm", cc), "--defined-only", "-g", *objects], check=True, capture_output=True, text=True)
        defined = sorted(set(re.findall(r"^\w+ [TW] (\w+)$", r.stdout, re.M)) - {"module_setup", "module_cleanup"})

        # Which of them do the headers declare?
        lines = "".join(f'#include "{h}"\n' for h in lib.v["header"])
        (tmp / "declared.c").write_text(lines + "".join(f"extern __typeof__({n}) *firmoire_{n};\n" for n in defined))
        r = subprocess.run([*build, "-fsyntax-only", "-fmax-errors=0", tmp / "declared.c"], capture_output=True, text=True)
        unknown = set(re.findall(r"error: ['‘](\w+)['’] undeclared", r.stderr))
        if r.returncode and not unknown:
            sys.stderr.write(r.stderr)
            die("the headers do not compile")
        possible = [n for n in defined if n not in unknown]
        if a.list:
            print("\n".join(possible))
            return

        names = []
        for pattern in lib.v["export"]:
            found = [n for n in possible if fnmatch.fnmatchcase(n, pattern)]
            if not found:
                known = pattern in defined
                die(f"{pattern}: " + ("no header in the description declares it" if known else "no such function (a macro or an inline function cannot be exported); see --list"))
            names += [n for n in found if n not in names]
        if not names:
            die(f"{lib.path}: no line with 'export'. --list shows what is possible")

        lock_path = lib.path.with_suffix(".lock")
        old = json.loads(lock_path.read_text()) if lock_path.exists() else None
        if old and old["id"] != int(lib.v["id"]):
            old = None  # another ID is another API
        if old:
            before = [n for n, _ in old["functions"]]
            gone = [n for n in before if n not in names]
            if gone:
                die(f"firmware in use may call functions that are no longer exported: {', '.join(gone)}\n"
                    f"Keep them, or give the module another ID. If no firmware was built with it yet, delete {lock_path}")
            names = before + [n for n in names if n not in before]

        # Compile the table once to learn the types, then with the final header
        own = tmp / "own"
        own.mkdir()
        (own / "table.c").write_text(table(lib, names))

        def compile_table(types, *more):
            (own / f"{lib.name}_module.h").write_text(header(lib, names, types))
            r = subprocess.run([*build[:1], f"-I{own}", *build[1:], "-Wall", "-Wextra", *more, "-c", own / "table.c", "-o", tmp / "table.o"], capture_output=True, text=True)
            if r.returncode:
                sys.stderr.write(r.stderr)
                die("the table does not compile")
        compile_table({}, "-gdwarf-4", "-gstrict-dwarf")
        info = Types(tmp / "table.o")
        functions = info.table(f"{lib.name}_api_t")
        wrong = [n for n, (m, _) in zip(names, functions) if n != m]
        if wrong:
            die(f"the headers define macros with these names, so they cannot be exported: {', '.join(wrong)}")
        if old and (problems := broken(old, functions, info.types)):
            die("this version does not fit to firmware that is already in use:\n  " + "\n  ".join(problems)
                + f"\nGive the module another ID. If no firmware was built with it yet, delete {lock_path}")
        types = dict(sorted(info.types.items()))
        compile_table(types)
        command = [sys.executable, ROOT / "tools/build_module.py", "-o", a.out, "--id", lib.v["id"], "--version", a.version, "--cc", cc,
                   *(["--key", a.key] if a.key else ["--sign-command", a.sign_command] if a.sign_command else []), tmp / "table.o", *objects,
                   "--", *(o for o in lib.options() if o.startswith("-m"))]
        if subprocess.run(command).returncode:
            die("not linked. A missing _sbrk means that the library uses realloc() or printf(): replace them in 'setup'")

    write(lock_path, json.dumps({"id": int(lib.v["id"]), "functions": functions, "types": types}, indent=1) + "\n")
    write(lib.path.with_name(f"{lib.name}_module.h"), header(lib, names, types))
    new = len(names) - len(old["functions"]) if old else 0
    print(f"{a.out}: {len(names)} functions" + (f", {new} of them new" if new else "") + f"; {len(types)} types; see {lib.name}_module.h")


if __name__ == "__main__":
    main()
