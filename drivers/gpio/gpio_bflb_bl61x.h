/*
 * Copyright (c) 2026 MASSDRIVER EI (massdriver.space)
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_INCLUDE_DRIVERS_GPIO_GPIO_BFLB_H_
#define ZEPHYR_INCLUDE_DRIVERS_GPIO_GPIO_BFLB_H_

#ifdef __cplusplus
extern "C" {
#endif

#define GPIO_BFLB_FUNCTION_GPIO 11

#define GPIO_BFLB_TRIG_MODE_SYNC_LOW		0
#define GPIO_BFLB_TRIG_MODE_SYNC_HIGH		1
#define GPIO_BFLB_TRIG_MODE_SYNC_LEVEL		2
#define GPIO_BFLB_TRIG_MODE_SYNC_EDGE_BOTH	4

#define GPIO_BFLB_PIN_REG_SIZE		4
#define GPIO_BFLB_PIN_REG_SIZE_SHIFT	2
#define GPIO_BFLB_PIN_PER_PIN_SET_REG	32

#define GPIO_BFLB_MODE_GPIO_VALUE	0
#define GPIO_BFLB_MODE_GPIO_SETCLEAR	1
#define GPIO_BFLB_MODE_FIFO_VALUE	2
#define GPIO_BFLB_MODE_FIFO_SETCLEAR	3

#define GPIO_BFLB_PIN_REG(_base, _pin, _sect) (_base + GLB_GPIO_CFG0_OFFSET	\
		+ ((_pin + _sect * GPIO_BFLB_PIN_PER_PIN_SET_REG) << GPIO_BFLB_PIN_REG_SIZE_SHIFT))
#define GPIO_BFLB_PIN_SET_REG(_base, _reg, _sect) (_base + _reg + GPIO_BFLB_PIN_REG_SIZE * _sect)

#define GPIO_BFLB_FIFO_THRES		32
#define GPIO_BFLB_FIFO_THRES_MARGIN	4
#define GPIO_BFLB_FIFO_THRES_F		(128 - GPIO_BFLB_FIFO_THRES_MARGIN * 2)

enum gpio_bflb_section {
	SECTION_0 = 0,
	SECTION_1 = 1,
};

struct gpio_bflb_config {
	/* gpio_driver_config needs to be first */
	struct gpio_driver_config common;
	uintptr_t base;
	uint8_t ngpios;
	uint8_t drive_strength;
	enum gpio_bflb_section section;
	void (*irq_config_func)(const struct device *dev);
};

/* Globally shared data for all instances */
struct gpio_bflb_bl61x_global_data_s {
	const struct device **ports;
	size_t port_cnt;
	size_t ngpios;
	bool initialized;
};

extern struct gpio_bflb_bl61x_global_data_s gpio_bflb_bl61x_global_data;

#ifdef CONFIG_BFLB_WO
void gpio_bflb_common_bflb_wo_isr(void);
void gpio_bflb_common_init_bflb_wo(void);
void gpio_bflb_common_config_internal(const struct device *dev,
				      const gpio_pin_t pin, const gpio_flags_t flags,
				      const uint8_t mode);
#endif

#ifdef __cplusplus
}
#endif

#endif /* ZEPHYR_INCLUDE_DRIVERS_GPIO_GPIO_BFLB_H_ */
