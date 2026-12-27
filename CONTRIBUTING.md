# Contributing

Reports, questions and pull requests are welcome. Security problems: please see [SECURITY.md](SECURITY.md) instead of opening an issue.

**A report** is most useful with the board or `PORT`, the RTOS, the commit, and the output of the device, including a crash report if there is one.

**Before a larger change**, open an issue first, so that nobody works in vain. Very welcome: other boards (above all a real Cortex-M33 or RISC-V chip) and other RTOS. [PORTING.md](PORTING.md) describes both, and
`firmware/porttest` and `firmware/osaltest` tell whether a port works.

**A pull request**

1. Does one thing, and says why.
2. Comes with a test that fails without the change, if it changes what the code does.
3. Passes the tests. `make deps` once, then:

       make -j4 test-smoke test-loader test-packer     # a few minutes
       make -j4 test                                   # everything on a Cortex-M3 and M7

   After changes in `loader/`, `osal/` or `port/`, also `make PORT=qemu_an505 test` and `make PORT=qemu_virt test`. If you cannot run something, say so.
4. Updates the documents that it makes wrong, and `CHANGELOG.md` if users will notice it.

**Style:** C11 without compiler warnings, short functions, and comments that say why rather than what. The loader has no heap and no dependencies except the signature check; please keep it so.
Changes to `core_api_t` or `task_services_t` only add at the end, so that installed modules keep working.

**Licence:** contributions are under the [Apache License 2.0](LICENSE), like the project (section 5 of the licence). New source files begin with

    /* Copyright YEAR NAME. SPDX-License-Identifier: Apache-2.0 */

Do not copy code from elsewhere without saying where it comes from and under which licence.
