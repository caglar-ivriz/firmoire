# Writing firmware that uses Firmoire modules

A module (`.emod`) is built and versioned separately from the firmware. The
loader copies it once from staging into a flash slot, fixing its addresses, and
starts it on every boot. Your firmware never links against module code.

New here? Begin with [GETTING_STARTED.md](GETTING_STARTED.md).

## Files

| Path | Purpose |
|---|---|
| `include/firmoire_loader.h` | loader API: load the registry, install, start |
| `include/firmoire_abi.h` | `core_api_t`: services your firmware must provide |
| `include/firmoire_verify.h` | signature format and the trusted key |
| `include/mbedtls_module.h` | API of the mbedTLS module |
| `port/<name>/board.h` | memory map of a board |
| `port/common/board_api.h` | UART print, reset, exit, flash functions; `PORTING.md` for new boards |
| `include/osal.h` | what `firmware/tasks` needs from an RTOS; FreeRTOS, Zephyr, and any RTOS with the CMSIS-RTOS2 API (tested: Keil RTX5) in `osal/` |
| `firmware/smoke/main.c` | smallest complete example |
| `tests/standalone/` | the same outside this repository |

## Adding a firmware

1. Create `firmware/<name>/` with your `.c` files and headers.
2. Create `tests/<name>.expect` (format: `tools/run_qemu.py --help`).
3. Add `<name>` to `PORT_FIRMWARES` in `port/<port>/port.mk`, and in the `Makefile`
   `PKG_<name> := $(MB)/mbedtls.emod`, or whichever packages it needs. Optional:
   `SRC_<name>` for more `.c` files, `INC_<name>` for compiler flags.
4. Run `make test-<name>`.

The packages are placed in the staging areas in the listed order:
`STAGING_ADDR + i * STAGING_SIZE`.

## Writing a module

1. Describe the API in `include/<name>_module.h`: a module ID, and a struct of function
   pointers that starts with its size. Later versions may only append to it. If the API
   changes in any other way, use a new ID.
2. Write `modules/<name>/`. `modules/counter/counter.c` is a small example:

       static int init(const core_api_t *core) { ... return 0; }  /* 0 = healthy */
       static void deinit(void) {}
       static const my_api_t exports = { sizeof exports, ... };
       const module_entry_t module_entry = { init, deinit, &exports };

3. Copy the `fingerprint` rules in the `Makefile`. For Arm, they compile with `-mword-relocations`,
   link with `modules/module.ld` and run `tools/pack.py`, which refuses what cannot be
   relocated.

   For RISC-V, the same rules use other flags: `make PORT=qemu_virt build/riscv/fingerprint-v1.emod`. See "RISC-V" below.

   Outside this repository, this does the same (Arm only so far):

       python3 firmoire/tools/build_module.py -o mine.emod --id 100 --version 1 --key my_key.pem \
           mine.c more.cpp -- -Iinclude -DOPTION=1

### Two versions

A module has two versions, which are easy to mix up:

- **The version of the package** (`--version 2`, shown as `v2`) is ours: a number that you raise with every build you send out, also if only a compiler flag has changed. The device installs a package only if
  this number is higher, and other modules ask for "at least" a number.
- **What it contains** is the version that the library itself has. Say it in the source, best with the macro of the library, so that it cannot be wrong:

      MODULE_CONTAINS(MBEDTLS_VERSION_STRING_FULL)

Both are then shown wherever a module is named at the start, by `tools/pack.py`, `tools/plan.py`, `tools/update.py` and on the screens of `firmware/live` and `firmware/net`:

    running: module 2 v2 (Mbed TLS 3.6.8), module 7 v1 (lwIP 2.2.0)

Firmware gets the text from `module_contents(id)`. It is only for people: nothing is decided by it. The package version is one number on purpose. The only questions are "newer?" and "new enough?", and a module whose
API changes incompatibly gets a new ID.

For a library, see `modules/screen/`: one file maps what LVGL needs (memory, time) to
`core_api_t` and offers a small API of its own, instead of the hundreds of functions of LVGL.
A small API is easier to keep compatible.

Use only the services in `core_api_t`. Global variables, function tables and callbacks
work as usual. Not available: stdio, and libc functions that keep state.

### A library with its original functions

A table written by hand suits a module that offers a few functions of its own. To make a module of an existing C library, with many of its functions, also some that no firmware uses yet,
let `tools/library_module.py` write the table. Describe the library in a small file, such as `modules/crypto/crypto.library`:

    id 8
    source ../../third_party/mbedtls/library/*.c
    include ../../third_party/mbedtls/include
    header mbedtls/sha256.h mbedtls/gcm.h
    export mbedtls_sha256* mbedtls_gcm_*
    setup setup.c

    python3 tools/library_module.py modules/crypto/crypto.library --list          # what can be chosen
    python3 tools/library_module.py modules/crypto/crypto.library -o build/crypto.emod --version 1 --key my_key.pem

It writes `crypto_module.h` for the firmware. With it, existing code needs no change:

    #define CRYPTO_ORIGINAL_NAMES
    #include "crypto_module.h"
    const crypto_api_t *crypto;

    crypto = crypto_api(module_start(MODULE_ID_CRYPTO, &api));   /* NULL: no module, or older than the header */
    if (crypto) mbedtls_sha256(data, size, digest, 0);           /* calls the module */

Without the first line, write `crypto->mbedtls_sha256(...)`. `firmware/library/main.c` is a complete example. `python3 tools/library_module.py --help` explains all entries.

- **Keep `crypto.lock` and `crypto_module.h` with your sources.** The lock file holds the order of the functions and the layout of their types. New functions are added at the end, so older
  firmware works with a newer module.
- **The tool refuses a new version that would break firmware in use:** a function that is missing or has other parameters, or a struct or enum with another layout. This matters, because the firmware creates
  the library's structs itself. Such a version needs another module ID.
- **It does not see** changed `#define` constants, and functions that behave differently. Read the library's release notes for those.
- **The firmware needs the same headers and options as the module.** The header checks the sizes of all types when the firmware is compiled.
- **Each exported function costs flash even if nobody calls it:** its code, what that code uses, and 4 bytes. The 146 functions of the example need 38 KB. Choose what you may need, rather than everything.
- **Not possible:** macros, inline functions and variables of the library. Write a small function in `setup` instead, declare it in a header of yours, and export it, like `crypto_random()` in the example.
- What a library needs from its surroundings, such as mutexes or random numbers, is prepared in `setup`. `malloc()` and `free()` lead to the heap of the firmware; `realloc()` is not available.
- Fewer, larger functions of your own are still better where they fit: the hand-written `modules/mbedtls` hides all structs, so any version of the library can stand behind it.
- Arm only so far.

### C++

`modules/greeter/greeter.cpp` is an example. Compile without exceptions, RTTI and
thread-safe statics (flags: `MODCXXFLAGS` in the `Makefile`). Start `init()` with
`module_run_constructors()` from `firmoire_constructors.h`. Define `operator new` and `delete`
with `calloc` and `free` of `core_api_t`. Destructors of global objects never run.

### A module that is a task

`modules/blink/blink.c` is an example, `include/task_module.h` the API, `firmware/tasks` the firmware. The module says how much
stack and which priority it needs, and has a function `run()`. IDs 100 to 199 are for tasks: the firmware accepts any of
them, up to 8 at a time.

    static void run(const task_services_t *os) {
        while (os->sleep(500)) { ... }   /* false: the task shall end */
    }

    python3 tools/update.py send build/blink-v1.emod     # added, or replaced by a newer version
    python3 tools/update.py remove 100

Rules for a task:
- Call `sleep()` at least every `busy_ms`; `sleep(0)` only lets others run. Otherwise it counts as hanging, and is rolled back.
- When `sleep()` returns false, give back all memory and return, so that the next version can start.
- `init()`, `run()` and `deinit()` are all called in the task, and all need its stack.
- Give services only pointers to your own variables, stack, heap or constants.
- If you use `core->calloc()`, say in `.heap` how much. Firmware with memory protection gives the task a heap of that size.
- It cannot call the RTOS itself, only the services in `task_services_t` and `core_api_t`. So the same package runs with every supported RTOS,
  whatever its version and configuration.
- `.services` says how much of `task_services_t` it uses. Older firmware that offers less does not run it.

Tasks of different modules exchange data through queues. Both sides include a header with the ID of the queue and its item
(`include/samples_queue.h`):

    void *q = os->queue_open(QUEUE_SAMPLES, sizeof(sample_t), QUEUE_SAMPLES_LENGTH);   /* the first one creates it */
    os->queue_send(q, &sample, 0);                                                     /* false: it is full */
    if (os->queue_receive(q, &sample, 1000)) ...                                       /* waits up to 1 s */

A queue lives as long as somebody has it open. So one side can be updated while messages collect in the queue, and none is lost if
it is long enough. They are lost with a restart, or when both sides are gone. `modules/sensor/` measures the temperature of the chip, and
`modules/monitor/` shows it on the display:

    python3 tools/update.py send build/sensor-v1.emod build/monitor-v1.emod
    python3 tools/update.py send build/monitor-v2.emod      # another design; the measurement goes on

Tasks of different modules can also share a mutex, for something that only one may use at a time. Put its ID in a common header:

    void *x = os->mutex_open(MUTEX_X);              /* the first one creates it, the others join */
    if (os->mutex_lock(x, 100)) {                   /* waits up to 100 ms */
        if (os->mutex_abandoned(x)) put_in_order(); /* an owner before us crashed: the protected state may be half changed */
        ...
        os->mutex_unlock(x);
    }

| Situation | What happens |
|---|---|
| a task is added while another one has the mutex | the new one waits; the other one does not notice |
| the owner is updated or removed | it is asked to end as usual, and can still finish its work and unlock |
| the owner crashes, hangs, or returns from `run()` without unlocking | the next owner gets the mutex, and `mutex_abandoned()` tells it, until it unlocks. Without memory protection, a crash or hang restarts the device instead, and all begin anew |
| the owner keeps the mutex for longer than its `busy_ms`, asleep or not | it counts as hanging and is stopped. That also ends a deadlock; the one that is stopped is the first to exceed its limit |
| a task with high priority waits for one with low priority | the owner has the higher priority until it unlocks |

- Always handle `false`: the time is over, or the task shall end.
- A task that needs two mutexes should lock them in the same order as all others. Then there is no deadlock.
- At most 8 such mutexes can exist at a time, for all tasks together (`MAX_MUTEXES` in `firmware/tasks/main.c`). They are only for tasks that are modules. If a task that is built into your firmware uses the same thing, protect it inside the firmware,
  and offer the modules a service that locks, does the work and unlocks.
- An existing module has to be changed once to use such a mutex instead of its own. After that, others can join without touching it.

A new version is confirmed after a second of normal work, or, better, when the task says itself that it works:

    .proof_ms = 20000,       /* in task_module_t: the time it needs for that, at most 30000 */
    os->works();             /* in run(), when it has done what it is for */

If it does not say so in time, or returns from `run()` before, the older version comes back after two attempts, without a restart. The same goes for a new library:
its task decides whether it works. Think about what `works()` should depend on:

- Not only on "started": `modules/wire` waits until data has come through a connection, `modules/fetch` until it has fetched a file, `modules/digest` checks results.
- Whatever else can fail also counts against the new version. If the server is down during the update, a good version is given up, and its number cannot be used again.
- Other tasks run during the trial, so it may depend on them. Updates have to wait until it is over.
- If there is no older version, nobody waits for `works()`: there is nothing to go back to.

After a reset, all confirmed tasks start at once. If the device resets again before they are through, the next start takes them one by one, so that it
is clear which one is to blame. Your own firmware can do the same with `module_is_settled()`.

If a confirmed task fails later, it is started again; after three
times the firmware goes on without it, until power-on or a newer version.

What happens to a task that crashes, hangs or does not end depends on the firmware:

| | without protection (`tasks`) | with protection (`tasks-protected`, `tasks-rtx-protected`, and Zephyr) |
|---|---|---|
| the task | the device restarts | only this task is stopped |
| other tasks, queues, mutexes | start again; contents of queues are lost | go on |
| a task that overwrites foreign memory | not noticed, or a crash elsewhere | stopped at the first attempt |

Why the difference: without protection, a faulty task may already have damaged something, and it could hold a mutex. Then a restart is
the only clean way out. `port/zephyr/README.md` describes the protection and its limits;
on FreeRTOS and Keil RTX5 the rules are the same, see `PORTING.md`.

**A task with a library.** A task can use one library module, such as mbedTLS (`modules/digest/` is an example). Install the library first: IDs 1 to 99.

    const module_need_t module_needs[] = {{MODULE_ID_MBEDTLS, 1}, {0, 0}};
    tls = core->find_module(MODULE_ID_MBEDTLS, 1);      /* in init() */

- The library belongs to this task alone. There is only one copy of its variables, and a faulty task could damage them for others. A second task
  that needs it is installed, but waits until the first one is removed.
- It runs inside the task. So `.stack`, `.heap` and `.busy_ms` must include what the library needs. For mbedTLS: 4 KB of stack, and for TLS a heap of 32 KB, the
  maximum. With memory protection, only one task at a time can have such a heap.
- Each start of the task begins with a new library: initial values in all variables, then its `init()`. Nothing of a crash remains.
- `update.py send` of a new library version ends the task, exchanges the library and starts the task again. The new version is confirmed only when the task
  has worked with it for a second, or has called `works()`. If not, the older one comes back, and the task is not blamed. In all other cases the task is to blame, also if the crash
  is inside the library, because it may have passed something wrong.
- A library that needs another one, such as `fingerprint`, cannot be used here, nor a task that needs two.

These rules are the same with and without memory protection.

`update.py remove` is not protected by a signature: `update.remove` in the firmware decides whether to allow it.
Afterwards the device still knows the highest version that was confirmed. It takes that one or a newer one, and refuses older ones ("not newer"), because an old package has a valid signature, too, and perhaps a known weakness.
To go back on purpose, pack the old code with a higher version number, or let the firmware call `module_forget_removed()`. The device remembers 16 removed modules (`REMOVED_COUNT` in `board.h`) and then refuses to remove more.

**Network and TLS for tasks.** One task has the Ethernet port (`ethernet()`, `frame_send()`, `frame_receive()` in `task_module.h`), so TCP/IP runs in a module, too.
`modules/wire/` does that with lwIP. Other tasks do not need the port: they get a TCP connection as messages in two queues (`include/stream_queue.h`).
`modules/fetch/` is an example: it adds TLS with mbedTLS and fetches files with HTTPS. `wire` only sees encrypted data. Each of the two tasks and each of the
two libraries can be updated while the others go on; the connection that is open at that moment ends, and `fetch` opens a new one. Limits:

- One connection at a time.
- There is no clock: certificates are checked against the date of the firmware (`do_time()` in `firmware/tasks/main.c`).
- A new version has 20 s to prove itself: `wire` by data from a connection, `fetch` by a fetched file. So the server must be reachable during an update.
- `fetch` trusts the public test certificate in `firmware/baremetal/certs.h`. Replace it.

To try it: `make test-tls test-trial` in QEMU. With a board, connected to this computer: `make NET_ADDRESS=... NET_MASK=... tls-packages`, then `tests/tls.py --board`.

### Using another module

    const module_need_t module_needs[] = {{MODULE_ID_MBEDTLS, 2}, {0, 0}};  /* v2 or newer */

    static int init(const core_api_t *core) {
        tls = core->find_module(MODULE_ID_MBEDTLS, 2);
        return tls ? 0 : -1;
    }

`modules/fingerprint/` does this. The firmware sets `.find_module = module_find` and must
start **and confirm** the needed module first. If the needed module is missing or was
rolled back, the loader skips this version without blaming it and starts an older one that
fits, if there is one.

### RISC-V

A module needs no changes in its source, only a package of its own. The `Makefile` builds it into `build/riscv` when `PORT` is a RISC-V board. The flags that matter are
`-march=rv32imc_zicsr_zifencei -mabi=ilp32 -mcmodel=medany -msmall-data-limit=0`; `tools/pack.py` sees the architecture and refuses what the loader cannot correct. A device refuses
a package for the other architecture ("for another processor"), so an update server must offer the right one.

### Using the FPU

    const module_need_t module_needs[] = {{FIRMOIRE_CPU_FPU, 1}, {0, 0}};

Build with `-mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=softfp`: this runs on Cortex-M4 and M7
with FPU (see `modules/filter/`). Level 2 is for `fpv5-sp-d16`, level 3 for double precision. The rest of
the M7's instructions gained nothing here. The packer refuses a module that uses more than Cortex-M3 has and does not
say so. A device installs and starts it only if the processor has the FPU **and** the firmware
has switched it on. If a later firmware does not, an older version without FPU takes over.

An RTOS must then save the FPU registers of each task: use its port for processors with FPU
(tested: FreeRTOS with `ARM_CM7/r0p1` on the STM32F746 and `ARM_CM4F` on the STM32F405; with `ARM_CM3` it crashes).
Each task that calls the module needs 72 bytes more stack for an interrupt, and another 64 for
a task switch. For devices without FPU, publish a second package from the same source, with the
same ID and another version number.

## Debugging a module

### After a crash

The device prints everything it knows at that moment: the cause, all registers, the top of the stack, and where the modules
concerned are. Save the output in a file and let `tools/crash.py` explain it. `--firmware` is the ELF file of the running firmware:

    crash: forbidden access, address 0x200022dc (cfsr 0x82)
    crash: r0 0x0 r1 0x0 r2 0x0 r3 0x0 r4 0x10978 r5 0x0 r6 0x202005f4 r7 0x200022dc
    ...
    crash: module 104 v2 is at 0x100040

    $ python3 tools/crash.py device.log --firmware build/tasks-protected.elf
    forbidden access, address 0x200022dc (cfsr 0x82)
    at    harm at modules/rogue/rogue.c:147, inlined into run at modules/rogue/rogue.c:190   [module 104 v2]
    probably called from (nearest first; some may be left over from earlier calls)
          body at firmware/tasks/main.c:650   [the firmware]
    registers
          ...

- **Keep the ELF files of everything you ship**, of modules and firmware. Without them, a crash stays a list of numbers. The tool finds the one for a module
  beside its package (`x.emod` and `x.elf`); other folders with `--modules`.
- **The callers are a guess.** The tool looks for return addresses in the copied part of the stack (48 words). Old ones may be among them, and distant ones missing.
- **If nobody reads the serial port:** the last crash is kept in `.noinit` until the power is switched off. After the reset, firmware can look at it with `crash_last()`
  (`include/firmoire_crash.h`), print it with `crash_print()` or send it somewhere, and then call `crash_forget()`. Only the last crash is kept.
- **The stack may contain secrets,** such as keys of a TLS connection, and they appear in the output. For products, build with `-DCRASH_STACK_WORDS=0`:
  the registers and the place remain, most of the callers do not. Registers can hold parts of a secret, too.
- **"some instructions before pc"**: the processor noticed a bad write late, so look at the code before that line. QEMU always reports the exact place.
- **Hangs are not crashes.** The watchdog resets the device without a record. Only a hanging protected task is reported, without registers.

If you only have the line `core: pc is in module 1 v3, offset 0x7c`, `python3 tools/symbols.py build/counter-v3.elf 0x7c` gives the line in the source.

### With GDB

Take the two addresses from the log line of the installation. The printed command
loads the symbols for the place where the module really is; breakpoints, backtraces and
variables then work as usual:

    install: module 1 v1 -> slot 0, flash 0x100040, ram 0x20200000, 19 relocations, slots used: 1
    $ python3 tools/symbols.py build/counter-v1.elf 0x100040 0x20200000
    add-symbol-file build/counter-v1.elf -s .text 0x100040 -s .data 0x20200000 -s .bss 0x2020000c

Use hardware breakpoints (`hbreak`): the code is in flash.

## Timeouts

The mbedTLS module has none. A peer that goes silent keeps `handshake()` and `read()` at
`TLS_WANT_READ` forever, so give up after a time of your choice and free the session.

## Receiving updates

`include/firmoire_update.h` receives a package over any byte stream. Feed it every byte until
it returns `UPDATE_COMPLETE`. There are two ways:

| | into RAM | straight into a slot |
|---|---|---|
| Set up | `update_init()` | `update_init_direct()` |
| When complete | `module_install()` on the buffer | `module_stream_end()` |
| RAM | the whole package (64 KB for mbedTLS) and 1.1 KB | 1.7 KB |
| A forged package | changes nothing | costs an erase, and perhaps an old superseded version; it never runs |
| Example | `firmware/live` | `firmware/ota`, in a FreeRTOS task while other tasks use the module |

`tools/update.py` is the other end of both.

The other end may send a delta instead of a package. The receiver rebuilds the package on
arrival, so the firmware does not notice:

    python3 tools/update.py send NEW.emod --old OLD.emod OLDER.emod   # uses the one that runs
    python3 tools/delta.py OLD.emod NEW.emod OUT.edelta               # for your own server

Keep the exact package files you release: a delta needs the old one, and packing the same
module again gives another signature. If the device has something else, it answers
`@refused delta`, and the whole package must be sent.

To start the new version without a reset, first free everything you got from the module and
make sure no task is inside it. Then `module_stop()`, `module_start()`, self-test and
`module_confirm()`. `replace()` in `firmware/ota/main.c` does this; on the STM32F746 the TLS
service was away for 0.65 s, including the end of the last connection and a self-test
handshake. If the new version crashes, resets lead back to the old one as usual.

Installing does not disturb running modules, except that erasing flash stops the whole CPU
on many chips: for 0.9 s on the STM32F746. To avoid that, call `module_prepare()` when a
pause is harmless, such as at boot after all modules are confirmed. It erases the next slots
in advance, for a version that needs as many slots as the current one. Then the longest pause during an update is below 0.5 ms. A package that is refused
after it went straight into a slot uses that slot up: the next one has to erase again.

### Over a network
`firmware/net` is a complete example, with lwIP and mbedTLS as modules. In QEMU: `make test-net`. With a board:

    python3 tools/update_server.py FOLDER      # offers the *.emod files in the folder

- The device asks by broadcast where the server is, connects with HTTPS, and reads `/modules.txt`: lines
  with module, version, the version a difference is made for (0: whole package), and the path. Any HTTPS server can offer
  these files. Then replace the search in `find_server()`; `tcp_connect()` also takes names.
- Copy a new package into the folder, and leave the old one there: then only the difference is sent.
- Without DHCP, build with `NET_ADDRESS=... NET_MASK=...`.
- A new device needs lwIP and mbedTLS once over another way, here the serial port.

A library that the updates depend on needs a stricter test than others: if a bad version is
confirmed, the next update never arrives. `module_on_trial()` tells when that matters. The firmware
then only calls `module_confirm()` after the new version has reached the server, and restarts if that takes too
long. Time without a cable does not count. If the server is down in exactly these 40 seconds, twice, a
good version is given up as well: `module_forget_bad()`, or a higher version number, brings it back.

Before use in a product: your own server certificate and CA (the ones here are public), and a real
clock, because `unix_time()` is a constant in this example.

## Signatures

A module runs with all privileges of the firmware, so whoever can install one controls the device. You decide who that is:

| `SIGNING=` | who can install modules | cost in the firmware |
|---|---|---|
| `ecdsa` (default) | whoever has your private key (ECDSA P-256) | 18 KB of flash, 6 KB of RAM |
| `none` | anyone who can send something to the device | nothing |
| `custom` | your own check decides | 3 KB of flash for the example with HMAC |

**ECDSA with your key.** Until you change it, the key is a test key that everybody has, and the build says so. `keys/README.md` shows how to make and replace your own:

    make SIGNING_KEY=my_key.pem

If the private key is in an HSM, a cloud service or on another computer, name a command instead of the file, and the public key for the firmware:

    make SIGN_COMMAND="./sign.sh" TRUSTED_KEYS=my_public_key.pem

The command gets the bytes to sign on its standard input and writes the signature of their SHA-256 to its standard output, as DER (which most tools and services give) or
as 64 bytes, r and s. You can also build without signing and sign later, elsewhere: `tools/pack.py sign PACKAGE --key ...` or `--sign-command ...`. It replaces an older signature,
so you can also sign packages that you got from others.

**No signature.** For experiments, or if packages only arrive in a way that you trust, such as a cable inside the device or a connection that already checks who sends:

    make SIGNING=none

Checksums (CRC-32) still find packages that were damaged by accident, but not a forged one. Such firmware accepts signed packages, too.

**Your own scheme.** Write one function, which gets the SHA-256 of the package and the signature, and a command that signs:

    bool firmoire_signature_good(const uint8_t digest[32], const uint8_t signature[FIRMOIRE_SIGNATURE_SIZE]);

    make SIGNING=custom VERIFY_SOURCES=my_check.c SIGN_COMMAND="./my_sign.py" SIGNATURE_SIZE=32

`tests/signing/hmac_check.c` and `hmac_sign.py` are a small example with a shared key. If the chip can also compute the hash, or your firmware has another crypto library, replace
all functions that the loader calls (first part of `include/firmoire_verify.h`).

- **Use the same settings for the firmware and its packages.** Firmware refuses packages of another scheme (except `none`, see above).
- **Changing the scheme takes a firmware update.** Modules that are already installed stay: the signature is only checked at installation.
- The settings work in the same way for Zephyr (`tools/zephyr.sh`, or `-DSIGNING=...` with CMake). `tools/build_module.py` has `--key` and `--sign-command`; without both, the package is not signed.
- The check with ECDSA needs about 1 KB of stack and no heap.

## Boot sequence

    board_init();
    registry_load(MY_VERSION);
    if (module_install(STAGING_ADDR) == INSTALL_OK) board_reset();
    const module_entry_t *m = module_start(MODULE_ID_MBEDTLS, &core_api);
    if (!m) ...                                 /* none usable: keep running, allow updates */
    const mbedtls_api_t *tls = m->exports;
    if (tls->size < sizeof *tls) ...            /* module older than your header */
    ... self-test ...
    module_confirm(MODULE_ID_MBEDTLS);          /* REQUIRED on every boot */

A version started twice in a row without `module_confirm()` is not started again:
a new version is rolled back, a proven one is skipped until the next power cycle.
Crashes, watchdog resets and `init()` errors all count. Confirm only after using
the module, or a version that breaks later will not be rolled back.
With several modules, start, test and confirm each before starting the next: a reset
counts against every module that is started but unconfirmed.

Finish a test with `board_exit(true)`, or `board_exit(false)` on failure.

## In your own project

`tests/standalone/` is a complete example. Compile into your firmware:

- `loader/loader.c`
- who may install modules (see "Signatures"), one of these:
  - ECDSA: `loader/verify/digest.c` and `verify.c`, and the file with your public key:
    `python3 tools/pack.py pubkeys firmoire_trusted_key public_key.c my_key.pem`.
    From mbedTLS 3.6 `library/`: `bignum bignum_core ecp ecp_curves ecdsa sha256 platform
    platform_util constant_time asn1parse asn1write`, with `loader/verify/config.h` as
    `MBEDTLS_CONFIG_FILE`. If your firmware contains another copy of mbedTLS, or the chip has a
    signature unit, write your own version of the functions in `firmoire_verify.h` instead
  - no signature: only `loader/verify/none.c`, nothing from mbedTLS
  - your own scheme: `loader/verify/digest.c`, your file, and from mbedTLS `sha256` and `platform_util`. With another size than 64 bytes, `-DFIRMOIRE_SIGNATURE_SIZE=...` for all files
- to receive packages: `loader/update.c` and `loader/delta.c`

Include paths: `include/`, and the directory of your own `board.h`, which provides

- the memory map: `SECTOR_SIZE`, `REGISTRY_ADDR`, `SLOT_ADDR`, `SLOT_SIZE`, `SLOT_COUNT`,
  `STAGING_SIZE` (the largest package `module_install()` accepts), `MODRAM_ADDR`,
  `MODRAM_SIZE`. `port/common/board_api.h` explains them. Keep your linker script away from
  the registry, the slots and the module RAM,
- `flash_erase()`, `flash_program()`, `board_reset()` and `kprintf()`, as described there,
- a section `.noinit` in the linker script that the startup code does not clear.

`PORTING.md` describes these step by step. Run `firmware/porttest` before anything else: it finds, for example, a flash driver
that leaves old instructions in the cache.

## How many slots?

A module takes as many adjacent slots as it needs, for 64 bytes, the image and 4 bytes per
relocation. So make slots small, but not smaller than what the flash erases at once: a slot
must not share an erase unit with another one. For example, 64 KB suits many QSPI chips; the
large sectors of an STM32F7 are 256 KB.

Count the slots that all your modules need together, double that, and add the largest module.
For modules of 3, 1 and 1 slots: 2 x 5 + 3 = 13. In simulated random updates of 200 sets of
modules, no update failed for lack of room with this many. The absolute minimum is each
module once plus the largest again, 8 in this example. But then free slots can end up scattered between
running modules, so that a large module no longer finds adjacent ones and its update is refused.
If all modules take one slot, one more slot than modules is enough. A module that waits for
another one can need one more for a while, for the older version that stands in.

`tools/plan.py` does this for your packages, and checks your numbers (add `--write-size` if your `board.h` defines `FLASH_WRITE_SIZE`):

    $ python3 tools/plan.py --slots 32 --ram 32K build/screen-v1.emod build/mbedtls.emod
    module 2 v1: 63076 bytes, 1 slot (96 % full), 368 bytes of RAM
    module 5 v1: 156472 bytes, 3 slots (79 % full), 576 bytes of RAM

    slots of 64 KB: 11 are enough for every update, and usually keep backups
      your 32: enough
    RAM for modules: 944 bytes, if new versions need no more than these
      your 32768: enough

With `--protected`, it rounds the RAM of each module up to a power of two, as firmware with memory protection does.

What is installed keeps running in any case. `module_prepare()` returns false if one of the
modules could not be updated at the moment, so a firmware can report that early.

An older version stays as a backup while there is room, and is given up when an update needs
the space.

## Updating the firmware itself

Firmoire does not do this; use a bootloader such as MCUboot, or a debugger. The modules stay
installed and run under the new firmware, without being sent again, if it

- keeps the memory map in `board.h`: `REGISTRY_ADDR`, `SECTOR_SIZE`, `MODRAM_*` and all `SLOT_*`.
  With another `SLOT_COUNT` or `REMOVED_COUNT` the registry counts as empty,
- lies outside the registry and the slots,
- still accepts what the modules need: the same `FIRMOIRE_ABI_MAJOR`, and `core_api_t` only
  extended at its end. A module that needs a newer ABI is skipped, not removed.

Pass a different number to `registry_load()` in each release. Then modules are not punished
for crashes that a bad firmware caused before the bootloader took it back. For this, `.noinit`
must survive the bootloader.

If a new firmware needs a newer module, send the module first: an old firmware can run it as
long as its API was only extended.

## Good to know

- The default target is a simulated board, QEMU `mps2-an385`: Cortex-M3, no FPU, 25 MHz (`CPU_HZ`), 1 MB of firmware RAM.
- newlib-nano. `malloc` uses the RAM between `.bss` and the main stack (64 KB).
  It is not task-safe.
- `kprintf` supports `%s %d %u %x %%` only, and is not task-safe. `%x` prints the `0x`.
- Define `SysTick_Handler`, `SVC_Handler` or `PendSV_Handler` to use them. Any
  other exception prints `FAULT` with the program counter and resets.
- QEMU keeps RAM and the simulated flash across `board_reset()`.
- QEMU has no entropy source. Mark a substitute clearly as test-only.
- Modules run on the caller's stack. For the mbedTLS module plan 3 KB plus your own
  use, 4 KB per task to be comfortable. Measured worst case is 2.4 KB: usually 1.8 KB,
  more when the random generator reseeds itself, once per 10000 uses. A short test
  won't show that peak.
  The screen module (LVGL) needs about 4.6 KB, so plan 7 KB for its task.
- Call `board_watchdog_start()` before `module_start()`, and feed it from your main loop:
  only a watchdog can recover from a module that hangs.
- Each TLS session needs a 16 KB heap block. Leave headroom for fragmentation.
- With an RTOS, start modules in a task: before the scheduler runs, FreeRTOS mutex and
  heap calls leave interrupts masked, and time does not advance.
- QEMU drops SysTicks (a third at 1 kHz in `firmware/screen`, more at 10 kHz), so uptime is not wall time.
  `make test-<name> RUNFLAGS="--icount 2"` ties time to instructions instead, which
  also gives much denser preemption.
- Linker symbols `_heap_end` (lowest main stack address) and `_estack` (top) allow
  stack painting. Variables in section `.noinit` survive `board_reset()`.
- TLS needs a clock: if `unix_time()` returns 0, every certificate is rejected.
