/*
 * Game mode, for the dongle screen: the Q+W combo switches it on and off.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

void zmk_game_toggle(void);
bool zmk_game_is_active(void);

/* Called by the screen on its display thread, as often as it likes. While
   game mode is on, advances it to `now`, draws it into `bits` (the canvas's
   128x64 one-bit pixels, 16 bytes a row) and returns true, with the rows
   that changed in *y0..*y1 (y1 < y0 if none did). Returns false, and leaves
   `bits` alone, when game mode is off. */
bool zmk_game_frame(uint8_t *bits, uint32_t now, int *y0, int *y1);
