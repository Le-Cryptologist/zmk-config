/*
 * The engine: everything the games share.
 *
 * It owns the prompts, the pace, the scoring, the miss counting, and the
 * auto-exit. A game never sees a keystroke — it is told "the prompt in this
 * slot was typed in full" or "that was a miss", which is what keeps the games
 * small enough to be worth writing several of.
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>
#include <string.h>

#include "english.h"
#include "totem_game.h"

/* The Totem's Colemak-DH base layer, by hand. */
static const char LEFT_KEYS[] = "QWFPBARSTGZXCDV";
static const char RIGHT_KEYS[] = "JLUYMNEIOKH";

/* Per mode: the pace it starts at and the fastest it gets (ms per prompt),
   and how many times a prompt repeats before it changes, early and late. A
   pair or a word takes longer to read and type than a letter, so it gets more
   time; a chord sits in between, because finding the modifier is the slow
   part. All of these are first guesses, to be tuned by playing. */
struct mode_info {
    const char *name;
    uint16_t start, floor;
    uint8_t hold_hi, hold_lo;
};

static const struct mode_info MODES[MODE_COUNT] = {
    [MODE_LETTERS] = {"LETTERS", 1500, 500, 4, 2},
    [MODE_BIGRAMS] = {"BIGRAMS", 2000, 700, 3, 1},
    [MODE_TRIGRAMS] = {"TRIGRAMS", 2500, 900, 2, 1},
    [MODE_WORDS] = {"WORDS", 3000, 1100, 1, 1},
    [MODE_CHORDS] = {"CHORDS", 2200, 800, 3, 1},
    [MODE_PAD_SHOWN] = {"SHOWN", 1800, 600, 1, 1},
    [MODE_PAD_CALLED] = {"CALLED", 2100, 700, 1, 1},
};

const uint8_t game_typing_modes[GAME_TYPING_MODE_COUNT] = {
    MODE_LETTERS, MODE_BIGRAMS, MODE_TRIGRAMS, MODE_WORDS, MODE_CHORDS,
};

/* Each key of a completed prompt takes 1/PACE_DECAY of the distance between
   the pace and its floor: about a third of the way there after 50 keys, nine
   tenths after 115. */
#define PACE_DECAY 50
#define HOLD_EVERY 25   /* completions per step down in repeats */
#define UNLOCK_EVERY 12 /* completions per new letter on each hand */
#define HOME_LETTERS 4

/* How fast each pool of pairs, triples and words opens up: the top `start`
   entries at first, one more every `grow` completions. */
#define BIGRAM_START 10
#define BIGRAM_GROW 4
#define TRIGRAM_START 8
#define TRIGRAM_GROW 4
#define WORD_START 16
#define WORD_GROW 3

const char *game_mode_name(uint8_t mode) { return mode < MODE_COUNT ? MODES[mode].name : "?"; }

/* One character each, because the font is 5x7 and a modifier glyph has to sit
   next to a letter without crowding it. */
static char mod_glyph(uint8_t bit) {
    switch (bit) {
    case GAME_MOD_CTRL:
        return '^';
    case GAME_MOD_ALT:
        return '~';
    case GAME_MOD_SHIFT:
        return '+';
    case GAME_MOD_GUI:
        return '*';
    default:
        return '?';
    }
}

int game_char_half(char c) {
    if (c >= 'a' && c <= 'z') {
        c = (char)(c - 'a' + 'A');
    }
    if (strchr(LEFT_KEYS, c) && c) {
        return GAME_LEFT;
    }
    if (strchr(RIGHT_KEYS, c) && c) {
        return GAME_RIGHT;
    }
    return -1;
}

uint32_t game_rand(struct game *g, uint32_t n) {
    /* xorshift32 — small, fast, and repeatable from a seed, which matters when
       we want the same run twice while tuning. */
    g->seed ^= g->seed << 13;
    g->seed ^= g->seed >> 17;
    g->seed ^= g->seed << 5;
    return n ? g->seed % n : g->seed;
}

/* ================================================================= prompts */

static void fill(struct game_prompt *p, const char *text, uint8_t mods, uint8_t hold,
                 uint8_t flags) {
    memset(p, 0, sizeof(*p));
    snprintf(p->text, sizeof(p->text), "%s", text);
    p->len = (uint8_t)strlen(p->text);
    p->mods = mods;
    p->hold = hold ? hold : 1;
    p->flags = (uint8_t)(PROMPT_ON | flags);
    if (mods) {
        snprintf(p->label, sizeof(p->label), "%c%s", mod_glyph(mods), p->text);
    } else {
        snprintf(p->label, sizeof(p->label), "%s", p->text);
    }
}

/* Every live prompt must start with a different keystroke, so the first key
   you press says unambiguously which one you're typing. */
static bool first_taken(const struct game *g, int slot, char c, uint8_t mods) {
    for (int i = 0; i < GAME_SLOTS; i++) {
        const struct game_prompt *p = &g->prompt[i];

        if (i != slot && (p->flags & PROMPT_ON) && p->text[0] == c && p->mods == mods) {
            return true;
        }
    }
    return false;
}

static uint8_t hold_now(const struct game *g) {
    const struct mode_info *m = &MODES[g->mode];
    int h = m->hold_hi - g->hits / HOLD_EVERY;

    return (uint8_t)(h < m->hold_lo ? m->hold_lo : h);
}

/* A letter for one hand. The pool starts at that hand's four home-row letters
   and opens up one letter at a time in frequency order; a letter that has
   just opened is always the next one asked for, so you meet it on purpose.
   After that, letters come up as often as English uses them. */
static char pick_letter(struct game *g, int side, char prev, uint8_t mods, bool *fresh) {
    const char *order = side == GAME_LEFT ? english_left_order : english_right_order;
    int all = (int)strlen(order);
    int open = HOME_LETTERS + g->hits / UNLOCK_EVERY;
    uint32_t sum = 0;

    *fresh = false;
    if (open > all) {
        open = all;
    }
    if (g->intro[side] < open && !first_taken(g, side, order[g->intro[side]], mods)) {
        *fresh = true;
        return order[g->intro[side]++];
    }

    for (int pass = 0; pass < 2 && !sum; pass++) {
        for (int i = 0; i < g->intro[side]; i++) {
            char c = order[i];

            if ((pass == 0 && c == prev) || first_taken(g, side, c, mods)) {
                continue;
            }
            sum += english_letter_freq[c - 'A'];
        }
        if (!sum) {
            continue;
        }
        {
            uint32_t r = game_rand(g, sum);

            for (int i = 0; i < g->intro[side]; i++) {
                char c = order[i];
                uint32_t w = english_letter_freq[c - 'A'];

                if ((pass == 0 && c == prev) || first_taken(g, side, c, mods)) {
                    continue;
                }
                if (r < w) {
                    return c;
                }
                r -= w;
            }
        }
    }
    return order[0];
}

static void gram_pool(const struct game *g, uint8_t mode, const struct game_gram **list,
                      int *open) {
    int n;
    int start;
    int grow;

    switch (mode) {
    case MODE_BIGRAMS:
        *list = english_bigrams;
        n = english_bigram_count;
        start = BIGRAM_START;
        grow = BIGRAM_GROW;
        break;
    case MODE_TRIGRAMS:
        *list = english_trigrams;
        n = english_trigram_count;
        start = TRIGRAM_START;
        grow = TRIGRAM_GROW;
        break;
    default:
        *list = english_words;
        n = english_word_count;
        start = WORD_START;
        grow = WORD_GROW;
        break;
    }
    *open = start + g->hits / grow;
    if (*open > n) {
        *open = n;
    }
}

/* A pair, triple or word, weighted by how often English uses it. `side` keeps
   it to the ones whose first letter is on that hand (-1 for either), so the
   hand that starts it is the way it moves you. Returns NULL only if every
   candidate clashes with a live prompt. */
static const struct game_gram *pick_gram(struct game *g, uint8_t mode, int side,
                                         const char *prev, int slot) {
    const struct game_gram *list;
    int open;

    gram_pool(g, mode, &list, &open);

    /* Pass 0 is the rule; pass 1 allows a repeat of the last one; pass 2
       allows the whole list, for the rare corner where the open pool on one
       hand is all clashes. */
    for (int pass = 0; pass < 3; pass++) {
        int n = pass == 2 ? (mode == MODE_BIGRAMS    ? english_bigram_count
                             : mode == MODE_TRIGRAMS ? english_trigram_count
                                                     : english_word_count)
                          : open;
        uint32_t sum = 0;

        for (int i = 0; i < n; i++) {
            const struct game_gram *e = &list[i];

            if ((side >= 0 && game_char_half(e->s[0]) != side) ||
                (pass == 0 && !strcmp(e->s, prev)) || first_taken(g, slot, e->s[0], 0)) {
                continue;
            }
            sum += e->w;
        }
        if (!sum) {
            continue;
        }
        {
            uint32_t r = game_rand(g, sum);

            for (int i = 0; i < n; i++) {
                const struct game_gram *e = &list[i];

                if ((side >= 0 && game_char_half(e->s[0]) != side) ||
                    (pass == 0 && !strcmp(e->s, prev)) || first_taken(g, slot, e->s[0], 0)) {
                    continue;
                }
                if (r < e->w) {
                    return e;
                }
                r -= e->w;
            }
        }
    }
    return NULL;
}

/* Chords take any modifier the harness can deliver. Both hands have all four
   as home-row mods, so whichever hand the letter is on, the other hand holds
   the modifier. */
static uint8_t pick_mod(struct game *g) {
    static const uint8_t bits[] = {GAME_MOD_CTRL, GAME_MOD_ALT, GAME_MOD_SHIFT, GAME_MOD_GUI};
    uint8_t allowed[4];
    int n = 0;

    for (int i = 0; i < 4; i++) {
        if (!g->mod_pool || (g->mod_pool & bits[i])) {
            allowed[n++] = bits[i];
        }
    }
    return n ? allowed[game_rand(g, (uint32_t)n)] : GAME_MOD_SHIFT;
}

static void roll(struct game *g, int slot) {
    struct game_prompt *p = &g->prompt[slot];
    char prev[sizeof(p->text)];
    uint8_t hold = hold_now(g);

    memcpy(prev, p->text, sizeof(prev));
    p->flags = 0;

    if (g->mode == MODE_LETTERS || g->mode == MODE_CHORDS) {
        uint8_t mods = g->mode == MODE_CHORDS ? pick_mod(g) : 0;
        bool fresh;
        char t[2] = {pick_letter(g, slot, prev[0], mods, &fresh), 0};

        /* A new letter gets the full run of repeats, however far in you are. */
        fill(p, t, mods, fresh ? MODES[g->mode].hold_hi : hold, fresh ? PROMPT_NEW : 0);
        return;
    }

    {
        const struct game_gram *e = pick_gram(g, g->mode, slot, prev, slot);

        fill(p, e ? e->s : (slot == SLOT_LEFT ? "T" : "E"), 0, hold, 0);
    }
}

void game_set_prompt(struct game *g, int slot, const char *text, uint8_t flags) {
    fill(&g->prompt[slot], text, 0, 1, flags);
    if (g->cur == slot) {
        g->cur = -1;
    }
}

void game_clear_prompt(struct game *g, int slot) {
    memset(&g->prompt[slot], 0, sizeof(g->prompt[slot]));
    if (g->cur == slot) {
        g->cur = -1;
    }
}

/* The bonus is always one step up from what you're practising: a pair when
   you're on letters, a word when you're on triples. */
bool game_offer_bonus(struct game *g) {
    static const uint8_t up[MODE_COUNT] = {
        [MODE_LETTERS] = MODE_BIGRAMS, [MODE_BIGRAMS] = MODE_TRIGRAMS,
        [MODE_TRIGRAMS] = MODE_WORDS,  [MODE_WORDS] = MODE_WORDS,
        [MODE_CHORDS] = MODE_BIGRAMS,  [MODE_PAD_SHOWN] = MODE_BIGRAMS,
        [MODE_PAD_CALLED] = MODE_BIGRAMS,
    };
    const struct game_gram *e;

    game_clear_prompt(g, SLOT_BONUS);
    e = pick_gram(g, up[g->mode], -1, "", SLOT_BONUS);
    if (!e) {
        return false;
    }
    fill(&g->prompt[SLOT_BONUS], e->s, 0, 1, 0);
    return true;
}

void game_setback(struct game *g) {
    uint16_t start = MODES[g->mode].start;

    if (g->budget < start) {
        g->budget = (uint16_t)(g->budget + (start - g->budget) / 4);
    }
}

/* ================================================================== typing */

static bool accepts(const struct game_prompt *p, const struct game_input *in) {
    return (p->flags & PROMPT_ON) && p->got < p->len && in->ch == p->text[p->got] &&
           in->mods == p->mods;
}

static void complete(struct game *g, int slot) {
    struct game_prompt *p = &g->prompt[slot];
    const struct mode_info *m = &MODES[g->mode];

    g->cur = -1;
    p->got = 0;

    g->hits++;
    g->streak++;
    if (g->streak > g->best_streak) {
        g->best_streak = g->streak;
    }
    /* A point a character, and a streak bonus that is capped: a long run
       should be worth chasing, not worth farming until the number is
       meaningless. */
    {
        uint32_t bonus = g->streak / 5;

        g->score += p->len + (bonus > 5 ? 5 : bonus);
    }

    /* Faster with every key, not every prompt, so a word speeds things up
       as much as the same letters one at a time would. */
    for (int i = 0; i < p->len && g->budget > m->floor; i++) {
        uint16_t d = (uint16_t)((g->budget - m->floor) / PACE_DECAY);

        g->budget = (uint16_t)(g->budget - (d ? d : 1));
    }

    if (g->def->done) {
        g->def->done(g, slot);
    }

    if (!g->def->sides) {
        return;
    }
    if (slot == SLOT_BONUS) {
        game_clear_prompt(g, SLOT_BONUS);
        return;
    }
    if (slot <= SLOT_RIGHT && (p->flags & PROMPT_ON)) {
        if (p->hold > 1) {
            p->hold--;
        } else {
            roll(g, slot);
        }
    }
}

void game_start(struct game *g, const struct game_def *def, uint8_t mode, uint8_t mod_pool,
                uint32_t now, uint32_t seed) {
    bool ok = false;

    memset(g, 0, sizeof(*g));
    g->def = def;
    for (int i = 0; i < def->mode_count; i++) {
        ok |= def->modes[i] == mode;
    }
    g->mode = ok ? mode : def->modes[0];
    g->mod_pool = mod_pool;
    g->budget = MODES[g->mode].start;
    g->now = now;
    g->started = now;
    g->last_act = now;
    g->seed = seed ? seed : 0x1234567u;
    g->cur = -1;
    g->intro[GAME_LEFT] = HOME_LETTERS;
    g->intro[GAME_RIGHT] = HOME_LETTERS;

    if (def->sides) {
        roll(g, SLOT_LEFT);
        roll(g, SLOT_RIGHT);
    }
    if (def->start) {
        def->start(g);
    }
}

void game_key(struct game *g, const struct game_input *in) {
    g->now = in->at;

    /* Any key answers "still playing?" — that is the whole point of the
       question, so it must not also count as a move. */
    if (g->asking) {
        g->asking = false;
        g->last_act = in->at;
        return;
    }

    g->last_act = in->at;

    if (g->over) {
        /* A short deadzone so the keystroke that killed you doesn't also
           restart the run before you've read the score. */
        if (in->at - g->ended > 800) {
            const struct game_def *def = g->def;
            uint32_t seed = g->seed;
            uint8_t mode = g->mode;
            uint8_t pool = g->mod_pool;
            uint16_t best = g->best_streak;

            game_start(g, def, mode, pool, in->at, seed);
            g->best_streak = best;
        }
        return;
    }

    /* Layer keys, modifiers on their own and the like: neither a move nor a
       mistake. */
    if (!in->ch) {
        return;
    }

    if (g->cur >= 0) {
        struct game_prompt *p = &g->prompt[g->cur];

        if (accepts(p, in)) {
            if (++p->got == p->len) {
                complete(g, g->cur);
            }
            return;
        }
        /* Off the rails: that attempt is dropped. The key itself still gets a
           chance to start something, below — changing your mind half way
           through isn't a mistake, only a key that leads nowhere is. */
        p->got = 0;
        g->cur = -1;
    }

    for (int s = 0; s < GAME_SLOTS; s++) {
        struct game_prompt *p = &g->prompt[s];

        if (!accepts(p, in)) {
            continue;
        }
        p->got = 1;
        if (p->len == 1) {
            complete(g, s);
        } else {
            g->cur = (int8_t)s;
        }
        return;
    }

    g->misses++;
    g->streak = 0;
    if (g->def->miss) {
        g->def->miss(g);
    }
}

void game_tick(struct game *g, uint32_t now) {
    uint32_t dt = now - g->now;

    g->now = now;

    /* The world freezes while the question is up: being asked whether you are
       still there must not be able to kill you. */
    if (!g->over && !g->asking && g->def->tick) {
        g->def->tick(g, dt);
        if (g->over) {
            g->ended = now;
        }
    }

    /* Auto-exit. Play keeps you in; quiet gets you asked; silence after the
       question drops you back to the normal screen without you doing anything.
       So the keyboard can never be left silently stuck as a controller. */
    if (!g->asking && now - g->last_act > GAME_IDLE_ASK_MS) {
        g->asking = true;
        g->asked_at = now;
    }
    if (g->asking && now - g->asked_at > GAME_ASK_GRACE_MS) {
        g->want_exit = true;
    }
}

/* ================================================================= drawing */

int game_prompt_w(const struct game_prompt *p) { return fb_text_w(p->label, 1); }

/* The typed part of a prompt is drawn inverted, so a pair or a word shows how
   far through it you are. */
int game_draw_prompt(struct game_fb *f, const struct game_prompt *p, int x, int y) {
    int lead = (int)strlen(p->label) - p->len; /* the modifier glyph, if any */
    int at = x;

    for (int i = 0; p->label[i]; i++) {
        char one[2] = {p->label[i], 0};
        bool inv = (p->flags & PROMPT_INVERT) || (i >= lead && i < lead + p->got);

        if (inv) {
            fb_rect(f, at - 1, y - 1, GAME_FONT_W + 2, GAME_FONT_H + 2, 1);
            fb_text(f, at, y, one, 1, 0);
        } else {
            fb_text(f, at, y, one, 1, 1);
        }
        at += GAME_FONT_W + 1;
    }
    if (p->flags & PROMPT_NEW) {
        fb_hline(f, x, y + GAME_FONT_H + 1, at - x - 1, 1);
    }
    return at - x - 1;
}

static void draw_panel(struct game_fb *f, int x, int y, int w, int h) {
    fb_rect(f, x, y, w, h, 0);
    fb_frame(f, x, y, w, h, 1);
}

static void draw_hud(struct game *g, struct game_fb *f) {
    char buf[16];
    int top = GAME_PLAY_H + 2;
    int sw;

    fb_hline(f, 0, GAME_PLAY_H, GAME_W, 1);
    snprintf(buf, sizeof(buf), "%lu", (unsigned long)g->score);
    sw = fb_text_w(buf, 1);

    if (g->def->sides) {
        const struct game_prompt *l = &g->prompt[SLOT_LEFT];
        const struct game_prompt *r = &g->prompt[SLOT_RIGHT];

        if (l->flags & PROMPT_ON) {
            game_draw_prompt(f, l, 1, top);
        }
        if (r->flags & PROMPT_ON) {
            game_draw_prompt(f, r, GAME_W - 1 - game_prompt_w(r), top);
        }
        fb_text(f, (GAME_W - sw) / 2, top, buf, 1, 1);
    } else {
        /* Called-out options, left to right, and the score in the corner. */
        int x = 2;

        for (int s = 0; s < GAME_SLOTS; s++) {
            const struct game_prompt *p = &g->prompt[s];

            if (p->flags & PROMPT_ON) {
                x += game_draw_prompt(f, p, x, top) + 9;
            }
        }
        fb_text(f, GAME_W - 1 - sw, top, buf, 1, 1);
    }

    /* The streak is the thing worth chasing, so it gets its own mark rather
       than a number to read: one pip per four in a row, up to the width. */
    if (g->streak >= 4 && g->def->sides) {
        int pips = g->streak / 4;

        if (pips > 20) {
            pips = 20;
        }
        for (int i = 0; i < pips; i++) {
            fb_px(f, (GAME_W / 2) - pips + i * 2, top + GAME_FONT_H + 1, 1);
        }
    }
}

void game_draw(struct game *g, struct game_fb *f) {
    fb_clear(f);

    if (g->def->draw) {
        g->def->draw(g, f);
    }

    draw_hud(g, f);

    if (g->over) {
        char buf[20];

        draw_panel(f, 14, 10, 100, 40);
        fb_text(f, 20, 14, "GAME OVER", 1, 1);
        snprintf(buf, sizeof(buf), "SCORE %lu", (unsigned long)g->score);
        fb_text(f, 20, 24, buf, 1, 1);
        snprintf(buf, sizeof(buf), "BEST RUN %u", g->best_streak);
        fb_text(f, 20, 33, buf, 1, 1);
        snprintf(buf, sizeof(buf), "%lus %s", (unsigned long)((g->ended - g->started) / 1000),
                 game_mode_name(g->mode));
        fb_text(f, 20, 42, buf, 1, 1);
    }

    if (g->asking) {
        uint32_t left = GAME_ASK_GRACE_MS - (g->now - g->asked_at);
        char buf[20];

        draw_panel(f, 10, 18, 108, 28);
        fb_text(f, 16, 23, "STILL PLAYING?", 1, 1);
        snprintf(buf, sizeof(buf), "ANY KEY - %lus", (unsigned long)(left / 1000 + 1));
        fb_text(f, 16, 34, buf, 1, 1);
    }
}

const struct game_def *const game_list[] = {&game_catch, &game_racer, &game_balance,
                                            &game_pilot};
const int game_count = sizeof(game_list) / sizeof(game_list[0]);
