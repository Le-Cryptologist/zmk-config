/*
 * The engine: everything the games share.
 *
 * It owns the prompts, the pace, the levels, the scoring, the miss counting
 * and the auto-exit. A game never sees a keystroke — it is told "the prompt in
 * this slot was typed in full" or "that was a miss", which is what keeps the
 * games small enough to be worth writing several of.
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

/* Per kind of prompt: the pace it starts at and the fastest it gets (ms per
   prompt), and how many times a prompt repeats before it changes, at first
   and by the end of a level. A pair or a word takes longer to read and type
   than a letter, so it gets more time; a chord or a combo sits in between,
   because finding the modifier or the second key is the slow part. The two
   progressions have none of their own: they take their level's. */
struct mode_info {
    const char *name;
    uint16_t start, floor;
    uint8_t hold_hi, hold_lo;
};

static const struct mode_info MODES[MODE_COUNT] = {
    [MODE_ONE_HAND] = {"ONE HAND", 0, 0, 1, 1},
    [MODE_LEAD_HAND] = {"LEAD HAND", 0, 0, 1, 1},
    [MODE_LETTERS] = {"LETTERS", 1800, 500, 4, 1},
    [MODE_BIGRAMS] = {"BIGRAMS", 2000, 700, 3, 1},
    [MODE_TRIGRAMS] = {"TRIGRAMS", 2500, 900, 2, 1},
    [MODE_WORDS] = {"WORDS", 3000, 1100, 1, 1},
    [MODE_CHORDS] = {"CHORDS", 2200, 800, 3, 1},
    [MODE_COMBOS] = {"COMBOS", 2200, 800, 3, 1},
    [MODE_PAD_SHOWN] = {"SHOWN", 1800, 600, 1, 1},
    [MODE_PAD_CALLED] = {"CALLED", 2100, 700, 1, 1},
};

/* What each level of a progression asks for. */
static const uint8_t LEVEL_KIND[GAME_LEVELS] = {MODE_LETTERS, MODE_BIGRAMS, MODE_TRIGRAMS};

/* How many prompts each level lasts. The letters are quickest to get
   through, and the last level goes on for as long as you do; its length is
   also what the repeats come down over in the practice modes. */
static const uint8_t LEVEL_LEN[GAME_LEVELS] = {48, 60, 72};

const uint8_t game_typing_modes[GAME_TYPING_MODE_COUNT] = {
    MODE_ONE_HAND, MODE_LEAD_HAND, MODE_BIGRAMS, MODE_TRIGRAMS,
    MODE_WORDS,    MODE_CHORDS,    MODE_COMBOS,
};

static const char *const LAYOUT_NAMES[LAYOUT_COUNT] = {
    [LAYOUT_CORNERS] = "CORNERS",
    [LAYOUT_WINGS] = "WINGS",
    [LAYOUT_TABS] = "TABS",
};

/* Each key of a completed prompt takes 1/PACE_DECAY of the distance between
   the pace and its floor: about a third of the way there after 50 keys, nine
   tenths after 115. */
#define PACE_DECAY 50
#define UNLOCK_EVERY 4 /* completions per new letter on each hand: all open by a level's end */
#define HOME_LETTERS 4
#define BANNER_MS 1500 /* the level-up banner, during which the world waits */

/* How fast each pool opens up: the top `start` entries at first, one more
   every `grow` completions on the level. The one-hand lists and the combos
   are per hand, the rest are shared and split by first letter. */
#define BIGRAM_START 10
#define BIGRAM_GROW 4
#define TRIGRAM_START 8
#define TRIGRAM_GROW 4
#define WORD_START 16
#define WORD_GROW 3
#define HAND_START 4
#define HAND_GROW 3
#define COMBO_START 3
#define COMBO_GROW 4

/* The symbols the base layer's combos type, by the hand whose keys make
   them: the vertical pairs on each hand, and the bracket pairs across the
   right hand's home and bottom rows. Each list is in rough order of how often
   prose and code use them, which is the order they open up in. */
static const struct game_gram COMBOS_LEFT[] = {
    {"=", 30}, {"@", 20}, {"#", 15}, {"$", 12}, {"%", 10}, {"`", 10}, {"\\", 6}, {"~", 6},
};
static const struct game_gram COMBOS_RIGHT[] = {
    {"-", 40}, {"(", 30}, {")", 30}, {"/", 25}, {"_", 15}, {"*", 12},
    {"&", 10}, {"+", 10}, {"[", 8},  {"]", 8},  {"|", 6},  {"^", 4},
};
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

const char *game_mode_name(uint8_t mode) { return mode < MODE_COUNT ? MODES[mode].name : "?"; }

const char *game_layout_name(uint8_t layout) {
    return layout < LAYOUT_COUNT ? LAYOUT_NAMES[layout] : "?";
}

static bool progression(const struct game *g) { return game_mode_has_levels(g->mode); }

/* What the prompts are made of right now: the mode, or a progression's level. */
static uint8_t kind(const struct game *g) {
    return progression(g) ? LEVEL_KIND[g->level < GAME_LEVELS ? g->level : 0] : g->mode;
}

static int level_len(const struct game *g) {
    return LEVEL_LEN[progression(g) ? g->level : GAME_LEVELS - 1];
}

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

/* When a prompt becomes something new, so a layout can catch the eye with
   it. Another round of the same prompt isn't new. */
static void stamp(struct game *g, struct game_prompt *p, const char *was, uint8_t was_flags,
                  uint32_t born) {
    bool same = (was_flags & PROMPT_ON) && !strcmp(was, p->label) &&
                (was_flags & PROMPT_INVERT) == (p->flags & PROMPT_INVERT);

    p->born = same ? born : g->now;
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

/* Repeats come down in even steps over a level: steady while it's new, a
   fresh prompt every time by the end. */
static uint8_t hold_now(const struct game *g) {
    const struct mode_info *m = &MODES[kind(g)];
    int step = level_len(g) / (m->hold_hi - m->hold_lo + 1);
    int h = m->hold_hi - g->level_hits / step;

    return (uint8_t)(h < m->hold_lo ? m->hold_lo : h);
}

/* A letter for one hand. The pool starts at that hand's four home-row letters
   and opens up one letter at a time in frequency order; a letter that has
   just opened is always the next one asked for, so you meet it on purpose.
   After that, letters come up as often as English uses them. */
static char pick_letter(struct game *g, int side, char prev, uint8_t mods, bool *fresh) {
    const char *order = side == GAME_LEFT ? english_left_order : english_right_order;
    int all = (int)strlen(order);
    int open = HOME_LETTERS + g->level_hits / UNLOCK_EVERY;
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

/* Where a pair, triple, word or combo comes from. */
struct source {
    const struct game_gram *list;
    int n;     /* entries in the list */
    int open;  /* how many of them are in play so far */
    bool lead; /* only the ones whose first letter is on the side's hand */
};

static void source(const struct game *g, uint8_t what, int side, struct source *src) {
    int start;
    int grow;

    src->lead = side >= 0;
    switch (what) {
    case MODE_BIGRAMS:
    case MODE_TRIGRAMS:
        if (g->mode == MODE_ONE_HAND && side >= 0) {
            src->list = what == MODE_BIGRAMS ? english_hand_bigrams[side]
                                             : english_hand_trigrams[side];
            src->n = ENGLISH_HAND_GRAMS;
            src->lead = false; /* every letter is on that hand already */
            start = HAND_START;
            grow = HAND_GROW;
        } else if (what == MODE_BIGRAMS) {
            src->list = english_bigrams;
            src->n = english_bigram_count;
            start = BIGRAM_START;
            grow = BIGRAM_GROW;
        } else {
            src->list = english_trigrams;
            src->n = english_trigram_count;
            start = TRIGRAM_START;
            grow = TRIGRAM_GROW;
        }
        break;
    case MODE_COMBOS:
        src->list = side == GAME_RIGHT ? COMBOS_RIGHT : COMBOS_LEFT;
        src->n = side == GAME_RIGHT ? COUNT(COMBOS_RIGHT) : COUNT(COMBOS_LEFT);
        src->lead = false; /* symbols aren't on either hand's letters */
        start = COMBO_START;
        grow = COMBO_GROW;
        break;
    default:
        src->list = english_words;
        src->n = english_word_count;
        start = WORD_START;
        grow = WORD_GROW;
        break;
    }
    src->open = start + g->level_hits / grow;
    if (src->open > src->n) {
        src->open = src->n;
    }
}

/* A pair, triple, word or combo, weighted by how often it's used. `side`
   keeps it to that hand (-1 for either), so the hand that starts it is the
   way it moves you. Returns NULL only if every candidate clashes with a live
   prompt. */
static const struct game_gram *pick_gram(struct game *g, uint8_t what, int side,
                                         const char *prev, int slot) {
    struct source src;

    source(g, what, side, &src);

    /* Pass 0 is the rule; pass 1 allows a repeat of the last one; pass 2
       allows the whole list, for the rare corner where the open pool on one
       hand is all clashes. */
    for (int pass = 0; pass < 3; pass++) {
        int n = pass == 2 ? src.n : src.open;
        uint32_t sum = 0;

        for (int i = 0; i < n; i++) {
            const struct game_gram *e = &src.list[i];

            if ((src.lead && game_char_half(e->s[0]) != side) ||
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
                const struct game_gram *e = &src.list[i];

                if ((src.lead && game_char_half(e->s[0]) != side) ||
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
    char was[sizeof(p->label)];
    uint8_t was_flags = p->flags;
    uint32_t born = p->born;
    uint8_t hold = hold_now(g);
    uint8_t what = kind(g);

    memcpy(prev, p->text, sizeof(prev));
    memcpy(was, p->label, sizeof(was));
    p->flags = 0;

    if (what == MODE_LETTERS || what == MODE_CHORDS) {
        uint8_t mods = what == MODE_CHORDS ? pick_mod(g) : 0;
        bool fresh;
        char t[2] = {pick_letter(g, slot, prev[0], mods, &fresh), 0};

        /* A new letter gets the full run of repeats, however far in you are. */
        fill(p, t, mods, fresh ? MODES[what].hold_hi : hold, fresh ? PROMPT_NEW : 0);
    } else {
        const struct game_gram *e = pick_gram(g, what, slot, prev, slot);

        fill(p, e ? e->s : (slot == SLOT_LEFT ? "T" : "E"), 0, hold, 0);
    }
    stamp(g, p, was, was_flags, born);
}

void game_set_prompt(struct game *g, int slot, const char *text, uint8_t flags) {
    struct game_prompt *p = &g->prompt[slot];
    char was[sizeof(p->label)];
    uint8_t was_flags = p->flags;
    uint32_t born = p->born;

    memcpy(was, p->label, sizeof(was));
    fill(p, text, 0, 1, flags);
    stamp(g, p, was, was_flags, born);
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
        [MODE_LETTERS] = MODE_BIGRAMS,  [MODE_BIGRAMS] = MODE_TRIGRAMS,
        [MODE_TRIGRAMS] = MODE_WORDS,   [MODE_WORDS] = MODE_WORDS,
        [MODE_CHORDS] = MODE_BIGRAMS,   [MODE_COMBOS] = MODE_BIGRAMS,
        [MODE_PAD_SHOWN] = MODE_BIGRAMS, [MODE_PAD_CALLED] = MODE_BIGRAMS,
    };
    const struct game_gram *e;

    game_clear_prompt(g, SLOT_BONUS);
    e = pick_gram(g, up[kind(g)], -1, "", SLOT_BONUS);
    if (!e) {
        return false;
    }
    fill(&g->prompt[SLOT_BONUS], e->s, 0, 1, 0);
    g->prompt[SLOT_BONUS].born = g->now;
    return true;
}

void game_setback(struct game *g) {
    uint16_t start = MODES[kind(g)].start;

    if (g->budget < start) {
        g->budget = (uint16_t)(g->budget + (start - g->budget) / 4);
    }
}

static bool banner_up(const struct game *g) {
    return g->banner_at && g->now - g->banner_at < BANNER_MS;
}

/* On to the next level: a fresh pool, the pace back to that level's start,
   and a moment to read the banner before anything moves again. */
static void level_up(struct game *g) {
    g->level++;
    g->level_hits = 0;
    g->budget = MODES[kind(g)].start;
    g->banner_at = g->now | 1;
    g->cur = -1;
    roll(g, SLOT_LEFT);
    roll(g, SLOT_RIGHT);
}

/* ================================================================== typing */

static bool accepts(const struct game_prompt *p, const struct game_input *in) {
    return (p->flags & PROMPT_ON) && p->got < p->len && in->ch == p->text[p->got] &&
           in->mods == p->mods;
}

static void complete(struct game *g, int slot) {
    struct game_prompt *p = &g->prompt[slot];
    const struct mode_info *m = &MODES[kind(g)];

    g->cur = -1;
    p->got = 0;

    g->hits++;
    g->level_hits++;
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
    if (progression(g) && g->level + 1 < GAME_LEVELS && g->level_hits >= level_len(g)) {
        level_up(g);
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

static void begin(struct game *g, const struct game_def *def, uint8_t mode, uint8_t mod_pool,
                  uint32_t now, uint32_t seed, uint8_t level, uint8_t layout) {
    bool ok = false;

    memset(g, 0, sizeof(*g));
    g->def = def;
    for (int i = 0; i < def->mode_count; i++) {
        ok |= def->modes[i] == mode;
    }
    g->mode = ok ? mode : def->modes[0];
    g->level = progression(g) && level < GAME_LEVELS ? level : 0;
    g->mod_pool = mod_pool;
    g->budget = MODES[kind(g)].start;
    g->now = now;
    g->started = now;
    g->last_act = now;
    g->seed = seed ? seed : 0x1234567u;
    g->cur = -1;
    g->intro[GAME_LEFT] = HOME_LETTERS;
    g->intro[GAME_RIGHT] = HOME_LETTERS;
    g->layout = layout;
    g->play_h = GAME_H - GAME_STRIP_H;
    g->meter = -1;
    if (g->level) {
        /* Straight in at a later level, and a reminder of which it is. */
        g->banner_at = now | 1;
    }

    if (def->sides) {
        roll(g, SLOT_LEFT);
        roll(g, SLOT_RIGHT);
    }
    if (def->start) {
        def->start(g);
    }
}

void game_start(struct game *g, const struct game_def *def, uint8_t mode, uint8_t level,
                uint8_t mod_pool, uint32_t now, uint32_t seed) {
    begin(g, def, mode, mod_pool, now, seed, level,
          def->layout_count ? def->layouts[0] : LAYOUT_CORNERS);
}

int game_key(struct game *g, const struct game_input *in) {
    uint32_t since = in->at - g->last_act;

    g->now = in->at;

    /* Any key answers "still playing?" — that is the whole point of the
       question, so it must not also count as a move. */
    if (g->asking) {
        g->asking = false;
        g->last_act = in->at;
        return GAME_KEY_IGNORED;
    }

    g->last_act = in->at;

    if (g->over) {
        /* A short deadzone so the keystroke that killed you doesn't also
           restart the run before you've read the score. The new run starts
           at the level this one reached. */
        if (in->at - g->ended > 800) {
            const struct game_def *def = g->def;
            uint32_t best = g->score > g->best ? g->score : g->best;
            uint16_t best_streak = g->best_streak;

            begin(g, def, g->mode, g->mod_pool, in->at, g->seed, g->level, g->layout);
            g->best = best;
            g->best_streak = best_streak;
        }
        return GAME_KEY_IGNORED;
    }

    /* Layer keys, modifiers on their own, keys while the level banner is up:
       neither a move nor a mistake. */
    if (!in->ch || banner_up(g)) {
        return GAME_KEY_IGNORED;
    }

    if (g->cur >= 0) {
        struct game_prompt *p = &g->prompt[g->cur];

        if (accepts(p, in)) {
            g->react = (uint16_t)(since > 0xffff ? 0xffff : since);
            if (++p->got == p->len) {
                complete(g, g->cur);
                return GAME_KEY_DONE;
            }
            return GAME_KEY_HIT;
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
        /* From whichever came later: your last key, or the prompt changing. */
        {
            uint32_t seen = in->at - p->born;
            uint32_t r = seen < since ? seen : since;

            g->react = (uint16_t)(r > 0xffff ? 0xffff : r);
        }
        p->got = 1;
        if (p->len == 1) {
            complete(g, s);
            return GAME_KEY_DONE;
        }
        g->cur = (int8_t)s;
        return GAME_KEY_HIT;
    }

    g->react = (uint16_t)(since > 0xffff ? 0xffff : since);
    g->misses++;
    g->streak = 0;
    if (g->def->miss) {
        g->def->miss(g);
    }
    return GAME_KEY_MISS;
}

void game_tick(struct game *g, uint32_t now) {
    uint32_t dt = now - g->now;

    g->now = now;

    /* The world freezes while the question or the level banner is up: neither
       must be able to kill you. */
    if (!g->over && !g->asking && !banner_up(g) && g->def->tick) {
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

/* How a label is inked. PLAIN is white on black. HALO cuts a black outline
   around each stroke first, so it reads over whatever the game drew behind
   it. XOR flips whatever is underneath, for text on a solid tab. */
enum { INK_PLAIN, INK_HALO, INK_XOR };

/* The typed part of a prompt is drawn inverted, so a pair or a word shows how
   far through it you are; so is all of a warp. One block for the whole
   inverted run, so XOR doesn't leave seams where neighbours overlap. */
static int draw_label(struct game_fb *f, const struct game_prompt *p, int x, int y, int s,
                      int ink) {
    int n = (int)strlen(p->label);
    int lead = n - p->len; /* the modifier glyph, if any */
    int adv = (GAME_FONT_W + 1) * s;
    bool all = (p->flags & PROMPT_INVERT) != 0;
    int from = all ? 0 : lead;
    int to = all ? n : lead + p->got;
    int w = n * adv - s;

    for (int i = 0; i < n && ink != INK_XOR; i++) {
        char one[2] = {p->label[i], 0};

        if (i >= from && i < to) {
            continue;
        }
        if (ink == INK_HALO) {
            fb_text_halo(f, x + i * adv, y, one, s);
        } else {
            fb_text(f, x + i * adv, y, one, s, 1);
        }
    }
    /* A pixel of margin all round: at twice the size, more would run the
       block into the next letter. */
    if (to > from) {
        fb_rect(f, x + from * adv - 1, y - 1, (to - from) * adv - s + 2, GAME_FONT_H * s + 2,
                ink == INK_XOR ? 2 : 1);
    }
    for (int i = 0; i < n; i++) {
        char one[2] = {p->label[i], 0};

        if (ink == INK_XOR) {
            fb_text(f, x + i * adv, y, one, s, 2);
        } else if (i >= from && i < to) {
            fb_text(f, x + i * adv, y, one, s, 0);
        }
    }
    if (p->flags & PROMPT_NEW) {
        int uy = y + (GAME_FONT_H + 1) * s;

        if (ink == INK_HALO) {
            fb_rect(f, x - 1, uy - 1, w + 2, s + 2, 0);
        }
        fb_rect(f, x, uy, w, s, ink == INK_XOR ? 2 : 1);
    }
    return w;
}

int game_draw_prompt(struct game_fb *f, const struct game_prompt *p, int x, int y) {
    return draw_label(f, p, x, y, 1, INK_PLAIN);
}

static int label_w(const struct game_prompt *p, int s) { return fb_text_w(p->label, s); }

/* Twice the size whenever it fits the room it has; otherwise the old size, so
   a long word still fits. */
static int fit(const struct game_prompt *p, int room) { return label_w(p, 2) <= room ? 2 : 1; }

static bool on(const struct game_prompt *p) { return (p->flags & PROMPT_ON) != 0; }

static void draw_panel(struct game_fb *f, int x, int y, int w, int h) {
    fb_rect(f, x, y, w, h, 0);
    fb_frame(f, x, y, w, h, 1);
}

/* The strip along the bottom: lives (or the clock) on the left, the streak in
   the middle, the score on the right. Small, because it's for between runs
   more than during them. In a progression the line along its top fills in as
   the next level gets closer: solid up to where you are, dotted after. */
static void draw_strip(struct game *g, struct game_fb *f) {
    static const uint8_t HEART[5] = {0x50, 0xf8, 0xf8, 0x70, 0x20};
    int y = g->play_h + 2;
    char buf[12];

    if (progression(g) && g->level + 1 < GAME_LEVELS) {
        int done = GAME_W * g->level_hits / level_len(g);

        fb_hline(f, 0, g->play_h, done, 1);
        for (int x = done; x < GAME_W; x += 2) {
            fb_px(f, x, g->play_h, 1);
        }
    } else {
        fb_hline(f, 0, g->play_h, GAME_W, 1);
    }
    if (g->meter >= 0) {
        fb_frame(f, 0, y, 42, 5, 1);
        fb_rect(f, 1, y + 1, 40 * g->meter / 1000, 3, 1);
    } else {
        for (int i = 0; i < g->lives; i++) {
            fb_blit(f, HEART, 5, 5, i * 7, y, 1);
        }
    }
    if (g->streak >= 4) {
        int n = g->streak / 4 > 16 ? 16 : g->streak / 4;

        for (int i = 0; i < n; i++) {
            fb_vline(f, GAME_W / 2 - n * 3 / 2 + i * 3, y + 1, 3, 1);
        }
    }
    snprintf(buf, sizeof(buf), "%lu", (unsigned long)g->score);
    fb_digits(f, GAME_W - fb_digits_w(buf), y, buf);
}

/* Something that has just appeared gets a frame that snaps in around it: the
   text never moves, so it's legible from the first frame, and the motion is
   only there for the corner of the eye. Ease-out, so it is quickest at the
   start. */
#define PING_MS 200
#define PING_PX 7

static void draw_ping(const struct game *g, struct game_fb *f, uint32_t born, int x, int y,
                      int w, int h) {
    uint32_t age = g->now - born;
    uint32_t rest;
    int k;

    if (age >= PING_MS) {
        return;
    }
    rest = PING_MS - age;
    k = (int)(PING_PX * rest * rest / (PING_MS * PING_MS));
    if (k > 0) {
        fb_frame(f, x - k, y - k, w + 2 * k, h + 2 * k, 1);
    }
}

/* CORNERS: each prompt in its top corner, as big as it fits, outlined so the
   field shows through around it. */
static void draw_corners(struct game *g, struct game_fb *f) {
    const struct game_prompt *l = &g->prompt[SLOT_LEFT];
    const struct game_prompt *r = &g->prompt[SLOT_RIGHT];

    if (on(l)) {
        draw_label(f, l, 2, 2, fit(l, GAME_W / 2 - 6), INK_HALO);
    }
    if (on(r)) {
        int s = fit(r, GAME_W / 2 - 6);

        draw_label(f, r, GAME_W - 2 - label_w(r, s), 2, s, INK_HALO);
    }
}

/* WINGS: the prompts ride either side of whatever you steer, so the eye
   never has to leave it. Where there's no room beside it, against a wall,
   that prompt tucks in above (or below) instead. */
static void draw_wings(struct game *g, struct game_fb *f) {
    int ax = g->actor.x;
    int ay = g->actor.y;

    if (!g->actor.hw) {
        draw_corners(g, f);
        return;
    }
    for (int side = GAME_LEFT; side <= GAME_RIGHT; side++) {
        const struct game_prompt *p = &g->prompt[side == GAME_LEFT ? SLOT_LEFT : SLOT_RIGHT];
        int s = fit(p, 34);
        int w = label_w(p, s);
        int h = GAME_FONT_H * s;
        int x = side == GAME_LEFT ? ax - g->actor.hw - 4 - w : ax + g->actor.hw + 4;
        int y = ay - h / 2;

        if (!on(p)) {
            continue;
        }
        if (x < 2 || x + w > GAME_W - 2) {
            x = x < 2 ? 2 : GAME_W - 2 - w;
            y = g->actor.spill < 0 ? ay - h / 2 - h - 4 : ay + h / 2 + 4;
        }
        y = y < 2 ? 2 : y > g->play_h - 2 - h ? g->play_h - 2 - h : y;
        draw_label(f, p, x, y, s, INK_HALO);
    }
}

/* A solid tab against the right or top edge of the screen. It inverts what's
   behind it rather than covering it, so anything passing underneath still
   shows, as black. The corners away from the edge are rounded off. */
enum { TAB_RIGHT, TAB_TOP };

static void draw_tab(struct game_fb *f, int x, int y, int w, int h, int edge) {
    fb_rect(f, x, y, w, h, 2);
    fb_px(f, x, y + h - 1, 2);
    if (edge == TAB_RIGHT) {
        fb_px(f, x, y, 2);
    } else {
        fb_px(f, x + w - 1, y + h - 1, 2);
    }
}

/* Pilot in CALLED: the options in number order, big, in a row centred on cx,
   with nothing about where they sit to give the direction away. */
static void draw_called(struct game *g, struct game_fb *f, int cx, int y, int ink) {
    int w = 0;
    int x;

    for (int s = 0; s < GAME_SLOTS; s++) {
        if (on(&g->prompt[s])) {
            w += label_w(&g->prompt[s], 2) + 8;
        }
    }
    x = cx - (w - 8) / 2;
    if (x < 2) {
        x = 2;
    }
    if (x + w - 8 > GAME_W - 2) {
        x = GAME_W - 2 - (w - 8);
    }
    for (int s = 0; s < GAME_SLOTS; s++) {
        if (on(&g->prompt[s])) {
            x += draw_label(f, &g->prompt[s], x, y, 2, ink) + 8;
        }
    }
}

/* Pilot in SHOWN: a lit map of the pad at the right edge, each called number
   in its place on it (1 2 3 on top, like a phone) and you in the middle. */
static void draw_padmap(struct game *g, struct game_fb *f) {
    const int cw = 9;
    const int ch = 11;
    int tw = 3 * cw + 4;
    int th = 3 * ch + 3;
    int tx = GAME_W - tw;
    int ty = (g->play_h - th) / 2;

    draw_tab(f, tx, ty, tw, th, TAB_RIGHT);
    for (int d = 1; d <= 9; d++) {
        int kx = tx + 3 + (d - 1) % 3 * cw;
        int ky = ty + 2 + (d - 1) / 3 * ch;
        const struct game_prompt *p = NULL;

        for (int s = 0; s < GAME_SLOTS; s++) {
            if (on(&g->prompt[s]) && g->prompt[s].text[0] == '0' + d) {
                p = &g->prompt[s];
            }
        }
        if (p) {
            draw_label(f, p, kx + 1, ky + 2, 1, INK_XOR);
        } else if (d == 5) {
            /* You: the middle of the pad is where you are. */
            fb_rect(f, kx + 2, ky + 4, 3, 3, 2);
        } else {
            fb_px(f, kx + 3, ky + 5, 2);
        }
    }
}

/* TABS, Pilot's: the pad map when the numbers are shown, a tab hanging from
   the top edge with the called numbers in it when they aren't. */
static void draw_tabs(struct game *g, struct game_fb *f) {
    int w = 0;

    if (g->mode == MODE_PAD_SHOWN) {
        draw_padmap(g, f);
        return;
    }
    for (int s = 0; s < GAME_SLOTS; s++) {
        if (on(&g->prompt[s])) {
            w += label_w(&g->prompt[s], 2) + 8;
        }
    }
    if (w) {
        draw_tab(f, (GAME_W - w - 2) / 2, 0, w + 2, GAME_FONT_H * 2 + 5, TAB_TOP);
        draw_called(g, f, GAME_W / 2, 2, INK_XOR);
    }
}

/* LEVEL 2, and what it's made of, while the world waits a moment. */
static void draw_banner(struct game *g, struct game_fb *f) {
    char buf[12];
    const char *what = game_mode_name(kind(g));
    int w;
    int x;

    snprintf(buf, sizeof(buf), "LEVEL %u", g->level + 1);
    w = fb_text_w(buf, 2);
    x = (GAME_W - w) / 2;
    draw_panel(f, x - 8, 11, w + 16, 34);
    draw_ping(g, f, g->banner_at, x - 8, 11, w + 16, 34);
    fb_text(f, x, 15, buf, 2, 1);
    fb_text(f, (GAME_W - fb_text_w(what, 1)) / 2, 34, what, 1, 1);
}

/* Text at the right edge of a panel row. */
static void text_right(struct game_fb *f, int right, int y, const char *s, int v) {
    fb_text(f, right - fb_text_w(s, 1), y, s, 1, v);
}

/* A key name drawn as a lit cap, so "ESC MENU" reads as a key and a place. */
static int draw_cap(struct game_fb *f, int x, int y, const char *key) {
    int w = fb_text_w(key, 1);

    fb_rect(f, x - 1, y - 1, w + 2, GAME_FONT_H + 2, 1);
    fb_text(f, x, y, key, 1, 0);
    return w + 1;
}

static void draw_over(struct game *g, struct game_fb *f) {
    const int x = 9;
    const int right = GAME_W - 9;
    uint32_t best = g->score > g->best ? g->score : g->best;
    char buf[20];
    int cx;

    draw_panel(f, 4, 2, GAME_W - 8, 53);
    fb_text(f, x, 6, "GAME OVER", 1, 1);
    snprintf(buf, sizeof(buf), "%lus", (unsigned long)((g->ended - g->started) / 1000));
    text_right(f, right, 6, buf, 1);

    fb_text(f, x, 17, "SCORE", 1, 1);
    snprintf(buf, sizeof(buf), "%lu", (unsigned long)g->score);
    text_right(f, right, 17, buf, 1);

    fb_text(f, x, 26, g->score > g->best && g->best ? "NEW BEST" : "BEST", 1, 1);
    snprintf(buf, sizeof(buf), "%lu", (unsigned long)best);
    text_right(f, right, 26, buf, 1);

    if (progression(g)) {
        snprintf(buf, sizeof(buf), "LEVEL %u %s", g->level + 1, game_mode_name(kind(g)));
    } else {
        snprintf(buf, sizeof(buf), "%s", game_mode_name(g->mode));
    }
    fb_text(f, x, 35, buf, 1, 1);

    /* Only once a key would actually do something. */
    if (g->now - g->ended > 800) {
        cx = x + 1;
        cx += draw_cap(f, cx, 46, "ANY") + 5;
        cx += fb_text(f, cx, 46, "AGAIN", 1, 1) + 7;
        cx += draw_cap(f, cx, 46, "ESC") + 5;
        fb_text(f, cx, 46, "MENU", 1, 1);
    }
}

void game_draw(struct game *g, struct game_fb *f) {
    fb_clear(f);
    memset(&g->actor, 0, sizeof(g->actor));

    if (g->def->draw) {
        g->def->draw(g, f);
    }

    switch (g->layout) {
    case LAYOUT_WINGS:
        draw_wings(g, f);
        break;
    case LAYOUT_TABS:
        draw_tabs(g, f);
        break;
    default:
        draw_corners(g, f);
        break;
    }
    draw_strip(g, f);

    if (g->over) {
        draw_over(g, f);
    } else if (banner_up(g)) {
        draw_banner(g, f);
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

/* In the menu's order. Balance is last: it's the one least played. */
const struct game_def *const game_list[] = {&game_catch, &game_racer, &game_pilot,
                                            &game_balance};
const int game_count = sizeof(game_list) / sizeof(game_list[0]);
