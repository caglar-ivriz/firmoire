/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* One task, no operating system; all memory from the firmware's heap. */
#ifndef LWIPOPTS_H
#define LWIPOPTS_H
#include <stddef.h>
#define NO_SYS                 1
#define SYS_LIGHTWEIGHT_PROT   0
#define LWIP_NETCONN           0
#define LWIP_SOCKET            0

void *module_malloc(size_t size);
void *module_calloc(size_t n, size_t size);
void module_free(void *p);
#define MEMP_MEM_MALLOC        1
#ifdef LWIP_2_2_0 /* set by the Makefile. With the wrong names, lwIP silently uses its own memory */
#define MEM_LIBC_MALLOC        1
#define mem_clib_malloc        module_malloc
#define mem_clib_calloc        module_calloc
#define mem_clib_free          module_free
#else                          /* since 2.2.1 */
#define MEM_CUSTOM_ALLOCATOR   1
#define MEM_CUSTOM_MALLOC      module_malloc
#define MEM_CUSTOM_CALLOC      module_calloc
#define MEM_CUSTOM_FREE        module_free
#endif
#define MEM_ALIGNMENT          4

#define LWIP_IPV4              1
#define LWIP_IPV6              0
#define LWIP_DHCP              1
#define LWIP_DHCP_DOES_ACD_CHECK 0 /* saves seconds after each start */
#define LWIP_DNS               1
#define LWIP_NETIF_HOSTNAME    1
#define IP_REASSEMBLY          0
#define IP_FRAG                0
#define TCP_MSS                1460
#define TCP_WND                (4 * TCP_MSS)
#define TCP_SND_BUF            (2 * TCP_MSS)
#define LWIP_STATS             0

/* Hard to guess, so that others cannot inject data */
#define LWIP_HOOK_TCP_ISN(local_ip, local_port, remote_ip, remote_port) module_random()
#endif
