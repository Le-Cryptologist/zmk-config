/*
 * The Totem dongle game — portable core.
 *
 * Nothing in here knows about ZMK, Zephyr or LVGL. It draws into a plain
 * 1-bit framebuffer laid out exactly like the dongle's canvas (128x64, 16
 * bytes a row, leftmost pixel in the high bit), which is what lets the same
 * code run on the Mac under sim/ and on the dongle under the firmware glue.
 *
 * Tune the game in the simulator. Only flash once it is fun.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef TOTEM_GAME_H
#define TOTEM_GAME_H

#include <stdbool.h>
#include <stdint.h>

#define GAME_W 128
#define GAME_H 64
#define GAME_STRIDE (GAME_W / 8)
#define GAME_BYTES (GAME_STRIDE * GAME_H)

/* The bottom strip belongs to the engine: lives (or a clock), the streak and
   the score. Games get everything above it, g->play_h rows. */
#define GAME_STRIP_H 7

/* Where a game's prompts go. Each game offers the ones that suit it. */
enum game_layout {
    LAYOUT_CORNERS, /* big prompts in the top corners, drawn over the field */
    LAYOUT_WINGS,   /* prompts ride either side of whatever you steer */
    LAYOUT_TABS,    /* Pilot: a lit map of the pad at the right edge */
    LAYOUT_COUNT,
};

const char *game_layout_name(uint8_t layout);

/* ============================================================ framebuffer */

struct game_fb {
    uint8_t bits[GAME_BYTES];
};

/* v: 0 = clear, 1 = set, 2 = XOR. Same convention as the status screen. */
void fb_clear(struct game_fb *f);
void fb_px(struct game_fb *f, int x, int y, int v);
int fb_get(const struct game_fb *f, int x, int y);
void fb_rect(struct game_fb *f, int x, int y, int w, int h, int v);
void fb_frame(struct game_fb *f, int x, int y, int w, int h, int v);
void fb_hline(struct game_fb *f, int x, int y, int w, int v);
void fb_vline(struct game_fb *f, int x, int y, int h, int v);

/* Filled and outline circles. v 0 or 1 only: the outline repeats a few
   pixels, which XOR would cancel. */
void fb_disc(struct game_fb *f, int cx, int cy, int r, int v);
void fb_circle(struct game_fb *f, int cx, int cy, int r, int v);

/* Rows are MSB-first, one byte per row for widths up to 8. */
void fb_blit(struct game_fb *f, const uint8_t *rows, int w, int h, int x, int y, int v);

#define GAME_FONT_W 5
#define GAME_FONT_H 7
#define GAME_FONT_FIRST 32
#define GAME_FONT_COUNT 95

extern const uint8_t game_font5x7[GAME_FONT_COUNT][GAME_FONT_H];

int fb_text(struct game_fb *f, int x, int y, const char *s, int scale, int v);
int fb_text_w(const char *s, int scale);

/* Text that stays legible over a busy field: a one-pixel black outline is
   cleared around every stroke first. */
int fb_text_halo(struct game_fb *f, int x, int y, const char *s, int scale);

/* A 3x5 font for digits only, for the status strip. Advance 4 px. */
int fb_digits(struct game_fb *f, int x, int y, const char *s);
int fb_digits_w(const char *s);

/* =================================================================== input */

enum {
    GAME_LEFT = 0,
    GAME_RIGHT = 1,
};

/* Modifier bits, matching the status screen's normalised set. */
enum {
    GAME_MOD_CTRL = 1 << 0,
    GAME_MOD_ALT = 1 << 1,
    GAME_MOD_SHIFT = 1 << 2,
    GAME_MOD_GUI = 1 << 3,
};

/* Keys that aren't characters but that the menu understands. */
enum {
    GAME_KEY_NONE,
    GAME_KEY_UP,
    GAME_KEY_DOWN,
    GAME_KEY_LEFT,
    GAME_KEY_RIGHT,
    GAME_KEY_ENTER,
    GAME_KEY_SPACE,
    GAME_KEY_ESC,
};

struct game_input {
    uint32_t at;   /* ms */
    uint8_t half;  /* which half of the keyboard it came from */
    char ch;       /* uppercase letter, digit or symbol; 0 for any other key */
    uint8_t mods;  /* modifiers held when it landed, less a Shift that made a symbol */
    uint16_t code; /* GAME_KEY_*, for a key that isn't a character */
};

/* Which hand a character lives on in the Totem's Colemak-DH base layer.
   Returns GAME_LEFT, GAME_RIGHT, or -1 if it isn't a base-layer character. */
int game_char_half(char c);

/* =================================================================== modes */

/* What the prompts are made of. The typing games all offer the first seven;
   Pilot offers the two number-pad ones. */
enum game_mode {
    MODE_ONE_HAND,   /* levels: letters, then pairs, then triples, each typed by one hand */
    MODE_LEAD_HAND,  /* the same levels, but only the first letter is the hand's own */
    MODE_BIGRAMS,    /* the commonest letter pairs */
    MODE_TRIGRAMS,   /* the commonest letter triples */
    MODE_WORDS,      /* the commonest words */
    MODE_CHORDS,     /* a letter plus a home-row modifier */
    MODE_COMBOS,     /* the symbols the base layer's combos type */
    MODE_PAD_SHOWN,  /* Pilot: the numbers are drawn around the ship */
    MODE_PAD_CALLED, /* Pilot: the numbers are only called out */
    MODE_LETTERS,    /* single letters: the first level of both progressions */
    MODE_COUNT,
};

const char *game_mode_name(uint8_t mode);

/* The two progressions are the modes with levels. */
static inline bool game_mode_has_levels(uint8_t mode) {
    return mode == MODE_ONE_HAND || mode == MODE_LEAD_HAND;
}

extern const uint8_t game_typing_modes[];
#define GAME_TYPING_MODE_COUNT 7

/* The progressions' levels: letters, pairs, triples. */
#define GAME_LEVELS 3

/* ================================================================= prompts */

/* A prompt is something to type. The two-sided games use the left and right
   slots, which the engine fills from the mode; a game can also offer a bonus
   prompt, or (Pilot) fill every slot itself. */
#define GAME_SLOTS 4

enum {
    SLOT_LEFT = 0,
    SLOT_RIGHT = 1,
    SLOT_BONUS = 2,
};

enum {
    PROMPT_ON = 1 << 0,
    PROMPT_INVERT = 1 << 1, /* drawn white-on-black: Pilot's warp moves */
    PROMPT_NEW = 1 << 2,    /* a letter that has just joined the pool: underlined */
};

struct game_prompt {
    char text[10];  /* the characters to type, uppercase */
    char label[12]; /* what gets drawn: the text, after a modifier glyph for a chord */
    uint8_t len;
    uint8_t got;    /* how many of them have been typed so far */
    uint8_t mods;   /* modifiers the keystroke must carry; 0 except for chords */
    uint8_t hold;   /* completions left before the engine changes it */
    uint8_t flags;
    uint32_t born;  /* when it last changed to something new, ms */
};

/* ================================================================== engine */

#define GAME_SCENE_BYTES 320

struct game;

struct game_def {
    const char *name;
    const uint8_t *modes;
    uint8_t mode_count;
    const uint8_t *layouts; /* where its prompts can go; the first is the default */
    uint8_t layout_count;
    /* The engine fills the left and right prompts from the mode, and a
       completed one moves you that way. Pilot sets its own. */
    bool sides;
    void (*start)(struct game *g);
    void (*done)(struct game *g, int slot); /* a prompt was typed in full */
    void (*miss)(struct game *g);           /* a key that started or continued nothing */
    void (*tick)(struct game *g, uint32_t dt);
    void (*draw)(struct game *g, struct game_fb *f);
    /* Which slot a perfect player would type next, or -1 to wait. Optional;
       the simulator's autoplay uses it to measure pacing, and it is there for
       an attract mode on the dongle later. */
    int (*hint)(struct game *g);
};

struct game {
    const struct game_def *def;
    uint32_t now, started, last_act;
    uint32_t ended; /* when the run ended, once over */
    uint32_t score;
    uint32_t best; /* the best score in this mode, kept across restarts */
    uint16_t streak, best_streak;
    uint16_t hits, misses;
    uint8_t mode;

    /* The progressions' level (0 letters, 1 pairs, 2 triples) and prompts
       completed on it. Every other mode stays on level 0, so level_hits is
       just hits. */
    uint8_t level;
    uint16_t level_hits;
    uint32_t banner_at; /* when the last level-up banner went up; 0 for none */
    /* Which modifiers chord prompts may use, as GAME_MOD_* bits. 0 means all
       four; the Mac harnesses narrow it to the ones they can deliver. */
    uint8_t mod_pool;
    bool over;

    /* The pace: how long the game reckons you need per prompt, in ms. It
       starts generous, shrinks a little with every prompt you complete and
       relaxes a little when you lose a life. The games set their speed from
       it, which is what makes "faster with every key" true in every game. */
    uint16_t budget;

    /* Auto-exit. Playing keeps you in; going quiet gets you asked; silence
       after that drops you back to the normal screen on its own. */
    bool asking;
    uint32_t asked_at;
    bool want_exit;

    struct game_prompt prompt[GAME_SLOTS];
    int8_t cur;      /* the slot being typed, or -1 */
    uint16_t react;  /* ms the last key took: from your key before, or from
                        its prompt appearing if that was later. For a recorder. */
    uint8_t intro[2]; /* letters each hand has unlocked so far */

    uint32_t seed;
    uint8_t scene[GAME_SCENE_BYTES];

    uint8_t layout;
    uint8_t play_h; /* rows the game may draw in, from the top */

    /* For the status strip: lives left, or for a game with a clock instead,
       how much of it is left (0-1000; -1 for none). */
    uint8_t lives;
    int16_t meter;

    /* What you steer, so WINGS can put the prompts either side of it: its
       centre, how far either side of that it reaches, and which way a prompt
       goes when there's no room beside it (-1 above, 1 below). The game's
       draw sets it; hw 0 means there's nothing to ride. */
    struct {
        int16_t x, y;
        uint8_t hw;
        int8_t spill;
    } actor;
};

#define GAME_IDLE_ASK_MS 60000
#define GAME_ASK_GRACE_MS 10000

/* What a keystroke did, for a recorder. */
enum {
    GAME_KEY_IGNORED, /* not a move: a question answered, a key between runs */
    GAME_KEY_MISS,    /* started or continued nothing */
    GAME_KEY_HIT,     /* the next character of a prompt */
    GAME_KEY_DONE,    /* the last character of a prompt */
};

/* Starts a run in the game's first layout; set g->layout after to change it.
   level is where a progression starts, from 0; other modes ignore it. */
void game_start(struct game *g, const struct game_def *def, uint8_t mode, uint8_t level,
                uint8_t mod_pool, uint32_t now, uint32_t seed);
int game_key(struct game *g, const struct game_input *in);
void game_tick(struct game *g, uint32_t now);
void game_draw(struct game *g, struct game_fb *f);

static inline bool game_wants_exit(const struct game *g) { return g->want_exit; }

uint32_t game_rand(struct game *g, uint32_t n);

/* For the games. */
void game_set_prompt(struct game *g, int slot, const char *text, uint8_t flags);
void game_clear_prompt(struct game *g, int slot);
bool game_offer_bonus(struct game *g); /* fills SLOT_BONUS from the next mode up */
void game_setback(struct game *g);     /* a life lost: ease the pace off a little */
int game_prompt_w(const struct game_prompt *p);
int game_draw_prompt(struct game_fb *f, const struct game_prompt *p, int x, int y);

/* The games themselves, and a registry so a picker can offer them. */
extern const struct game_def game_catch;
extern const struct game_def game_racer;
extern const struct game_def game_balance;
extern const struct game_def game_pilot;
extern const struct game_def *const game_list[];
extern const int game_count;

/* ==================================================================== menu */

/* What the dongle shows in game mode: a menu to pick a game, its mode and
   where its prompts go, and the game itself once you play. Esc in a game goes
   back to the menu; Esc in the menu, or a minute and more of nothing, leaves
   game mode. Both harnesses run this too, so the browser plays exactly like
   the dongle. */
#define GAME_MAX 4
#define GAME_MAX_MODES 8

struct game_menu {
    struct game game;
    uint8_t which;               /* the game picked, an index into game_list */
    uint8_t mode[GAME_MAX];      /* each game's mode, an index into its own list */
    uint8_t layout[GAME_MAX];    /* each game's layout, likewise */
    uint8_t level[GAME_MAX];     /* the level each game's progressions start at */
    uint32_t best[GAME_MAX][GAME_MAX_MODES];
    uint8_t row;                 /* the menu row picked */
    bool playing;
    bool want_exit;
    uint8_t mod_pool;
    uint32_t now, last_act, seed;
};

/* Back to the menu, as game mode is switched on. Remembers what was picked
   and the best scores from last time. */
void menu_open(struct game_menu *m, uint8_t mod_pool, uint32_t now, uint32_t seed);
int menu_key(struct game_menu *m, const struct game_input *in); /* GAME_KEY_* result */
void menu_tick(struct game_menu *m, uint32_t now);
void menu_draw(struct game_menu *m, struct game_fb *f);

static inline bool menu_wants_exit(const struct game_menu *m) { return m->want_exit; }

#endif /* TOTEM_GAME_H */
