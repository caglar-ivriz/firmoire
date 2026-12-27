/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Loader API for firmware. Calls must never overlap. They may come from
 * different contexts, such as module_start() before the scheduler and
 * module_confirm() later in a task. The loader needs the port functions
 * declared in board.h. */
#ifndef FIRMOIRE_LOADER_H
#define FIRMOIRE_LOADER_H
#include <stdbool.h>
#include "firmoire_abi.h"

typedef enum {
    INSTALL_NONE,     /* no package there, or not newer than what is known */
    INSTALL_OK,       /* installed; it runs after the next reset */
    INSTALL_REJECTED, /* invalid package or no room; reason is logged */
} install_result_t;

/* Load the slot registry. Call once, first.
 * core_version: of your firmware; any number that is different in each release. Failed starts
 * under another firmware do not count against a module, because that firmware may have
 * caused them. */
void registry_load(uint32_t core_version);

/* The package must be signed with one of the trusted keys (firmoire_verify.h), and must not
 * change during the call.
 * Install the package at a memory-mapped, word-aligned address, if its version
 * is higher than every known version of the same module. Versions marked bad
 * count as known, so a broken package is not installed again and again. */
install_result_t module_install(uint32_t staged_addr);

/* The same without a copy of the package in RAM: it goes to its slots while it arrives, and
 * is checked at the end. Until then the slots count as empty, so whatever arrives, it never
 * runs. In contrast to module_install(), a forged package does cost an erase, and an old
 * superseded version may be given up for it.
 * accept: may refuse a module before anything is changed; NULL accepts all.
 * write: false after an error or if there is nothing to do; call end() to learn which.
 * begin() may be called at any time and forgets an unfinished package. */
void module_stream_begin(bool (*accept)(uint32_t module_id));
bool module_stream_write(const void *data, uint32_t len);
install_result_t module_stream_end(void);

/* Start the newest usable version of a module and return its entry, or NULL if
 * there is none; the firmware should then keep running so that it can install
 * an update. The module must not be running already.
 *
 * RESETS the device if init() reports an error. A version that is started twice
 * in a row without module_confirm() is not started a third time:
 *  - never confirmed before: marked bad for good, the older version takes over;
 *  - confirmed earlier: passed over until the next power cycle.
 * A reset counts against every module started but not yet confirmed. So with
 * several modules, start, test and confirm each one before starting the next;
 * otherwise a crash in one also condemns the others. */
const module_entry_t *module_start(uint32_t module_id, const core_api_t *api);

/* Optional: a firmware that defines module_enter() runs the code of its modules itself, for instance in a task without
 * privileges (firmware/tasks). module_start() then calls it instead of init(), after the variables of the module were set, and
 * module_stop() does not call deinit(): the firmware has done that before. */
typedef struct {
    uint32_t id, version;
    const module_entry_t *entry;
    uint32_t image, image_size; /* address and size in flash */
    uint32_t ram, ram_size;     /* with MODRAM_REGIONS in board.h: 0, or a power of two from 32, and ram is a multiple of it */
    uint32_t need_count, needs[FIRMOIRE_MAX_NEEDS]; /* IDs of the modules it uses. They run */
} module_place_t;
typedef enum {
    MODULE_HEALTHY,   /* init() was successful: module_start() returns the module */
    MODULE_BROKEN,    /* it was not, and the module may have left something behind: the device resets */
    MODULE_CONTAINED, /* it was not, but nothing of the module is left: counts as a failed start, and module_start() tries
                       * again or goes back to an older version, without a reset */
    MODULE_LEFT_OUT,  /* not the module's fault: does not count, and module_start() returns NULL */
    MODULE_NOT_NOW,   /* the same, but module_start() tries an older version */
} module_init_t;
module_init_t module_enter(const module_place_t *place, const core_api_t *api) __attribute__((weak));

/* Declare the running version healthy. Required on every boot, after your own
 * self-test of the module and before any deliberate reset. Does nothing while the module uses a
 * lent one that is not confirmed: confirm that one first. */
void module_confirm(uint32_t module_id);

/* True if the running version was never confirmed and a confirmed older one would take over if it
 * fails. Then test it thoroughly before module_confirm(), even in ways that may fail for other reasons:
 * for a network library, whether the update server can be reached. If this is false, such a
 * test gains nothing: there is nothing to go back to, or the version has passed before. */
bool module_on_trial(uint32_t module_id);
/* Before its start: true if the version that would be started is confirmed, and was also confirmed after its last start since power-on, if any.
 * Then it can be started together with others. Otherwise start it alone: if the device resets, it is clear which one is to blame. */
bool module_is_settled(uint32_t id);

/* Stop a running module, to start a newly installed version without a reset:
 *     if (module_install(package) == INSTALL_OK && module_stop(id))
 *         ... module_start(id, api), self-test, module_confirm(id)
 * Before the call, free everything obtained from the module, make sure that no task or
 * interrupt is inside it, and forget its exports. If the new version crashes, the resets
 * lead back to the old one as usual. Returns false if it does not run, or if a running
 * module needs it: stop that one first. */
bool module_stop(uint32_t module_id);

/* Normally a module that others need must be confirmed before they start, so it has to pass its test without them. After
 * module_lend(), they can use the running module before that, and be its test. Until it is confirmed, a failure of one
 * that uses it does not count against that one. So if one fails: stop both and start the lent one again, which counts its
 * attempts and finally goes back to its older version. Ends with module_stop() and module_confirm(). False: it does not run. */
bool module_lend(uint32_t module_id);

/* Gives all variables of a running module their initial values, as before init(). For firmware with module_enter(), which
 * then calls init() again. Nothing may be inside the module. False: it does not run. */
bool module_reset_variables(uint32_t module_id);

/* Running version. Returns 0 if the module is not running. */
int module_running_version(uint32_t module_id, uint32_t *version);

/* What a running module says it was made from, such as "Mbed TLS 3.6.8", or "": see MODULE_CONTAINS(). Valid until it is stopped. */
const char *module_contents(uint32_t module_id);

/* Exports of a running, confirmed module of at least this version, or NULL. */
const void *module_find(uint32_t module_id, uint32_t min_version);

/* Erases what the next installation will need, so that it does not have to: an erase stops
 * the whole CPU for up to seconds on many chips. Without this call, installing still works.
 * Call it when such a pause is harmless, after all modules were started and confirmed.
 * Returns quickly if nothing is to be done. It prepares room for a new version of each module
 * that is as large as the current one, for the next installation. If necessary, superseded
 * versions are given up now instead of during the installation. Returns false if one of the
 * modules has no room for an update, or on a flash error. Not while a package arrives by module_stream_write(): that
 * package would be rejected. */
bool module_prepare(void);

/* All installed modules, also those that firmware does not know in advance: sets *id to the next higher ID, or returns
 * false after the last one.  for (uint32_t id = 0; module_next(&id);) ... */
bool module_next(uint32_t *id);

/* Which module contains this code address, and where in its image. The fault handler prints
 * this. tools/symbols.py finds the source line. */
bool module_at(uint32_t address, uint32_t *module_id, uint32_t *version, uint32_t *offset);

/* Copy a part of an installed package as it was before its addresses were corrected, without
 * the signature. For deltas (firmoire_delta.h). Returns false if that version is not installed
 * or the range is outside. The caller must check the data: it is not verified here. */
bool module_read(uint32_t module_id, uint32_t version, uint32_t offset, void *buf, uint32_t len);

/* Remove all versions of a module that is no longer used, to free its slots and RAM.
 * Returns false if it runs in this boot (call this instead of module_start()), if the
 * registry could not be written, or if it is full: it remembers the highest confirmed version of 16 removed modules
 * (REMOVED_COUNT in board.h), and refuses older ones from then on. Nothing else ever frees the last versions of a module,
 * so refuse packages for modules that your firmware does not use. */
bool module_remove(uint32_t module_id);

/* Forget the versions marked bad, so that they can be installed again. */
void module_forget_bad(uint32_t module_id);

/* Allow versions again that are older than the one that was removed. This also makes room in that list. An old version may
 * have a known weakness: only call this if you know who asks for it. False if the registry could not be written. */
bool module_forget_removed(uint32_t module_id);
#endif
