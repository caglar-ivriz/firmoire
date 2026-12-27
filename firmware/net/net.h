/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Update checks over Ethernet: finds the update server, asks it over HTTPS for its list of
 * packages, and streams a newer one into its slots. Uses the lwIP and the mbedTLS module. */
#ifndef NET_H
#define NET_H
#include <stdbool.h>
#include "lwip_module.h"
#include "mbedtls_module.h"

#define LINK_DOWN_REASON "no cable"

/* Call often, always: frames in and out, timers, watchdog. */
void net_pump(void);
bool net_start(const lwip_api_t *api); /* after the module's init */
void net_stop(void);                   /* before the module is stopped */
bool net_tls_start(const mbedtls_api_t *api);
void net_tls_stop(void);
bool net_link(void);
uint32_t net_address(void);
const char *net_problem(void);         /* why the last call failed */

typedef struct { uint32_t id, version, from; char path[48]; } offer_t; /* from: 0, or a delta from this version */
/* Asks the server for its list. wanted() is called for every line. Without TLS yet, it only
 * connects. Returns false if that failed. */
bool net_check(void (*wanted)(const offer_t *offer));
/* Sends the content of a file on the server to sink, which may refuse it. */
bool net_fetch(const char *path, bool (*sink)(const uint8_t *data, uint32_t len, uint32_t total));
#endif
