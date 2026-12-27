# Security

## Report a problem

Please do not open a public issue for it. On GitHub, choose **Security**, then **Report a vulnerability**: only the maintainer sees the report.
Useful are the version or commit, the settings (`SIGNING`, RTOS, board, memory protection), and a package or a sequence of steps that shows it.

This is a project of one person, so there is no guaranteed time for an answer. Fixes are made for the newest version only.

## What Firmoire protects against

With the default settings (`SIGNING=ecdsa`) **and your own key**:

- **Foreign or changed packages.** Before a package becomes a module, its ECDSA P-256 signature over the whole package is checked. This is also true for differences: the package is put together first and then checked.
- **Going back to an old version.** A device refuses a package that is older than the installed one, or that has failed there (it keeps the last 8 modules with a failure). It also remembers the newest confirmed version of a module
  that was removed, for up to 16 modules (`REMOVED_COUNT`). If that list is full, it removes no further module rather than forget one.
- **Damaged packages, and power cuts during an update.** Lengths and addresses in a package are checked before they are used.

With memory protection (`tasks-protected`, MPU or PMP), a task cannot write to the memory of the firmware or of other tasks, and cannot stop the device. This limits the damage of a mistake or a break-in in one task.

## What it does not protect against

- **The public test key.** Everybody has `keys/test_private.pem`. Until you set `SIGNING_KEY`, anyone can sign for your device. The build says so. The certificates and keys of the TLS examples are public as well.
- **Somebody who can write to the flash**, with a debugger or directly to an external flash chip. The signature is checked only when a package is installed. At each start there is only a CRC-32, which finds accidents, not attacks.
  Use the read and debug protection of your chip. External flash cannot be protected that way.
- **Somebody who can read the flash or the connection.** Packages are signed, not encrypted.
- **A module that you signed.** Without memory protection it can do anything that the firmware can. With it, it can still read all of the flash, also secrets that the firmware keeps there.
- **Mixing up products.** A package does not say which product it is for. Products that share a key accept each other's packages: use a key for each, or refuse unknown module IDs.
- **Anyone at the connection, in these ways:**
  - Requests to remove a module are not signed. The library ignores them unless the firmware sets `update.remove`; the example `firmware/tasks` does.
  - A package that arrives in pieces is written to a free slot before its signature can be checked. A forged one never runs, but it costs an erase, and perhaps the older version that was kept as a backup.
  - Sending can keep the device busy.
- **A stolen key.** The remedy is new firmware without it, see [keys/README.md](keys/README.md).
- **Old firmware.** Firmoire does not update the firmware itself. The bootloader has to check its signature and refuse older versions.
- **An erased registry.** What the device remembers is in its flash. After a complete erase, or with firmware that has another `SLOT_COUNT` or `REMOVED_COUNT`, it begins anew.
- **Attacks on the hardware**, such as disturbing the supply voltage, or measuring the power that a computation takes.

With `SIGNING=none` anyone who can send something controls the device. With `SIGNING=custom` you get what your check does.

## Before you use it in a product

1. Make your own key, and keep it off the build machine if you can: [keys/README.md](keys/README.md).
2. Accept only the module IDs that you use, and set `update.remove` only if you need it.
3. Switch on the read and debug protection of the chip.
4. Crash reports contain a part of the stack, perhaps with secrets. `CRASH_STACK_WORDS=0` leaves it out.
5. Read "Known limits" and "Not tested" in [TESTING.md](TESTING.md). Nobody outside the project has reviewed the security.
