/*
 * Copyright 2026 NXP
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_DRIVERS_AUXDISPLAY_MCUX_SLCD_LCD_H_
#define ZEPHYR_DRIVERS_AUXDISPLAY_MCUX_SLCD_LCD_H_

#include <stdint.h>
#include <stddef.h>

#include <stdbool.h>

#include <zephyr/autoconf.h>
#include <zephyr/sys/util.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Apply the current digit/segment buffer to SLCD frontplane pins.
 *
 * @param base   SLCD peripheral base.
 * @param d_pins Array of 8 frontplane pins (2 pins per digit).
 * @param digits Array of 4 encoded digits.
 * @param colon_on Enable colon segment (wired to COM0 + D7 on LCD-S401M16KR).
 */
void mcux_slcd_lcd_apply(void *base, const uint8_t d_pins[8], const uint8_t digits[4],
			 bool colon_on);

/**
 * @brief Configure SLCD backplane (COM) pins and their phase assignments.
 *
 * Programs the SLCD backplane phase mapping so that the four COM lines are driven
 * on the correct time-multiplexed phases (A..D) for a 1/4 duty-cycle LCD.
 *
 * The caller must provide SLCD/LCD pin numbers (LCD_Pn indices), not package pin
 * numbers and not pinctrl array indices. For example, if COM0 is wired to LCD_P59,
 * then com_pins[0] must be 59.
 *
 * Phase mapping applied:
 * - com_pins[0] -> Phase A (COM0)
 * - com_pins[1] -> Phase B (COM1)
 * - com_pins[2] -> Phase C (COM2)
 * - com_pins[3] -> Phase D (COM3)
 *
 * This function is typically called during SLCD initialization (after pinmux is set
 * and before enabling/refreshing the display). It does not modify any frontplane
 * segment settings.
 *
 * @param base     SLCD peripheral base add0ress (e.g., LCD_Type *).
 * @param com_pins point of backplane pin selectors, each being an LCD pin index
 *                 in the range supported by the SoC.
 * @param pin_count count number of the com_pins
 *
 * @return 0 on success else error number
 */
int mcux_slcd_lcd_backplane_setting(void *base, const uint8_t *com_pins, int pin_count);

/**
 * @brief Encode a character into the LCD segment bitmask.
 *
 * The returned value is an internal segment bitmask used by the MCUX SLCD
 * auxdisplay driver and the selected LCD backend.
 *
 * @param ch Character to encode.
 * @param allow_dot If true, OR the decimal point segment into the result.
 *
 * @return Segment bitmask.
 */
uint8_t mcux_slcd_lcd_encode_char(uint8_t ch, bool allow_dot);

/**
 * @brief Maximum number of digits supported by the selected LCD glass backend.
 */
static inline size_t mcux_slcd_lcd_max_digits(void)
{
	return (size_t)CONFIG_AUXDISPLAY_MCUX_SLCD_MAX_DIGITS;
}

/**
 * @brief Check whether a dot character is allowed at a given text position.
 *
 * Policy helper for parsing formatted strings.
 *
 * The argument is the *digit index* (cursor position), not the raw character
 * index in the input string. This keeps the policy stable even when '.' and ':'
 * are treated as formatting characters that do not advance the cursor.
 */
static inline bool mcux_slcd_lcd_dot_pos_allow(int pos)
{
#if defined(CONFIG_AUXDISPLAY_MCUX_SLCD_LCD_S401M16KR)
	/* LCD-S401M16KR has DP on digits 1..3; digit 4 uses COL on D7 instead. */
	return (pos >= 0) && (pos < 3);
#else
	ARG_UNUSED(pos);
	return true;
#endif
}

/**
 * @brief Check whether a colon character is allowed at a given text position.
 *
 * Policy helper for parsing formatted strings.
 *
 * The argument is the *digit index* (cursor position). For a 4-digit display,
 * the colon is typically placed between digits 2 and 3 (pos == 2).
 */
static inline bool mcux_slcd_lcd_col_pos_allow(int pos)
{
#if defined(CONFIG_AUXDISPLAY_MCUX_SLCD_LCD_S401M16KR)
	return (pos == 2);
#else
	ARG_UNUSED(pos);
	return true;
#endif
}

#ifdef __cplusplus
}
#endif

#endif /* ZEPHYR_DRIVERS_AUXDISPLAY_MCUX_SLCD_LCD_H_ */
