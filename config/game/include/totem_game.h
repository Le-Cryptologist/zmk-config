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

/* The bottom band belongs to the engine: the two prompts and the score. Games
   get everything above it. */
#define GAME_HUD_H 11
#define GAME_PLAY_H (GAME_H - GAME_HUD_H)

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

struct game_input {
    uint32_t at;   /* ms */
    uint8_t half;  /* which half of the keyboard it came from */
    char ch;       /* uppercase letter or digit, or 0 for any other key */
    uint8_t mods;  /* modifiers held when it landed */
    uint16_t code; /* opaque id for non-character keys */
};

/* Which hand a character lives on in the Totem's Colemak-DH base layer.
   Returns GAME_LEFT, GAME_RIGHT, or -1 if it isn't a base-layer character. */
int game_char_half(char c);

/* =================================================================== modes */

/* What the prompts are made of. Each game offers a list of these; the typing
   games all offer the first five, Pilot offers the two number-pad ones. */
enum game_mode {
    MODE_LETTERS,    /* single letters, home row first, commonest most often */
    MODE_BIGRAMS,    /* the commonest letter pairs */
    MODE_TRIGRAMS,   /* the commonest letter triples */
    MODE_WORDS,      /* the commonest words */
    MODE_CHORDS,     /* a letter plus a home-row modifier */
    MODE_PAD_SHOWN,  /* Pilot: the numbers are drawn around the ship */
    MODE_PAD_CALLED, /* Pilot: the numbers are only called out below */
    MODE_COUNT,
};

const char *game_mode_name(uint8_t mode);

extern const uint8_t game_typing_modes[];
#define GAME_TYPING_MODE_COUNT 5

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
};

/* ================================================================== engine */

#define GAME_SCENE_BYTES 320

struct game;

struct game_def {
    const char *name;
    const uint8_t *modes;
    uint8_t mode_count;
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
    uint16_t streak, best_streak;
    uint16_t hits, misses;
    uint8_t mode;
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
    uint8_t intro[2]; /* letters each hand has unlocked so far */

    uint32_t seed;
    uint8_t scene[GAME_SCENE_BYTES];
};

#define GAME_IDLE_ASK_MS 60000
#define GAME_ASK_GRACE_MS 10000

void game_start(struct game *g, const struct game_def *def, uint8_t mode, uint8_t mod_pool,
                uint32_t now, uint32_t seed);
void game_key(struct game *g, const struct game_input *in);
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

#endif /* TOTEM_GAME_H */
