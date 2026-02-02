/** @file
 *  @brief Bluetooth Media Control Profile (MCP) Server role.
 *
 *  Copyright 2023 NXP
 *  Copyright (c) 2026 Nordic Semiconductor ASA
 *
 *  SPDX-License-Identifier: Apache-2.0
 */

#include <stdint.h>

#include <zephyr/bluetooth/audio/ccid.h>
#include <zephyr/bluetooth/audio/media_proxy.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/audio/mcs.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

static uint8_t ccid;
static const int32_t track_duration_s = 100U;
static const int32_t duration = track_duration_s * 100U; /* duration is in 0.01s units */
static int32_t track_position;
static struct k_work_delayable position_work;
static uint8_t media_state = BT_MCS_MEDIA_STATE_INACTIVE;

static void position_work_cb(struct k_work *work)
{
	/* position is in units 10ms units, the work is called once per second, so increase position
	 * by 100 each time
	 */
	track_position += 100;

	if (track_position == duration) {
		track_position = 0;
	}

	(void)k_work_schedule(&position_work, K_SECONDS(1));

	/* MCS 1.0, section 3.7.1, states:
	 * to avoid an excessive number of notifications, the Track Position should not be notified
	 * when the Media State is set to “Playing” and playback happens at a constant speed.
	 *
	 * This callback is only called when we are in the playing state, so we never trigger
	 * notifications when the track position changes here.
	 */
}

static const char *mcs_get_player_name_cb(void)
{
	return "TMAP player";
}

static const char *mcs_get_track_tile_cb(void)
{
	return "TMAP Track";
}

static int32_t mcs_get_track_duration_cb(void)
{
	return duration;
}

static int32_t mcs_get_track_position_cb(void)
{
	return track_position;
}

static void mcs_set_track_position_cb(int32_t position)
{
	if (track_position != position) {
		track_position = position;
		bt_mcs_track_position_changed();
	}
}

static uint8_t mcs_get_media_state_cb(void)
{
	return media_state;
}

static uint8_t mcs_get_ccid_cb(void)
{
	return ccid;
}

static void mcs_command_cb(const struct mpl_cmd *command)
{
	struct mpl_cmd_ntf ntf = {.requested_opcode = command->opcode};

	/* For simplicity, only handle the mandatory commands for TMAP: Play and Pause */
	if (command->opcode == MEDIA_PROXY_OP_PLAY && media_state != BT_MCS_MEDIA_STATE_PLAYING) {
		media_state = BT_MCS_MEDIA_STATE_PLAYING;
		ntf.result_code = MEDIA_PROXY_CMD_SUCCESS;
		bt_mcs_media_state_changed();

		(void)k_work_schedule(&position_work, K_SECONDS(1));
	} else if (command->opcode == MEDIA_PROXY_OP_PAUSE &&
		   media_state == BT_MCS_MEDIA_STATE_PLAYING) {
		media_state = BT_MCS_MEDIA_STATE_PAUSED;
		ntf.result_code = MEDIA_PROXY_CMD_SUCCESS;
		bt_mcs_media_state_changed();

		(void)k_work_cancel_delayable(&position_work);
	} else {
		ntf.result_code = MEDIA_PROXY_CMD_CANNOT_BE_COMPLETED;
	}

	bt_mcs_command_complete(&ntf);
}

static uint32_t mcs_get_commands_supported_cb(void)
{
	return MEDIA_PROXY_OP_SUP_PLAY | MEDIA_PROXY_OP_SUP_PAUSE;
}

int mcp_server_init(void)
{
	static struct bt_mcs_cb mcs_cb = {
		.get_player_name = mcs_get_player_name_cb,
		.get_track_title = mcs_get_track_tile_cb,
		.get_track_duration = mcs_get_track_duration_cb,
		.get_track_position = mcs_get_track_position_cb,
		.set_track_position = mcs_set_track_position_cb,
		.get_media_state = mcs_get_media_state_cb,
		.get_content_ctrl_id = mcs_get_ccid_cb,
		.send_command = mcs_command_cb,
		.get_commands_supported = mcs_get_commands_supported_cb,
	};
	int err;

	err = bt_ccid_alloc_value();
	if (err < 0) {
		printk("Could not allocate CCID: %d\n", err);
		return err;
	}

	ccid = (uint8_t)err;

	err = bt_mcs_init(NULL);
	if (err < 0) {
		printk("Could not init MCS: %d\n", err);

		return err;
	}

	err = bt_mcs_register_cb(&mcs_cb);
	if (err < 0) {
		printk("Unable to MCS callbacks: %d\n", err);
		return err;
	}

	k_work_init_delayable(&position_work, position_work_cb);

	return 0;
}
