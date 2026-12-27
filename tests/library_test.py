#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""tools/library_module.py with a small library: what a new version may change, and what the tool must refuse. library_test.py COMPILER"""
import json, pathlib, re, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
HEADER = """#ifndef TOY_H
#define TOY_H
#include <stddef.h>
typedef enum { TOY_RED, TOY_BLUE } toy_color;
typedef struct toy_node { struct toy_node *next; int value; } toy_node;
typedef struct { toy_color color; unsigned small : 3, big : 9; union { int i; char c[6]; } u; toy_node nodes[2]; } toy_box;
struct toy_hidden;
#ifdef TOY_LARGE
typedef struct { char data[80]; } toy_buffer;
#else
typedef struct { char data[40]; } toy_buffer;
#endif
int toy_add(int a, int b);
void toy_fill(toy_box *box, int (*callback)(void *ctx, const toy_node *), void *ctx);
struct toy_hidden *toy_open(const toy_buffer *);
int toy_print(const char *format, ...);
void *toy_memory(size_t n);
#define TOY_MACRO(x) (x)
static inline int toy_inline(void) { return 1; }
#endif
"""
SOURCE = """#include <stdlib.h>
#include "toy.h"
int toy_add(int a, int b) { return a + b; }
void toy_fill(toy_box *box, int (*callback)(void *ctx, const toy_node *), void *ctx) { box->u.i = callback(ctx, box->nodes); }
struct toy_hidden { int x; };
struct toy_hidden *toy_open(const toy_buffer *b) { return (struct toy_hidden *)b->data; }
int toy_print(const char *format, ...) { return *format; }
void *toy_memory(size_t n) { return malloc(n); }
int toy_internal(void) { return 3; }
"""
DESCRIPTION = "id 60\nsource src/*.c\ninclude .\nheader toy.h\n"
failed = 0


def check(good, what, output=""):
    global failed
    print(("ok    " if good else "FAIL  ") + what)
    if not good:
        failed += 1
        print("  | " + output.replace("\n", "\n  | "))


with tempfile.TemporaryDirectory() as tmp:
    tmp = pathlib.Path(tmp)
    (tmp / "src").mkdir()

    def make(exports, *changes, more="", options=("-o", "toy.emod", "--version", "1")):
        header, source = HEADER, SOURCE
        for old, new in changes:
            assert old in header + source, old
            header, source = header.replace(old, new), source.replace(old, new)
        (tmp / "toy.h").write_text(header)
        (tmp / "src/toy.c").write_text(source)
        (tmp / "toy.library").write_text(DESCRIPTION + more + "".join(f"export {e}\n" for e in exports))
        r = subprocess.run([sys.executable, ROOT / "tools/library_module.py", "toy.library", *options], cwd=tmp, capture_output=True, text=True)
        return r.returncode == 0, r.stdout + r.stderr

    def order():
        return re.findall(r"\*(toy_\w+);", (tmp / "toy_module.h").read_text().split("typedef struct {")[1].split("}")[0])

    def firmware(code, *options):
        (tmp / "firmware.c").write_text('#include "toy_module.h"\n' + code)
        r = subprocess.run([sys.argv[1], "-mcpu=cortex-m3", "-mthumb", "-Wall", "-Wextra", "-Werror", f"-I{ROOT / 'include'}", "-I.", *options, "-c", "firmware.c"],
                           cwd=tmp, capture_output=True, text=True)
        return r.returncode == 0, r.stderr

    def refused(result, words, what):
        lock = (tmp / "toy.lock").read_text()
        check(not result[0] and words in result[1] and (tmp / "toy.lock").read_text() == lock == first, f"refused: {what}", result[1])

    good, out = make([], options=("--list",))
    check(good and out.split() == ["toy_add", "toy_fill", "toy_memory", "toy_open", "toy_print"], "--list shows what the headers declare, without internal functions", out)
    for name, words in ("toy_missing", "no such function"), ("toy_inline", "no such function"), ("TOY_MACRO", "no such function"), ("toy_internal", "no header"):
        good, out = make([name])
        check(not good and words in out and not (tmp / "toy.emod").exists(), f"refused: {name}", out)

    good, out = make(["toy_open", "toy_fill"])
    check(good and order() == ["toy_open", "toy_fill"], "two functions, in the order of the description", out)
    first = (tmp / "toy.lock").read_text()
    types = json.loads(first)["types"]
    check(types["toy_box"]["size"] == 28 and types["struct toy_node"]["size"] == 8 and types["toy_color"]["values"] == {"TOY_RED": 0, "TOY_BLUE": 1}
          and "toy_buffer" in types and not any("hidden" in t for t in types), "their types are known, also a struct that points to itself", first)

    refused(make(["toy_open"]), "no longer exported", "a function less")
    refused(make(["toy_*"], ("int value; }", "int value, more; }")), "struct toy_node had 8 bytes, now 12", "a larger struct inside another one")
    refused(make(["toy_*"], ("unsigned small : 3, big : 9", "unsigned small : 4, big : 9")), "toy_box has other members", "a bit field that moves, in a struct of the same size")
    refused(make(["toy_*"], ("int i; char c[6];", "char c[6]; short i;")), "toy_box has other members", "another type inside a union")
    refused(make(["toy_*"], ("TOY_RED, TOY_BLUE", "TOY_BLUE, TOY_RED")), "toy_color has other values", "other values of an enum")
    refused(make(["toy_*"], ("void *ctx, const toy_node *)", "const toy_node *, void *ctx)"), ), "toy_fill() has changed", "another order of parameters, in a callback")
    refused(make(["toy_*"], more="define TOY_LARGE\n"), "toy_buffer had 40 bytes, now 80", "another option for the library")

    good, out = make(["toy_*"], ("TOY_RED, TOY_BLUE", "TOY_RED, TOY_BLUE, TOY_GREEN"))
    check(good and "3 of them new" in out and order() == ["toy_open", "toy_fill", "toy_add", "toy_memory", "toy_print"], "new functions come at the end, and an enum may grow", out)
    good, out = make(["toy_*"], ("int toy_internal(void) {", "int toy_a(void) { return 0; }\nint toy_internal(void) {"), ("#define TOY_MACRO", "int toy_a(void);\n#define TOY_MACRO"),
                     ("TOY_RED, TOY_BLUE", "TOY_RED, TOY_BLUE, TOY_GREEN"))
    check(good and order()[-1] == "toy_a", "also if its name comes first in the alphabet", out)

    USE = "int f(const module_entry_t *m) { const toy_api_t *toy = toy_api(m); return toy ? toy->toy_add(1, 2) + toy->toy_print(\"x\", 1) : 0; }\n"
    good, out = firmware(USE)
    check(good, "firmware compiles with the header", out)
    good, out = firmware(USE, "-DTOY_LARGE")
    check(not good and "compiled with other options than the module" in out, "but not with other options than the module", out)
    good, out = firmware("const toy_api_t *toy; toy_api_t t;\n#define SAME(f) _Static_assert(TOY_AT_##f * 4 == __builtin_offsetof(toy_api_t, f), \"\")\n"
                         "SAME(toy_open); SAME(toy_a);\nint h(void) { return TOY_HAS(&t, toy_a); }\n")
    check(good, "TOY_HAS() looks at the right place", out)
    good, out = firmware("const toy_api_t *toy;\nint h(void) { return TOY_HAS(toy, toy_a); }\n", "-DTOY_ORIGINAL_NAMES")
    check(good, "also with the original names", out)
    good, out = firmware(USE.replace("(1, 2)", "(1)"))
    check(not good and "too few arguments" in out, "the compiler checks the arguments of each call", out)
    good, out = firmware("const toy_api_t *toy;\nint g(void) { return toy_add(1, 2); }\n", "-DTOY_ORIGINAL_NAMES")
    symbols = subprocess.run([re.sub("gcc$", "nm", sys.argv[1]), "firmware.o"], cwd=tmp, capture_output=True, text=True).stdout
    check(good and "toy_add" not in symbols, "with the original names, calls go to the module and not to the linker", out + symbols)
    good, out = firmware(USE, "-xc++")
    check(good, "and from C++", out)

    (tmp / "toy.library").write_text((tmp / "toy.library").read_text().replace("id 60", "id 61").replace("export toy_*", "export toy_add"))
    r = subprocess.run([sys.executable, ROOT / "tools/library_module.py", "toy.library", "-o", "toy2.emod", "--version", "1"], cwd=tmp, capture_output=True, text=True)
    check(r.returncode == 0 and order() == ["toy_add"], "another module ID may begin anew", r.stderr)
print("PASS" if not failed else "FAIL")
sys.exit(failed > 0)
