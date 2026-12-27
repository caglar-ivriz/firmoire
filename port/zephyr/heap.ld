/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* For osal/zephyr.c with memory protection: the heap, and behind it an aligned area for the memory of tasks. The heap gets the gap as well. */
firmoire_heap = .;
. = . + (ALIGN(ABSOLUTE(.) + CONFIG_FIRMOIRE_OSAL_HEAP - CONFIG_FIRMOIRE_OSAL_AREA, 32768) - ABSOLUTE(.));
firmoire_area = .;
. = . + CONFIG_FIRMOIRE_OSAL_AREA;
