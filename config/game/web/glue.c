/*
 * The browser harness's C side. A handful of flat functions over one static
 * menu, so the JavaScript never has to know what a struct looks like. The
 * menu, the engine and the games are the same sources the dongle runs, so the
 * page plays exactly like game mode does.
 *
 * SPDX-License-Identifier: MIT
 */

#include <emscripten/emscripten.h>
#include <string.h>

#include "totem_game.h"

static struct game_menu m;
static struct game_fb fb;

/* Game mode switched on: back to the menu, as the Q+W combo does. */
EMSCRIPTEN_KEEPALIVE void web_open(unsigned now, unsigned seed, int mod_pool) {
    menu_open(&m, (uint8_t)mod_pool, now, seed);
}

/* ch is an uppercase letter, a digit or a symbol; code a GAME_KEY_* for the
   keys that aren't characters. Returns what the key did, GAME_KEY_*. */
EMSCRIPTEN_KEEPALIVE int web_key(unsigned at, int ch, int mods, int code) {
    struct game_input in;
    int half = game_char_half((char)ch);

    memset(&in, 0, sizeof(in));
    in.at = at;
    in.half = (uint8_t)(half < 0 ? 0 : half);
    in.ch = (char)ch;
    in.mods = (uint8_t)mods;
    in.code = (uint16_t)code;
    return menu_key(&m, &in);
}

/* Returns true once game mode wants to close. */
EMSCRIPTEN_KEEPALIVE int web_tick(unsigned now) {
    menu_tick(&m, now);
    return menu_wants_exit(&m);
}

EMSCRIPTEN_KEEPALIVE const uint8_t *web_draw(void) {
    menu_draw(&m, &fb);
    return fb.bits;
}

EMSCRIPTEN_KEEPALIVE const char *web_game_name(void) { return game_list[m.which]->name; }

EMSCRIPTEN_KEEPALIVE int web_playing(void) { return m.playing; }

/* Stats for the run, by index, so the page can show them without a struct
   layout. */
EMSCRIPTEN_KEEPALIVE unsigned web_stat(int i) {
    const struct game *g = &m.game;

    switch (i) {
    case 0:
        return g->score;
    case 1:
        return g->hits;
    case 2:
        return g->misses;
    case 3:
        return g->streak;
    case 4:
        return g->best_streak;
    case 5:
        return g->over;
    case 6:
        return g->asking;
    case 7:
        return g->level + 1;
    case 8:
        return (unsigned)((g->over ? g->ended : g->now) - g->started);
    case 9:
        return g->budget;
    case 10:
        return g->react;
    default:
        return 0;
    }
}
