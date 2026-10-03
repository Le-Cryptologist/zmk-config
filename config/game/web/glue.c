/*
 * The browser harness's C side. A handful of flat functions over one static
 * game, so the JavaScript never has to know what a struct looks like. The
 * engine and the games are the same sources the dongle will run.
 *
 * SPDX-License-Identifier: MIT
 */

#include <emscripten/emscripten.h>
#include <string.h>

#include "totem_game.h"

static struct game g;
static struct game_fb fb;

static const struct game_def *def_at(int i) {
    return game_list[i >= 0 && i < game_count ? i : 0];
}

EMSCRIPTEN_KEEPALIVE int web_game_count(void) { return game_count; }

EMSCRIPTEN_KEEPALIVE const char *web_game_name(int i) {
    return i >= 0 && i < game_count ? game_list[i]->name : "";
}

/* Each game's modes, by position in its own list. */
EMSCRIPTEN_KEEPALIVE int web_mode_count(int which) { return def_at(which)->mode_count; }

EMSCRIPTEN_KEEPALIVE const char *web_mode_name(int which, int i) {
    const struct game_def *d = def_at(which);

    return i >= 0 && i < d->mode_count ? game_mode_name(d->modes[i]) : "";
}

EMSCRIPTEN_KEEPALIVE void web_start(int which, int mode_index, unsigned now, unsigned seed,
                                    int mod_pool) {
    const struct game_def *d = def_at(which);
    uint8_t mode = d->modes[mode_index >= 0 && mode_index < d->mode_count ? mode_index : 0];

    game_start(&g, d, mode, (uint8_t)mod_pool, now, seed);
}

/* ch is an uppercase letter or a digit. */
EMSCRIPTEN_KEEPALIVE void web_key(unsigned at, int ch, int mods) {
    struct game_input in;
    int half = game_char_half((char)ch);

    memset(&in, 0, sizeof(in));
    in.at = at;
    in.half = (uint8_t)(half < 0 ? 0 : half);
    in.ch = (char)ch;
    in.mods = (uint8_t)mods;
    game_key(&g, &in);
}

EMSCRIPTEN_KEEPALIVE int web_tick(unsigned now) {
    game_tick(&g, now);
    return game_wants_exit(&g);
}

EMSCRIPTEN_KEEPALIVE const uint8_t *web_draw(void) {
    game_draw(&g, &fb);
    return fb.bits;
}

/* Stats, by index, so the page can show them without a struct layout. */
EMSCRIPTEN_KEEPALIVE unsigned web_stat(int i) {
    switch (i) {
    case 0:
        return g.score;
    case 1:
        return g.hits;
    case 2:
        return g.misses;
    case 3:
        return g.streak;
    case 4:
        return g.best_streak;
    case 5:
        return g.over;
    case 6:
        return g.asking;
    case 7:
        return g.mode;
    case 8:
        return (unsigned)((g.over ? g.ended : g.now) - g.started);
    case 9:
        return g.budget;
    default:
        return 0;
    }
}

EMSCRIPTEN_KEEPALIVE const char *web_prompt(int slot) {
    return slot >= 0 && slot < GAME_SLOTS && (g.prompt[slot].flags & PROMPT_ON)
               ? g.prompt[slot].label
               : "";
}
