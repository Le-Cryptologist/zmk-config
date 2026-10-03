/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Recording switched on with the toggle. */
bool zmk_recorder_is_recording(void);

/* A program on the host has the recorder's serial port open. Key events are
   only ever sent when both this and recording are true. */
bool zmk_recorder_is_listening(void);

void zmk_recorder_toggle(void);

/* One G line from game mode (config/game), if recording: `fields` follow the
   timestamps, and must leave the line under 64 characters. */
void zmk_recorder_game(int64_t timestamp, const char *fields);
