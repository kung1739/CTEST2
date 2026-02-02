/*
 * Copyright (c) 2025 Texas Instruments Incorporated
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/devicetree.h>
#include <zephyr/sys/util.h>
#include <zephyr/sys/device_mmio.h>
#include <zephyr/arch/common/sys_io.h>

#define K3_UNLOCK_CONTROL_MODULE_(node_id)                                                         \
	const uint32_t conf_##node_id[] = DT_PROP(node_id, ti_unlock_config);                      \
	base = DT_REG_ADDR(node_id);                                                               \
	device_map(&base, base, DT_REG_SIZE(node_id), K_MEM_CACHE_NONE);                           \
	BUILD_ASSERT(DT_PROP_LEN(node_id, ti_unlock_config) % 2 == 0,                              \
		     "unlock configuration must be in pairs");                                     \
	for (size_t i = 0; i < DT_PROP_LEN(node_id, ti_unlock_config); i += 2) {                   \
		sys_write32(conf_##node_id[i + 1], base + conf_##node_id[i]);                      \
	}                                                                                          \
	IF_ENABLED(CONFIG_MMU, (k_mem_unmap_phys_bare((uint8_t *)base, DT_REG_SIZE(node_id));))

#define K3_UNLOCK_CONTROL_MODULE(node_id)                                                          \
	IF_ENABLED(DT_NODE_HAS_PROP(node_id, ti_unlock_config),                                    \
		   (K3_UNLOCK_CONTROL_MODULE_(node_id)))

void k3_unlock_all_ctrl_partitions(void)
{
	uintptr_t base;

	DT_FOREACH_STATUS_OKAY(ti_control_module, K3_UNLOCK_CONTROL_MODULE);
}
