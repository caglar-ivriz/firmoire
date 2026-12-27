/* Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0 */
/* Fixed MPU regions, instead of Zephyr's arch/arm/core/mpu/arm_mpu_regions.c, for the STM32F7. The devicetree adds two for the external memories there,
 * so with Zephyr's region for the internal RAM, a task could not have a library: of the 8 regions, 5 are for tasks. Without that region, the
 * processor's default map applies: the same cache settings, and no access for tasks. The difference: the firmware itself could run code from RAM. */
#include <zephyr/arch/arm/mpu/arm_mpu.h>
#include <zephyr/arch/arm/mpu/arm_mpu_mem_cfg.h>

static const struct arm_mpu_region mpu_regions[] = {
    MPU_REGION_ENTRY("FLASH_0", CONFIG_FLASH_BASE_ADDRESS, REGION_FLASH_ATTR(REGION_FLASH_SIZE)),
#ifdef SLOTS_IN_QSPI /* closed until port/stm32f746/qspi.c opens the slots. Index: QSPI_MPU_REGION */
    MPU_REGION_ENTRY("QSPI", 0x90000000, {REGION_256M | MPU_RASR_XN_Msk | P_NA_U_NA_Msk}),
#endif
};
const struct arm_mpu_config mpu_config = {.num_regions = ARRAY_SIZE(mpu_regions), .mpu_regions = mpu_regions};
