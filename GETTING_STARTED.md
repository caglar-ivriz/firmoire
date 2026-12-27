# Getting started

You will write a small module, send it to a running device, update it without a restart, and then break it on purpose to see the device
go back to the version that worked. The device is simulated, so you need no hardware.

## 1. Install

You need QEMU (with `qemu-system-arm`), OpenSSL, Python 3, make and a C compiler. On macOS: Apple's command line tools and `brew install qemu`. On Ubuntu:
`sudo apt install make gcc libc6-dev curl ca-certificates unzip bzip2 python3 openssl perl qemu-system-arm`.

All commands on this page are for a terminal in the folder of this project. Fetch the ARM compiler and the libraries, then build a firmware:

```sh
make deps
make build/tasks-protected.elf
```

`make deps` downloads about 430 MB into `third_party/`, once (1.6 GB when unpacked), and installs nothing in your system.

## 2. Start the device

In a **second terminal**, in the same folder:

```sh device
python3 tools/simulate.py build/tasks-protected.elf
```

This is a Cortex-M3 with FreeRTOS and our loader. It has no modules yet. Leave it running, and ask it from the first terminal:

```sh
python3 tools/update.py --port build/serial status
```

It answers `running: no modules`.

## 3. Write a module

This module is a task that says hello twice a second. Save it as `hello.c`:

```c
#include "firmoire_abi.h"
#include "task_module.h"

static const core_api_t *core;

static int init(const core_api_t *api) {
    core = api;
    return 0; /* all is well */
}
static void run(const task_services_t *os) {
    do {
        core->log("Hello!");
    } while (os->sleep(500)); /* false: the task shall end */
}
static void deinit(void) {}

static const task_module_t exports = {
    .size = sizeof exports,
    .services = offsetof(task_services_t, led), /* of the services, it only uses sleep() */
    .name = "hello", .stack = 1024, .priority = 1, .busy_ms = 1000, .run = run,
};
const module_entry_t module_entry = {init, deinit, &exports};
```

The firmware knows nothing about this module. They only share two headers: `core_api_t` is what every module gets from the firmware,
`task_services_t` is what a task gets in addition.

Build a signed package and send it:

```sh
python3 tools/build_module.py -o hello-v1.emod --id 150 --version 1 --key keys/test_private.pem hello.c
python3 tools/update.py --port build/serial send hello-v1.emod
```

The lines with `|` come from the device:

```text
  | install: module 150 v1 -> slot 0, flash 0x100040, ram 0x20200000, 8 relocations, slots used: 1
  | loader: starting module 150 v1 from slot 0
  | hello: Hello!
  | hello: Hello!
  | hello: Hello!
  | app: task hello runs, priority 1, 920 bytes of its stack unused, heap free: 116040
hello-v1.emod: module 150 v1 runs (272 bytes sent, 2.2 s)
running: module 150 v1
```

The module was built without knowing where it would end up. The loader has put it into slot 0 and corrected the 8 words that contain addresses. From now
on it runs from flash, and also starts after a reset.

## 4. Update it

Change the text in `hello.c`:

```diff
-        core->log("Hello!");
+        core->log("Hello again!");
```

Build it with a higher version number, and send it:

```sh
python3 tools/build_module.py -o hello-v2.emod --id 150 --version 2 --key keys/test_private.pem hello.c
python3 tools/update.py --port build/serial send hello-v2.emod
```

Version 1 goes on until version 2 is in its own slot. Then the task ends and the new one starts. The device does not restart, and other tasks would not notice.

## 5. Break it

Now a version with a bug, which writes through a null pointer:

```diff
-        core->log("Hello again!");
+        *(volatile int *)0 = 1;
```

```sh fails
python3 tools/build_module.py -o hello-v3.emod --id 150 --version 3 --key keys/test_private.pem hello.c
python3 tools/update.py --port build/serial send hello-v3.emod
```

```text
  | loader: starting module 150 v3 from slot 2
  | app: hello: FAULT, stopped (pc 0x120052 lr 0x243)
  | app: pc is in module 150 v3, offset 0x12
  | loader: starting module 150 v3 from slot 2
  | app: hello: FAULT, stopped (pc 0x120052 lr 0x243)
  | app: pc is in module 150 v3, offset 0x12
  | loader: module 150 v3 marked bad: never confirmed
  | loader: starting module 150 v2 from slot 1
  | hello: Hello again!
```

The new version gets two attempts. Then version 2 is back, and nothing else was disturbed. Which line was it? Take the offset from the log:

```sh
python3 tools/symbols.py hello-v3.elf 0x12
```

It answers with `run` and the line in `hello.c`. After you have repaired it, use version 4: a version that has failed is not accepted again.

Finally, remove the module. Ctrl-C in the second terminal ends the device.

```sh
python3 tools/update.py --port build/serial remove 150
```

## Where to go from here

- **More about tasks:** queues between modules, a display, a heap, a task that judges its own update: `GUIDE.md`, "A module that is a task".
- **A library as a module**, which your firmware calls: `modules/counter/counter.c` is a small one, `firmware/smoke/main.c` the smallest firmware that uses a module. The
  steps are in `GUIDE.md`, "Boot sequence".
- **Your own firmware:** `GUIDE.md`, "In your own project". `tests/standalone/` is a complete example outside this repository.
- **A real board:** the STM32F746G-DISCO (`port/stm32f746/README.md`) and the ST25DV-DISCOVERY (`port/stm32f405/README.md`) work already. For others: `PORTING.md`.
- **Your own key.** Before you use this in a product: the key on this page is public, so everybody can sign with it. See `keys/README.md`. You can also use another way to sign, or none: `GUIDE.md`, "Signatures".
