/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
// A module in C++: global objects with constructors, virtual functions, templates, new.
// No exceptions, no RTTI, and destructors of global objects do not run.
#include <string.h>
#include "firmoire_abi.h"
#include "firmoire_constructors.h"
#include "greeter_module.h"

static const core_api_t *core;
// Memory comes from the core. Returns nullptr if there is none, hence noexcept.
void *operator new(size_t size) noexcept { return core->calloc(1, size); }
void operator delete(void *p) noexcept { core->free(p); }
void operator delete(void *p, size_t) noexcept { core->free(p); }
extern "C" void __cxa_pure_virtual() { __builtin_trap(); }

namespace {
template <size_t N> class Text {
    char text_[N] = {};
    size_t length_ = 0;
public:
    void add(const char *s) {
        size_t n = strlen(s);
        if (n > N - 1 - length_) n = N - 1 - length_;
        memcpy(text_ + length_, s, n);
        length_ += n;
    }
    const char *c_str() const { return text_; }
    size_t length() const { return length_; }
};

class Greeter {
public:
    Greeter() { all[count++] = this; } // runs before init() does anything else
    virtual ~Greeter() = default;
    virtual const char *hello() const = 0;
    virtual const char *end() const { return "."; }
    static Greeter *all[4];
    static unsigned count;
};
Greeter *Greeter::all[4];
unsigned Greeter::count;

struct English : Greeter {
    const char *hello() const override { return "Hello, "; }
};
struct Turkish : Greeter {
    const char *hello() const override { return "Merhaba, "; }
    const char *end() const override { return "!"; }
};
English english;
Turkish turkish;

unsigned languages() { return Greeter::count; }
int greet(unsigned language, const char *name, char *out, size_t size) {
    if (language >= Greeter::count || !size) return -1;
    const Greeter *g = Greeter::all[language];
    auto *text = new Text<48>;
    if (!text) return -1;
    text->add(g->hello());
    text->add(name);
    text->add(g->end());
    int length = static_cast<int>(text->length());
    strncpy(out, text->c_str(), size - 1);
    out[size - 1] = 0;
    delete text;
    return length;
}
int init(const core_api_t *api) {
    core = api;
    module_run_constructors();
    return Greeter::count == 2 ? 0 : -1;
}
void deinit() {}
const greeter_api_t exports = {sizeof exports, languages, greet};
}
extern "C" const module_entry_t module_entry;
const module_entry_t module_entry = {init, deinit, &exports};
