/*
 * The menu: what game mode opens on, and what it comes back to.
 *
 * Up to four rows — the game, its mode, where its prompts go when it offers a
 * choice, and the level a progression starts at — moved between with up and
 * down and changed with left and right.
 * Those are the arrow keys, or N E I O on their own, which are where the
 * arrows sit on the Text layer. Space or Enter plays. Esc in a game comes back
 * here; Esc here leaves game mode, and so does a minute and more of nothing.
 *
 * Nothing in it moves. It is opened from the keyboard many times a day, and a
 * menu that animates on every keystroke feels slower than one that doesn't.
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>
#include <string.h>

#include "totem_game.h"

#define MENU_IDLE_MS (GAME_IDLE_ASK_MS + GAME_ASK_GRACE_MS)

enum { ROW_GAME, ROW_MODE, ROW_LAYOUT, ROW_LEVEL };
#define MAX_ROWS 4

static const struct game_def *picked(const struct game_menu *m) { return game_list[m->which]; }

static uint8_t mode_ix(const struct game_menu *m) {
    return m->mode[m->which] < picked(m)->mode_count ? m->mode[m->which] : 0;
}

static uint8_t layout_ix(const struct game_menu *m) {
    return m->layout[m->which] < picked(m)->layout_count ? m->layout[m->which] : 0;
}

/* The rows the picked game and mode have, top to bottom. m->row is a
   position in this list. */
static int rows(const struct game_menu *m, uint8_t out[MAX_ROWS]) {
    int n = 0;

    out[n++] = ROW_GAME;
    out[n++] = ROW_MODE;
    if (picked(m)->layout_count > 1) {
        out[n++] = ROW_LAYOUT;
    }
    if (game_mode_has_levels(picked(m)->modes[mode_ix(m)])) {
        out[n++] = ROW_LEVEL;
    }
    return n;
}

static int row_count(const struct game_menu *m) {
    uint8_t r[MAX_ROWS];

    return rows(m, r);
}

static uint8_t row_at(const struct game_menu *m, int i) {
    uint8_t r[MAX_ROWS];

    return i < rows(m, r) ? r[i] : ROW_GAME;
}

void menu_open(struct game_menu *m, uint8_t mod_pool, uint32_t now, uint32_t seed) {
    if (m->which >= game_count) {
        m->which = 0;
    }
    m->row = ROW_GAME;
    m->playing = false;
    m->want_exit = false;
    m->mod_pool = mod_pool;
    m->now = now;
    m->last_act = now;
    m->seed = seed ? seed : 0x2545f491u;
}

/* The best score for what's picked, kept as the run goes so leaving early
   still counts. */
static void keep_best(struct game_menu *m) {
    const struct game *g = &m->game;
    uint32_t *best = &m->best[m->which][mode_ix(m)];
    uint32_t b = g->score > g->best ? g->score : g->best;

    if (b > *best) {
        *best = b;
    }
}

static void play(struct game_menu *m) {
    const struct game_def *d = picked(m);
    uint8_t mi = mode_ix(m);

    m->seed ^= m->seed << 13;
    m->seed ^= m->seed >> 17;
    m->seed ^= m->seed << 5;
    game_start(&m->game, d, d->modes[mi], m->level[m->which], m->mod_pool, m->now, m->seed);
    if (d->layout_count) {
        m->game.layout = d->layouts[layout_ix(m)];
    }
    m->game.best = m->best[m->which][mi];
    m->playing = true;
}

static int wrap(int v, int by, int n) { return n ? ((v + by) % n + n) % n : 0; }

static void change(struct game_menu *m, int by) {
    const struct game_def *d = picked(m);

    switch (row_at(m, m->row)) {
    case ROW_GAME:
        m->which = (uint8_t)wrap(m->which, by, game_count);
        break;
    case ROW_MODE:
        m->mode[m->which] = (uint8_t)wrap(mode_ix(m), by, d->mode_count);
        break;
    case ROW_LAYOUT:
        m->layout[m->which] = (uint8_t)wrap(layout_ix(m), by, d->layout_count);
        break;
    default:
        m->level[m->which] = (uint8_t)wrap(m->level[m->which], by, GAME_LEVELS);
        break;
    }
}

/* N E I O, bare, are the arrows here: the same keys the Text layer turns
   into arrows, without having to hold the layer. */
static int direction(const struct game_input *in) {
    if (in->code) {
        return in->code;
    }
    if (in->mods) {
        return GAME_KEY_NONE;
    }
    switch (in->ch) {
    case 'N':
        return GAME_KEY_LEFT;
    case 'E':
        return GAME_KEY_DOWN;
    case 'I':
        return GAME_KEY_UP;
    case 'O':
        return GAME_KEY_RIGHT;
    default:
        return GAME_KEY_NONE;
    }
}

int menu_key(struct game_menu *m, const struct game_input *in) {
    m->now = in->at;
    m->last_act = in->at;

    if (m->playing) {
        if (in->code == GAME_KEY_ESC) {
            keep_best(m);
            m->playing = false;
            return GAME_KEY_IGNORED;
        }
        return game_key(&m->game, in);
    }

    switch (direction(in)) {
    case GAME_KEY_UP:
        if (m->row > 0) {
            m->row--;
        }
        break;
    case GAME_KEY_DOWN:
        if (m->row + 1 < row_count(m)) {
            m->row++;
        }
        break;
    case GAME_KEY_LEFT:
        change(m, -1);
        break;
    case GAME_KEY_RIGHT:
        change(m, 1);
        break;
    case GAME_KEY_SPACE:
    case GAME_KEY_ENTER:
        play(m);
        break;
    case GAME_KEY_ESC:
        m->want_exit = true;
        break;
    default:
        break;
    }
    return GAME_KEY_IGNORED;
}

void menu_tick(struct game_menu *m, uint32_t now) {
    m->now = now;
    if (m->playing) {
        game_tick(&m->game, now);
        keep_best(m);
        if (game_wants_exit(&m->game)) {
            m->playing = false;
            m->want_exit = true;
        }
    } else if (now - m->last_act > MENU_IDLE_MS) {
        m->want_exit = true;
    }
}

/* ================================================================= drawing */

static const uint8_t ARROW_L[7] = {0x10, 0x30, 0x70, 0xf0, 0x70, 0x30, 0x10};
static const uint8_t ARROW_R[7] = {0x80, 0xc0, 0xe0, 0xf0, 0xe0, 0xc0, 0x80};
static const uint8_t SMALL_L[5] = {0x20, 0x60, 0xe0, 0x60, 0x20};
static const uint8_t SMALL_R[5] = {0x80, 0xc0, 0xe0, 0xc0, 0x80};

/* The picked row is lit across the screen, with arrows at its ends to say
   left and right change it. Drawn last, as an inversion of what's there. */
static void highlight(struct game_fb *f, int y, int h, bool big) {
    if (big) {
        fb_blit(f, ARROW_L, 4, 7, 3, y + (h - 7) / 2, 1);
        fb_blit(f, ARROW_R, 4, 7, GAME_W - 7, y + (h - 7) / 2, 1);
    } else {
        fb_blit(f, SMALL_L, 3, 5, 2, y + (h - 5) / 2, 1);
        fb_blit(f, SMALL_R, 3, 5, GAME_W - 5, y + (h - 5) / 2, 1);
    }
    fb_rect(f, 0, y, GAME_W, h, 2);
    /* Round the corners off. */
    fb_px(f, 0, y, 2);
    fb_px(f, GAME_W - 1, y, 2);
    fb_px(f, 0, y + h - 1, 2);
    fb_px(f, GAME_W - 1, y + h - 1, 2);
}

static void setting(struct game_fb *f, int y, const char *label, const char *value) {
    fb_text(f, 9, y + 2, label, 1, 1);
    fb_text(f, GAME_W - 9 - fb_text_w(value, 1), y + 2, value, 1, 1);
}

static int cap(struct game_fb *f, int x, int y, const char *key) {
    int w = fb_text_w(key, 1);

    fb_rect(f, x - 1, y - 1, w + 2, GAME_FONT_H + 2, 1);
    fb_text(f, x, y, key, 1, 0);
    return w + 1;
}

void menu_draw(struct game_menu *m, struct game_fb *f) {
    const struct game_def *d = picked(m);
    const int game_h = 19;
    const int row_h = 11;
    const int foot = GAME_H - GAME_FONT_H - 1;
    uint32_t best = m->best[m->which][mode_ix(m)];
    uint8_t r[MAX_ROWS];
    int n;
    char buf[16];

    if (m->playing) {
        game_draw(&m->game, f);
        return;
    }
    fb_clear(f);

    fb_text(f, (GAME_W - fb_text_w(d->name, 2)) / 2, 3, d->name, 2, 1);
    if (m->row == 0) {
        highlight(f, 0, game_h, true);
    }

    n = rows(m, r);
    for (int i = 1; i < n; i++) {
        int y = game_h + 2 + (i - 1) * row_h;

        switch (r[i]) {
        case ROW_MODE:
            setting(f, y, "MODE", game_mode_name(d->modes[mode_ix(m)]));
            break;
        case ROW_LAYOUT:
            setting(f, y, "PROMPTS", game_layout_name(d->layouts[layout_ix(m)]));
            break;
        default:
            snprintf(buf, sizeof(buf), "%u", m->level[m->which] + 1u);
            setting(f, y, "START AT LEVEL", buf);
            break;
        }
        if (m->row == i) {
            highlight(f, y, row_h, false);
        }
    }

    /* The best on the left, how to play on the right. Esc leaves, as it
       does from everywhere in game mode, so it isn't spelled out. */
    if (best) {
        snprintf(buf, sizeof(buf), "BEST %lu", (unsigned long)best);
        fb_text(f, 1, foot, buf, 1, 1);
    }
    {
        int x = GAME_W - fb_text_w("PLAY", 1) - 1;

        fb_text(f, x, foot, "PLAY", 1, 1);
        cap(f, x - 5 - fb_text_w("SPACE", 1) - 1, foot, "SPACE");
    }
}
