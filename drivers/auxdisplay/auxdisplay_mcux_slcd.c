/*
 * Copyright 2026 NXP
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT nxp_mcux_slcd

#include <zephyr/device.h>
#include <zephyr/drivers/auxdisplay.h>
#include <zephyr/drivers/clock_control.h>
#include <zephyr/drivers/pinctrl.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>

#include <errno.h>
#include <string.h>

#include <soc.h>

#include <fsl_clock.h>
#include <fsl_slcd.h>

#include "mcux_slcd_lcd.h"

LOG_MODULE_REGISTER(auxdisplay_mcux_slcd, CONFIG_AUXDISPLAY_LOG_LEVEL);

struct auxdisplay_mcux_slcd_config {
	LCD_Type *base;
	const struct pinctrl_dev_config *pincfg;
	const struct device *clock_dev;
	clock_control_subsys_t clock_subsys;
	struct auxdisplay_capabilities capabilities;
	slcd_duty_cycle_t duty_cycle;
	slcd_load_adjust_t load_adjust;
	uint32_t clk_cfg_div;
	slcd_clock_prescaler_t clk_cfg_prescaler;
	bool clk_cfg_fastrate;
#if !(defined(FSL_FEATURE_SLCD_LP_CONTROL) && FSL_FEATURE_SLCD_LP_CONTROL)
	slcd_clock_src_t clk_cfg_src;
#endif
	void (*irq_config_func)(const struct device *dev);
	const uint8_t *com_pins;
	uint8_t com_pins_cnt;
	const uint8_t *d_pins;
	uint8_t d_pins_cnt;
};

#if CONFIG_AUXDISPLAY_LOG_LEVEL >= LOG_LEVEL_DBG
static void mcux_slcd_dump_slcd_cfg(const struct auxdisplay_mcux_slcd_config *cfg,
				    const slcd_config_t *slcd_cfg)
{
	LOG_DBG("slcd_cfg: displayMode=%u dutyCycle=%u lowPowerBehavior=%u loadAdjust=%u",
		(unsigned int)slcd_cfg->displayMode, (unsigned int)slcd_cfg->dutyCycle,
		(unsigned int)slcd_cfg->lowPowerBehavior, (unsigned int)slcd_cfg->loadAdjust);

#if defined(FSL_FEATURE_SLCD_LP_CONTROL) && FSL_FEATURE_SLCD_LP_CONTROL
	LOG_DBG("slcd_cfg: clkPrescaler=%u", (unsigned int)slcd_cfg->clkPrescaler);
#else
	if (slcd_cfg->clkConfig != NULL) {
		LOG_DBG("slcd_cfg: clkSource=%u altClkDivider=%u clkPrescaler=%u",
			(unsigned int)slcd_cfg->clkConfig->clkSource,
			(unsigned int)slcd_cfg->clkConfig->altClkDivider,
			(unsigned int)slcd_cfg->clkConfig->clkPrescaler);
#if defined(FSL_FEATURE_SLCD_HAS_FAST_FRAME_RATE) && FSL_FEATURE_SLCD_HAS_FAST_FRAME_RATE
		LOG_DBG("slcd_cfg: fastFrameRateEnable=%u",
			(unsigned int)slcd_cfg->clkConfig->fastFrameRateEnable);
#endif
	}
#endif

	LOG_DBG("slcd_cfg: low_en=0x%08x high_en=0x%08x low_bp=0x%08x high_bp=0x%08x",
		slcd_cfg->slcdLowPinEnabled, slcd_cfg->slcdHighPinEnabled,
		slcd_cfg->backPlaneLowPin, slcd_cfg->backPlaneHighPin);
	LOG_DBG("slcd_cfg: faultConfig=%p", slcd_cfg->faultConfig);

	LOG_DBG("slcd_cfg: com_pins=");
	for (int i = 0; i < cfg->com_pins_cnt; i++) {
		LOG_DBG("\t %u", (unsigned int)cfg->com_pins[i]);
	}

	LOG_DBG("slcd_cfg: d_pins=");
	for (int i = 0; i < cfg->d_pins_cnt; i++) {
		LOG_DBG("%u", (unsigned int)cfg->d_pins[i]);
	}
}
#endif

static void dump_slcd(LCD_Type *base, const uint8_t *com, const uint8_t *d)
{
	printk("GCR=0x%08x (LCDEN=%d PADSAFE=%d)\n", base->GCR,
	       (base->GCR & LCD_GCR_LCDEN_MASK) != 0, (base->GCR & LCD_GCR_PADSAFE_MASK) != 0);

	for (int i = 0; i < 4; i++) {
		printk("WF[COM%d pin %u]=0x%02x\n", i, com[i], base->WF8B[com[i]]);
	}
	for (int i = 0; i < 8; i++) {
		printk("WF[D%d pin %u]=0x%02x\n", i, d[i], base->WF8B[d[i]]);
	}
}

struct auxdisplay_mcux_slcd_data {
	int16_t cursor_x;
	int16_t cursor_y;
	uint8_t digits[CONFIG_AUXDISPLAY_MCUX_SLCD_MAX_DIGITS];
	bool colon;
	bool enabled;
	uint8_t last_applied_digits[CONFIG_AUXDISPLAY_MCUX_SLCD_MAX_DIGITS];
	bool last_applied_colon;
	bool last_applied_valid;
};

#if !(defined(FSL_FEATURE_SLCD_LP_CONTROL) && FSL_FEATURE_SLCD_LP_CONTROL)
#define MCUX_SLCD_CLK_SRC_MAP(token)        UTIL_CAT(MCUX_SLCD_CLK_SRC_, token)
#define MCUX_SLCD_CLK_SRC_SLCD_CLK_ERCLK32K kSLCD_DefaultClk
#define MCUX_SLCD_CLK_SRC_SLCD_CLK_MCGIRCLK kSLCD_AlternateClk1
#if defined(FSL_FEATURE_SLCD_HAS_MULTI_ALTERNATE_CLOCK_SOURCE) &&                                  \
	FSL_FEATURE_SLCD_HAS_MULTI_ALTERNATE_CLOCK_SOURCE
#define MCUX_SLCD_CLK_SRC_SLCD_CLK_OSCERCLK kSLCD_AlternateClk2
#else
/* If the SoC doesn't support a second alternate clock, map OSCERCLK to AlternateClk1.
 * DTS should not select OSCERCLK in this case.
 */
#define MCUX_SLCD_CLK_SRC_SLCD_CLK_OSCERCLK kSLCD_AlternateClk1
#endif

static int mcux_slcd_alt_div_from_dt(uint32_t div, slcd_alt_clock_div_t *out)
{
	switch (div) {
	case 1:
		*out = kSLCD_AltClkDivFactor1;
		return 0;
	case 64:
		*out = kSLCD_AltClkDivFactor64;
		return 0;
	case 256:
		*out = kSLCD_AltClkDivFactor256;
		return 0;
	case 512:
		*out = kSLCD_AltClkDivFactor512;
		return 0;
	default:
		return -EINVAL;
	}
}
#endif

static void auxdisplay_mcux_slcd_isr(const struct device *dev)
{
	const struct auxdisplay_mcux_slcd_config *cfg = dev->config;
	uint32_t status = SLCD_GetInterruptStatus(cfg->base);

	LOG_DBG("slcd isr");

	if (status != 0U) {
		SLCD_ClearInterruptStatus(cfg->base, status);
	}
}

static void mcux_slcd_apply(const struct device *dev, bool force)
{
	const struct auxdisplay_mcux_slcd_config *cfg = dev->config;
	struct auxdisplay_mcux_slcd_data *data = dev->data;

	if (!force && data->last_applied_valid &&
	    (memcmp(data->digits, data->last_applied_digits,
		    CONFIG_AUXDISPLAY_MCUX_SLCD_MAX_DIGITS) == 0) &&
	    (data->colon == data->last_applied_colon)) {
		return;
	}

	mcux_slcd_lcd_apply(cfg->base, cfg->d_pins, data->digits, data->colon);
	memcpy(data->last_applied_digits, data->digits, CONFIG_AUXDISPLAY_MCUX_SLCD_MAX_DIGITS);
	data->last_applied_colon = data->colon;
	data->last_applied_valid = true;
}

static int auxdisplay_mcux_slcd_display_on(const struct device *dev)
{
	const struct auxdisplay_mcux_slcd_config *cfg = dev->config;
	struct auxdisplay_mcux_slcd_data *data = dev->data;

	data->enabled = true;
	SLCD_StartDisplay(cfg->base);
	/* Force an apply when enabling the display to ensure frontplane is updated. */
	mcux_slcd_apply(dev, true);
	return 0;
}

static int auxdisplay_mcux_slcd_display_off(const struct device *dev)
{
	const struct auxdisplay_mcux_slcd_config *cfg = dev->config;
	struct auxdisplay_mcux_slcd_data *data = dev->data;

	data->enabled = false;
	SLCD_StopDisplay(cfg->base);
	return 0;
}

static int auxdisplay_mcux_slcd_cursor_position_set(const struct device *dev,
						    enum auxdisplay_position type, int16_t x,
						    int16_t y)
{
	const struct auxdisplay_mcux_slcd_config *cfg = dev->config;
	struct auxdisplay_mcux_slcd_data *data = dev->data;
	uint32_t max_digits =
		MIN((uint32_t)mcux_slcd_lcd_max_digits(), (uint32_t)ARRAY_SIZE(data->digits));
	uint32_t max_cells;
	uint32_t cursor;

	if (type == AUXDISPLAY_POSITION_RELATIVE) {
		x += data->cursor_x;
		y += data->cursor_y;
	} else if (type == AUXDISPLAY_POSITION_RELATIVE_DIRECTION) {
		return -EINVAL;
	}

	if (x < 0 || y < 0) {
		return -EINVAL;
	}
	if (x >= cfg->capabilities.columns || y >= cfg->capabilities.rows) {
		return -EINVAL;
	}

	if (cfg->capabilities.columns == 0U || cfg->capabilities.rows == 0U) {
		return -EINVAL;
	}

	max_cells = MIN(max_digits,
			(uint32_t)cfg->capabilities.columns * (uint32_t)cfg->capabilities.rows);
	cursor = (uint32_t)y * (uint32_t)cfg->capabilities.columns + (uint32_t)x;
	if (cursor >= max_cells) {
		return -EINVAL;
	}

	data->cursor_x = x;
	data->cursor_y = y;
	return 0;
}

static int auxdisplay_mcux_slcd_cursor_position_get(const struct device *dev, int16_t *x,
						    int16_t *y)
{
	struct auxdisplay_mcux_slcd_data *data = dev->data;

	*x = data->cursor_x;
	*y = data->cursor_y;
	return 0;
}

static int auxdisplay_mcux_slcd_capabilities_get(const struct device *dev,
						 struct auxdisplay_capabilities *capabilities)
{
	const struct auxdisplay_mcux_slcd_config *cfg = dev->config;

	memcpy(capabilities, &cfg->capabilities, sizeof(*capabilities));
	return 0;
}

static int auxdisplay_mcux_slcd_clear(const struct device *dev)
{
	struct auxdisplay_mcux_slcd_data *data = dev->data;

	memset(data->digits, 0, sizeof(data->digits));
	data->colon = false;
	data->cursor_x = 0;
	data->cursor_y = 0;

	mcux_slcd_apply(dev, false);
	return 0;
}

static int auxdisplay_mcux_slcd_write(const struct device *dev, const uint8_t *ch, uint16_t len)
{
	const struct auxdisplay_mcux_slcd_config *cfg = dev->config;
	struct auxdisplay_mcux_slcd_data *data = dev->data;
	uint32_t i;
	uint32_t max_digits =
		MIN((uint32_t)mcux_slcd_lcd_max_digits(), (uint32_t)ARRAY_SIZE(data->digits));
	uint32_t columns = MIN((uint32_t)cfg->capabilities.columns, max_digits);
	uint32_t rows = cfg->capabilities.rows;
	uint32_t max_cells;
	/* When true, the next encoded digit gets DP set ("leading dot"). */
	bool allow_dot = false;
	bool colon_seen = false;

	if (columns == 0U || rows == 0U) {
		return -EINVAL;
	}

	max_cells = MIN(max_digits, columns * rows);

	for (i = 0; i < len; i++) {
		uint32_t cursor = (uint32_t)data->cursor_y * columns + (uint32_t)data->cursor_x;

		if (cursor >= max_cells) {
			data->cursor_x = 0;
			data->cursor_y = 0;
			cursor = 0U;
		}

		/* Colon segment support.
		 * Policy: treat ':' as a formatting character (does not advance cursor).
		 * Colon state is derived from the contents of this write() call.
		 */
		if (ch[i] == ':') {
			if (mcux_slcd_lcd_col_pos_allow((int)cursor)) {
				colon_seen = true;
			}
			continue;
		}

		/* Dot support.
		 * - If '.' appears after at least one digit (cursor > 0), attach DP to the
		 *   previous digit.
		 * - If '.' appears before any digit (cursor == 0), treat it as a request
		 *   to enable DP on the next digit.
		 * Policy: '.' does not advance cursor.
		 */
		if (ch[i] == '.') {
			if (cursor == 0U) {
				if (mcux_slcd_lcd_dot_pos_allow(0)) {
					allow_dot = true;
				}
			} else {
				uint32_t prev = cursor - 1U;

				if (mcux_slcd_lcd_dot_pos_allow((int)prev)) {
					/* DP is an internal segment bit; reuse encode_char() to
					 * obtain its mask.
					 */
					data->digits[prev] |= mcux_slcd_lcd_encode_char(' ', true);
				}
			}

			continue;
		}

		data->digits[cursor] = mcux_slcd_lcd_encode_char(ch[i], allow_dot);
		allow_dot = false;

		if (((uint32_t)data->cursor_x + 1U) < columns) {
			data->cursor_x++;
		} else {
			data->cursor_x = 0;
			if (((uint32_t)data->cursor_y + 1U) < rows) {
				data->cursor_y++;
			} else {
				data->cursor_y = 0;
			}
		}
	}

	data->colon = colon_seen;

	mcux_slcd_apply(dev, false);
	if (CONFIG_AUXDISPLAY_LOG_LEVEL >= LOG_LEVEL_DBG) {
		k_sleep(K_SECONDS(3));
		dump_slcd(cfg->base, cfg->com_pins, cfg->d_pins);
	}
	return 0;
}

static DEVICE_API(auxdisplay, auxdisplay_mcux_slcd_api) = {
	.display_on = auxdisplay_mcux_slcd_display_on,
	.display_off = auxdisplay_mcux_slcd_display_off,
	.cursor_position_set = auxdisplay_mcux_slcd_cursor_position_set,
	.cursor_position_get = auxdisplay_mcux_slcd_cursor_position_get,
	.capabilities_get = auxdisplay_mcux_slcd_capabilities_get,
	.clear = auxdisplay_mcux_slcd_clear,
	.write = auxdisplay_mcux_slcd_write,
};

static int auxdisplay_mcux_slcd_init(const struct device *dev)
{
	const struct auxdisplay_mcux_slcd_config *cfg = dev->config;
	struct auxdisplay_mcux_slcd_data *data = dev->data;
	slcd_config_t slcd_cfg;
	uint32_t low_en = 0U, high_en = 0U;
	uint32_t low_bp = 0U, high_bp = 0U;
	int ret;

	if (cfg->pincfg != NULL) {
		ret = pinctrl_apply_state(cfg->pincfg, PINCTRL_STATE_DEFAULT);
		if (ret != 0) {
			return ret;
		}
	}

	if (!device_is_ready(cfg->clock_dev)) {
		LOG_ERR("clock control device not ready");
		return -ENODEV;
	}

	ret = clock_control_on(cfg->clock_dev, cfg->clock_subsys);
	if (ret != 0) {
		return ret;
	}

	uint32_t rate;
	int r = clock_control_get_rate(cfg->clock_dev, cfg->clock_subsys, &rate);

	LOG_INF("SLCD clock_control_get_rate ret=%d rate=%u", r, rate);

	SLCD_GetDefaultConfig(&slcd_cfg);

	/* 4 backplanes => default is 1/4 duty, but allow DT override */
	slcd_cfg.displayMode = kSLCD_NormalMode;
	slcd_cfg.dutyCycle = cfg->duty_cycle;
	slcd_cfg.lowPowerBehavior = kSLCD_EnabledInWaitStop;
	slcd_cfg.loadAdjust = cfg->load_adjust;

#if defined(FSL_FEATURE_SLCD_LP_CONTROL) && FSL_FEATURE_SLCD_LP_CONTROL
	/* Low-power variants use a simplified clock model. */
	slcd_cfg.clkPrescaler = cfg->clk_cfg_prescaler;
#else
	slcd_clock_config_t clk_cfg;
	slcd_alt_clock_div_t alt_div;

	ret = mcux_slcd_alt_div_from_dt(cfg->clk_cfg_div, &alt_div);
	if (ret != 0) {
		LOG_ERR("unsupported clk-cfg-div %u", cfg->clk_cfg_div);
		return ret;
	}

	clk_cfg.clkSource = cfg->clk_cfg_src;
	clk_cfg.altClkDivider = alt_div;
	clk_cfg.clkPrescaler = cfg->clk_cfg_prescaler;
#if defined(FSL_FEATURE_SLCD_HAS_FAST_FRAME_RATE) && FSL_FEATURE_SLCD_HAS_FAST_FRAME_RATE
	clk_cfg.fastFrameRateEnable = cfg->clk_cfg_fastrate;
#endif

	slcd_cfg.clkConfig = &clk_cfg;
#endif

	/* Enable pins and set which ones are backplanes */
	for (size_t i = 0; i < cfg->com_pins_cnt; i++) {
		uint8_t pin = cfg->com_pins[i];

		if (pin < 32) {
			low_en |= BIT(pin);
			low_bp |= BIT(pin);
		} else {
			high_en |= BIT(pin - 32U);
			high_bp |= BIT(pin - 32U);
		}
	}
	for (size_t i = 0; i < cfg->d_pins_cnt; i++) {
		uint8_t pin = cfg->d_pins[i];

		if (pin < 32) {
			low_en |= BIT(pin);
		} else {
			high_en |= BIT(pin - 32U);
		}
	}

	slcd_cfg.slcdLowPinEnabled = low_en;
	slcd_cfg.slcdHighPinEnabled = high_en;
	slcd_cfg.backPlaneLowPin = low_bp;
	slcd_cfg.backPlaneHighPin = high_bp;
	slcd_cfg.faultConfig = NULL;

#if CONFIG_AUXDISPLAY_LOG_LEVEL >= LOG_LEVEL_DBG
	mcux_slcd_dump_slcd_cfg(cfg, &slcd_cfg);
#endif

	SLCD_Init(cfg->base, &slcd_cfg);

	if (cfg->irq_config_func != NULL) {
		cfg->irq_config_func(dev);
	}

	/* COM0..COM7 are phases A..H */
	ret = mcux_slcd_lcd_backplane_setting(cfg->base, cfg->com_pins, cfg->com_pins_cnt);
	if (ret != 0) {
		LOG_ERR("unsupported com_pins %u", cfg->com_pins_cnt);
		return ret;
	}

	/* Clear frontplanes */
	memset(data->digits, 0, sizeof(data->digits));
	for (size_t i = 0; i < cfg->d_pins_cnt; i++) {
		SLCD_SetFrontPlaneSegments(cfg->base, cfg->d_pins[i], 0U);
	}

	data->cursor_x = 0;
	data->cursor_y = 0;
	data->colon = false;
	data->last_applied_valid = false;
	data->enabled = true;
	SLCD_StartDisplay(cfg->base);

	return 0;
}

#define AUXDISPLAY_MCUX_SLCD_INIT(n)                                                               \
	PINCTRL_DT_INST_DEFINE(n);                                                                 \
	static void auxdisplay_mcux_slcd_irq_config_##n(const struct device *dev);                 \
	static struct auxdisplay_mcux_slcd_data auxdisplay_mcux_slcd_data_##n;                     \
	static const uint8_t auxdisplay_mcux_slcd_com_pins_##n[] = DT_INST_PROP(n, com_pins);      \
	static const uint8_t auxdisplay_mcux_slcd_d_pins_##n[] = DT_INST_PROP(n, d_pins);          \
	static const struct auxdisplay_mcux_slcd_config auxdisplay_mcux_slcd_config_##n = {        \
		.base = (LCD_Type *)DT_INST_REG_ADDR(n),                                           \
		.pincfg = PINCTRL_DT_INST_DEV_CONFIG_GET(n),                                       \
		.clock_dev = DEVICE_DT_GET(DT_INST_CLOCKS_CTLR(n)),                                \
		.clock_subsys = (clock_control_subsys_t)DT_INST_CLOCKS_CELL(n, name),              \
		.capabilities =                                                                    \
			{                                                                          \
				.columns = DT_INST_PROP(n, columns),                               \
				.rows = DT_INST_PROP(n, rows),                                     \
			},                                                                         \
		.duty_cycle = (slcd_duty_cycle_t)DT_ENUM_IDX_OR(n, slcd_duty_cycle,                \
								kSLCD_1Div4DutyCycle),             \
		.load_adjust = (slcd_load_adjust_t)DT_ENUM_IDX_OR(n, load_adjust_mode,             \
								  kSLCD_HighLoadOrSlowestClkSrc),  \
		.clk_cfg_div = DT_INST_PROP(n, clk_cfg_div),                                       \
		.clk_cfg_prescaler =                                                               \
			(slcd_clock_prescaler_t)DT_INST_PROP_OR(n, clk_cfg_prescaler, 0),          \
		.clk_cfg_fastrate = DT_INST_PROP_OR(n, clk_cfg_fastrate, 0),                       \
		.irq_config_func = auxdisplay_mcux_slcd_irq_config_##n,                            \
		.com_pins = auxdisplay_mcux_slcd_com_pins_##n,                                     \
		.com_pins_cnt = ARRAY_SIZE(auxdisplay_mcux_slcd_com_pins_##n),                     \
		.d_pins = auxdisplay_mcux_slcd_d_pins_##n,                                         \
		.d_pins_cnt = ARRAY_SIZE(auxdisplay_mcux_slcd_d_pins_##n),                         \
	};                                                                                         \
	DEVICE_DT_INST_DEFINE(n, auxdisplay_mcux_slcd_init, NULL, &auxdisplay_mcux_slcd_data_##n,  \
			      &auxdisplay_mcux_slcd_config_##n, POST_KERNEL,                       \
			      CONFIG_AUXDISPLAY_INIT_PRIORITY, &auxdisplay_mcux_slcd_api);         \
	static void auxdisplay_mcux_slcd_irq_config_##n(const struct device *dev)                  \
	{                                                                                          \
		IRQ_CONNECT(DT_INST_IRQN(n), DT_INST_IRQ(n, priority), auxdisplay_mcux_slcd_isr,   \
			    DEVICE_DT_INST_GET(n), 0);                                             \
		irq_enable(DT_INST_IRQN(n));                                                       \
	}

#if !(defined(FSL_FEATURE_SLCD_LP_CONTROL) && FSL_FEATURE_SLCD_LP_CONTROL)
#undef AUXDISPLAY_MCUX_SLCD_INIT
#define AUXDISPLAY_MCUX_SLCD_INIT(n)                                                               \
	PINCTRL_DT_INST_DEFINE(n);                                                                 \
	static void auxdisplay_mcux_slcd_irq_config_##n(const struct device *dev);                 \
	static struct auxdisplay_mcux_slcd_data auxdisplay_mcux_slcd_data_##n;                     \
	static const uint8_t auxdisplay_mcux_slcd_com_pins_##n[] = DT_INST_PROP(n, com_pins);      \
	static const uint8_t auxdisplay_mcux_slcd_d_pins_##n[] = DT_INST_PROP(n, d_pins);          \
	static const struct auxdisplay_mcux_slcd_config auxdisplay_mcux_slcd_config_##n = {        \
		.base = (LCD_Type *)DT_INST_REG_ADDR(n),                                           \
		.pincfg = PINCTRL_DT_INST_DEV_CONFIG_GET(n),                                       \
		.clock_dev = DEVICE_DT_GET(DT_INST_CLOCKS_CTLR(n)),                                \
		.clock_subsys = (clock_control_subsys_t)DT_INST_CLOCKS_CELL(n, name),              \
		.capabilities =                                                                    \
			{                                                                          \
				.columns = DT_INST_PROP(n, columns),                               \
				.rows = DT_INST_PROP(n, rows),                                     \
			},                                                                         \
		.clk_cfg_div = DT_INST_PROP(n, clk_cfg_div),                                       \
		.clk_cfg_prescaler =                                                               \
			(slcd_clock_prescaler_t)DT_INST_PROP_OR(n, clk_cfg_prescaler, 0),          \
		.duty_cycle = (slcd_duty_cycle_t)DT_ENUM_IDX_OR(n, slcd_duty_cycle,                \
								kSLCD_1Div4DutyCycle),             \
		.load_adjust = (slcd_load_adjust_t)DT_ENUM_IDX_OR(n, load_adjust_mode,             \
								  kSLCD_HighLoadOrSlowestClkSrc),  \
		.clk_cfg_fastrate = DT_INST_PROP_OR(n, clk_cfg_fastrate, 0),                       \
		.clk_cfg_src = (slcd_clock_src_t)MCUX_SLCD_CLK_SRC_MAP(                            \
			DT_INST_STRING_TOKEN(n, clk_cfg_src)),                                     \
		.irq_config_func = auxdisplay_mcux_slcd_irq_config_##n,                            \
		.com_pins = auxdisplay_mcux_slcd_com_pins_##n,                                     \
		.com_pins_cnt = ARRAY_SIZE(auxdisplay_mcux_slcd_com_pins_##n),                     \
		.d_pins = auxdisplay_mcux_slcd_d_pins_##n,                                         \
		.d_pins_cnt = ARRAY_SIZE(auxdisplay_mcux_slcd_d_pins_##n),                         \
	};                                                                                         \
	DEVICE_DT_INST_DEFINE(n, auxdisplay_mcux_slcd_init, NULL, &auxdisplay_mcux_slcd_data_##n,  \
			      &auxdisplay_mcux_slcd_config_##n, POST_KERNEL,                       \
			      CONFIG_AUXDISPLAY_INIT_PRIORITY, &auxdisplay_mcux_slcd_api);         \
	static void auxdisplay_mcux_slcd_irq_config_##n(const struct device *dev)                  \
	{                                                                                          \
		IRQ_CONNECT(DT_INST_IRQN(n), DT_INST_IRQ(n, priority), auxdisplay_mcux_slcd_isr,   \
			    DEVICE_DT_INST_GET(n), 0);                                             \
		irq_enable(DT_INST_IRQN(n));                                                       \
	}
#endif

DT_INST_FOREACH_STATUS_OKAY(AUXDISPLAY_MCUX_SLCD_INIT)
