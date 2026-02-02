/*
 * Copyright 2026 NXP
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "mcux_slcd_lcd.h"

#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>

#include <zephyr/toolchain/common.h>

#include <errno.h>

#include <fsl_slcd.h>

LOG_MODULE_REGISTER(auxdisplay_mcux_slcd_lcd_s401m16kr, CONFIG_AUXDISPLAY_LOG_LEVEL);

#define NUM_COM_PINS  (4U)
#define NUM_DATA_PINS (8U)

/* Segment bit layout in our internal buffer */
#define SEG_A  BIT(0)
#define SEG_B  BIT(1)
#define SEG_C  BIT(2)
#define SEG_D  BIT(3)
#define SEG_E  BIT(4)
#define SEG_F  BIT(5)
#define SEG_G  BIT(6)
#define SEG_DP BIT(7)

#define PHASE_A  BIT(0)
#define PHASE_B  BIT(1)
#define PHASE_C  BIT(2)
#define PHASE_D  BIT(3)

static const uint8_t DIGITS_7SEG[] = {
	[0] = SEG_A | SEG_B | SEG_C | SEG_D | SEG_E | SEG_F,
	[1] = SEG_B | SEG_C,
	[2] = SEG_A | SEG_B | SEG_D | SEG_E | SEG_G,
	[3] = SEG_A | SEG_B | SEG_C | SEG_D | SEG_G,
	[4] = SEG_B | SEG_C | SEG_F | SEG_G,
	[5] = SEG_A | SEG_C | SEG_D | SEG_F | SEG_G,
	[6] = SEG_A | SEG_C | SEG_D | SEG_E | SEG_F | SEG_G,
	[7] = SEG_A | SEG_B | SEG_C,
	[8] = SEG_A | SEG_B | SEG_C | SEG_D | SEG_E | SEG_F | SEG_G,
	[9] = SEG_A | SEG_B | SEG_C | SEG_D | SEG_F | SEG_G,
};

__weak uint8_t mcux_slcd_lcd_encode_char(uint8_t ch, bool allow_dot)
{
	uint8_t seg_mask = 0U;

	if (ch >= '0' && ch <= '9') {
		seg_mask = DIGITS_7SEG[ch - '0'];
	}
	if (ch == '-') {
		seg_mask = SEG_G;
	}
	if (ch == ' ') {
		seg_mask = 0U;
	}
	if (allow_dot) {
		seg_mask |= SEG_DP;
	}
	return seg_mask;
}

int mcux_slcd_lcd_backplane_setting(void *base, const uint8_t *com_pins, int pin_count)
{
	if (pin_count != NUM_COM_PINS) {
		return -EINVAL;
	}

#if CONFIG_AUXDISPLAY_LOG_LEVEL >= LOG_LEVEL_DBG
	LOG_DBG("slcd apply: com_pins=COM0:%u,COM1:%u,COM2:%u,COM3:%u", (unsigned int)com_pins[0],
		(unsigned int)com_pins[1], (unsigned int)com_pins[2], (unsigned int)com_pins[3]);
#endif
	SLCD_SetBackPlanePhase(base, com_pins[0], kSLCD_PhaseAActivate);
	SLCD_SetBackPlanePhase(base, com_pins[1], kSLCD_PhaseBActivate);
	SLCD_SetBackPlanePhase(base, com_pins[2], kSLCD_PhaseCActivate);
	SLCD_SetBackPlanePhase(base, com_pins[3], kSLCD_PhaseDActivate);

	return 0;
}

void mcux_slcd_lcd_apply(void *base, const uint8_t d_pins[8], const uint8_t digits[4],
			 bool colon_on)
{
	LCD_Type *slcd_base = (LCD_Type *)base;
	uint8_t pin_val[8] = {0U};

	/* LCD-S401M16KR pin table mapping (4 digits, frontplane D0..D7):
	 * - Each frontplane Dx carries up to 4 segments, one per COM phase (A..D).
	 * - Digits are numbered 1..4, and the table wiring is:
	 *   - D0: 1D/1E/1G/1F on phases A/B/C/D (COM0/1/2/3)
	 *   - D1: 1DP/1C/1B/1A on phases A/B/C/D
	 *   - D2: 2D/2E/2G/2F on phases A/B/C/D
	 *   - D3: 2DP/2C/2B/2A on phases A/B/C/D
	 *   - D4: 3D/3E/3G/3F on phases A/B/C/D
	 *   - D5: 3DP/3C/3B/3A on phases A/B/C/D
	 *   - D6: 4D/4E/4G/4F on phases A/B/C/D
	 *   - D7: COL/4C/4B/4A on phases A/B/C/D
	 */
	for (size_t digit = 0U; digit < 4U; digit++) {
		uint8_t segs = digits[digit];
		uint8_t d_pin0 = (uint8_t)(digit * 2U + 0U);
		uint8_t d_pin1 = (uint8_t)(digit * 2U + 1U);

		if ((segs & SEG_D) != 0U) {
			pin_val[d_pin0] |= PHASE_A;
		}
		if ((segs & SEG_E) != 0U) {
			pin_val[d_pin0] |= PHASE_B;
		}
		if ((segs & SEG_G) != 0U) {
			pin_val[d_pin0] |= PHASE_C;
		}
		if ((segs & SEG_F) != 0U) {
			pin_val[d_pin0] |= PHASE_D;
		}

		if ((segs & SEG_DP) != 0U) {
			pin_val[d_pin1] |= PHASE_A;
		}
		if ((segs & SEG_C) != 0U) {
			pin_val[d_pin1] |= PHASE_B;
		}
		if ((segs & SEG_B) != 0U) {
			pin_val[d_pin1] |= PHASE_C;
		}
		if ((segs & SEG_A) != 0U) {
			pin_val[d_pin1] |= PHASE_D;
		}
	}

	/* Colon segment support: COM0 + D7 => phase A on D7. */
	if (colon_on) {
		pin_val[7] |= PHASE_A;
	}

#if CONFIG_AUXDISPLAY_LOG_LEVEL >= LOG_LEVEL_DBG
	LOG_DBG("slcd apply: d_pins=%u,%u,%u,%u,%u,%u,%u,%u", (unsigned int)d_pins[0],
		(unsigned int)d_pins[1], (unsigned int)d_pins[2], (unsigned int)d_pins[3],
		(unsigned int)d_pins[4], (unsigned int)d_pins[5], (unsigned int)d_pins[6],
		(unsigned int)d_pins[7]);
	LOG_DBG("slcd apply: pin_val=%02x,%02x,%02x,%02x,%02x,%02x,%02x,%02x", pin_val[0],
		pin_val[1], pin_val[2], pin_val[3], pin_val[4], pin_val[5], pin_val[6], pin_val[7]);
#endif

	for (size_t i = 0U; i < 8U; i++) {
#if CONFIG_AUXDISPLAY_LOG_LEVEL >= LOG_LEVEL_DBG
		LOG_DBG("slcd apply: d_pins[%u]=%u pin_val[%u]=0x%02x", (unsigned int)i,
			(unsigned int)d_pins[i], (unsigned int)i, pin_val[i]);
#endif
		SLCD_SetFrontPlaneSegments(slcd_base, d_pins[i], pin_val[i]);
	}
}
