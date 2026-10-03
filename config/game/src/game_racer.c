/*
 * Racer — a ship in a rock field. It replaced Drift, which had nothing to
 * look at but two walls.
 *
 * Rocks fall in rows; each completed prompt glides the ship one step left or
 * right, and a wrong key costs nothing but the streak. Three lives. Every
 * row you pass lifts the ship a little further up the screen, which leaves
 * less room to see what's coming — that is how it gets harder, alongside the
 * engine's pace.
 *
 * Two things to go for. A star, flown into, gives back a life. A portal ring
 * carries its own prompt, one step up from what you're practising (a pair
 * when you're on letters); type it while the ring is on screen and the ship
 * warps back to the bottom, with all the room that buys.
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>
#include <string.h>

#include "totem_game.h"

#define STEP_MS 16
#define SUB 64
/* Where the ship starts, and where a portal puts it back; and the highest it
   climbs. Both from the bottom of the field, whatever the layout leaves. */
#define SHIP_LOW(g) ((g)->play_h - 9)
#define SHIP_HIGH(g) ((g)->play_h - 26)
#define CLIMB_ROWS 3 /* rows passed per pixel of climb */
#define GLIDE 12     /* px per completed prompt */
#define GLIDE_SPEED (SUB * 3 / 2)
#define X_MIN 4
#define X_MAX (GAME_W - 5)
#define LIVES 3
#define INV_MS 1000
#define WARP_INV_MS 600
#define MAX_OBJ 10
#define SKY 10

/* The geometry, in prompts' worth of the engine's pace: a rock takes three of
   them to fall from the top to the ship's starting row, and rows come 2.2
   apart. Up at SHIP_HIGH the same fall leaves about two. */
#define FALL_BUDGETS 3
#define ROW_GAP_TENTHS 22
#define FALL_PX(g) (SHIP_LOW(g) + 8)

#define ROCK_GAP 34 /* closest two rocks in a row may sit, centre to centre */

enum { OBJ_NONE, OBJ_ROCK, OBJ_STAR, OBJ_PORTAL };

struct obj {
    int16_t y; /* sub-pixels */
    uint8_t x;
    uint8_t r;
    uint8_t kind;
    uint8_t lead; /* the rock that counts the row as passed */
};

struct racer {
    struct obj o[MAX_OBJ];
    uint8_t sky[SKY][2];
    int16_t x;    /* ship, sub-pixels */
    uint8_t tx;   /* where it's gliding to, px */
    uint8_t y;    /* ship's top row, px */
    uint8_t lives;
    uint8_t flash;
    uint8_t warp_fx;
    uint8_t sparkle;
    uint16_t inv; /* ms of invulnerability left */
    uint16_t acc;
    int32_t next_row; /* ms until the next row */
    int32_t sky_acc;
    uint16_t rows;  /* rows passed */
    uint16_t climb; /* rows passed since the last warp */
    uint16_t since_star, since_portal;
};

_Static_assert(sizeof(struct racer) <= GAME_SCENE_BYTES, "racer state does not fit g->scene");

static struct racer *R(struct game *g) { return (struct racer *)g->scene; }

static int iabs(int v) { return v < 0 ? -v : v; }

static int clampx(int x) { return x < X_MIN ? X_MIN : x > X_MAX ? X_MAX : x; }

/* Sub-pixels a rock falls per step at the current pace. */
static int32_t fall_speed(const struct game *g) {
    return (int32_t)FALL_PX(g) * SUB * STEP_MS / (FALL_BUDGETS * g->budget);
}

static struct obj *add(struct racer *r, int kind, int x, int rad) {
    for (int i = 0; i < MAX_OBJ; i++) {
        struct obj *o = &r->o[i];

        if (o->kind == OBJ_NONE) {
            memset(o, 0, sizeof(*o));
            o->kind = (uint8_t)kind;
            o->x = (uint8_t)x;
            o->r = (uint8_t)rad;
            o->y = (int16_t)(-(rad + 1) * SUB);
            return o;
        }
    }
    return NULL;
}

static bool clear_of(const int *xs, int n, int x, int gap) {
    for (int i = 0; i < n; i++) {
        if (iabs(xs[i] - x) < gap) {
            return false;
        }
    }
    return true;
}

static bool portal_up(const struct racer *r) {
    for (int i = 0; i < MAX_OBJ; i++) {
        if (r->o[i].kind == OBJ_PORTAL) {
            return true;
        }
    }
    return false;
}

static void spawn_row(struct game *g) {
    struct racer *r = R(g);
    int xs[3];
    int n = 0;
    int extra = 0;

    /* One rock is always aimed near where the ship is heading, so every row
       asks something of you. More rocks join it the further you get. */
    {
        int chance = 20 + r->rows;

        if (chance > 65) {
            chance = 65;
        }
        if ((int)game_rand(g, 100) < chance) {
            extra = r->rows > 40 && game_rand(g, 3) == 0 ? 2 : 1;
        }
    }
    xs[n++] = clampx(r->tx + (int)game_rand(g, 13) - 6);
    for (int k = 0; k < extra; k++) {
        for (int tries = 0; tries < 12; tries++) {
            int x = 6 + (int)game_rand(g, GAME_W - 12);

            if (clear_of(xs, n, x, ROCK_GAP)) {
                xs[n++] = x;
                break;
            }
        }
    }
    for (int i = 0; i < n; i++) {
        struct obj *o = add(r, OBJ_ROCK, xs[i], 3 + (int)game_rand(g, 3));

        if (o && i == 0) {
            o->lead = 1;
        }
    }

    /* Now and then a star, somewhere the rocks aren't. */
    if (++r->since_star >= 9 && game_rand(g, 3) == 0) {
        for (int tries = 0; tries < 12; tries++) {
            int x = 8 + (int)game_rand(g, GAME_W - 16);

            if (clear_of(xs, n, x, 16)) {
                add(r, OBJ_STAR, x, 2);
                r->since_star = 0;
                break;
            }
        }
    }

    /* A portal only once the ship has climbed enough for it to be worth it. */
    if (++r->since_portal >= 8 && r->y <= SHIP_LOW(g) - 6 && !portal_up(r) &&
        game_rand(g, 2) == 0) {
        for (int tries = 0; tries < 12; tries++) {
            int x = 12 + (int)game_rand(g, GAME_W - 24);

            if (clear_of(xs, n, x, 20) && game_offer_bonus(g)) {
                add(r, OBJ_PORTAL, x, 5);
                r->since_portal = 0;
                break;
            }
        }
    }
}

static void racer_start(struct game *g) {
    struct racer *r = R(g);

    memset(r, 0, sizeof(*r));
    r->tx = GAME_W / 2;
    r->x = (int16_t)(r->tx * SUB);
    r->y = (uint8_t)SHIP_LOW(g);
    r->lives = LIVES;
    g->lives = LIVES;
    r->next_row = g->budget; /* a moment to settle before the first row */
    for (int i = 0; i < SKY; i++) {
        r->sky[i][0] = (uint8_t)game_rand(g, GAME_W);
        r->sky[i][1] = (uint8_t)game_rand(g, g->play_h);
    }
}

static void racer_done(struct game *g, int slot) {
    struct racer *r = R(g);

    if (slot == SLOT_LEFT || slot == SLOT_RIGHT) {
        r->tx = (uint8_t)clampx(r->tx + (slot == SLOT_LEFT ? -GLIDE : GLIDE));
        return;
    }
    if (slot == SLOT_BONUS) {
        for (int i = 0; i < MAX_OBJ; i++) {
            if (r->o[i].kind == OBJ_PORTAL) {
                r->o[i].kind = OBJ_NONE;
            }
        }
        r->y = (uint8_t)SHIP_LOW(g);
        r->climb = 0;
        r->warp_fx = 14;
        if (r->inv < WARP_INV_MS) {
            r->inv = WARP_INV_MS;
        }
        g->score += 10;
    }
}

static void hit(struct game *g, struct obj *o) {
    struct racer *r = R(g);

    o->kind = OBJ_NONE;
    r->lives--;
    g->lives = r->lives;
    r->inv = INV_MS;
    r->flash = 8;
    g->streak = 0;
    game_setback(g);
    if (r->lives == 0) {
        g->over = true;
    }
}

static void step(struct game *g) {
    struct racer *r = R(g);
    int32_t v = fall_speed(g);
    int sx;
    int sy;

    /* Glide toward where the prompts have sent the ship. */
    {
        int16_t want = (int16_t)(r->tx * SUB);

        if (r->x < want) {
            r->x = (int16_t)(r->x + GLIDE_SPEED > want ? want : r->x + GLIDE_SPEED);
        } else if (r->x > want) {
            r->x = (int16_t)(r->x - GLIDE_SPEED < want ? want : r->x - GLIDE_SPEED);
        }
    }

    /* Climb, a pixel at a time, as rows go by. */
    {
        int want = SHIP_LOW(g) - r->climb / CLIMB_ROWS;

        if (want < SHIP_HIGH(g)) {
            want = SHIP_HIGH(g);
        }
        if (r->y > want) {
            r->y--;
        }
    }

    sx = r->x / SUB;
    sy = r->y + 2; /* the middle of the ship */

    for (int i = 0; i < MAX_OBJ; i++) {
        struct obj *o = &r->o[i];
        int oy;

        if (o->kind == OBJ_NONE) {
            continue;
        }
        o->y = (int16_t)(o->y + v);
        oy = o->y / SUB;

        if (o->lead && oy > sy + o->r + 3) {
            o->lead = 0;
            r->rows++;
            r->climb++;
            g->score++;
        }

        if (oy - o->r > g->play_h) {
            if (o->kind == OBJ_PORTAL) {
                game_clear_prompt(g, SLOT_BONUS);
            }
            o->kind = OBJ_NONE;
            continue;
        }

        switch (o->kind) {
        case OBJ_ROCK:
            if (!r->inv && iabs(sx - o->x) <= o->r + 2 && iabs(sy - oy) <= o->r + 2) {
                hit(g, o);
                if (g->over) {
                    return;
                }
            }
            break;
        case OBJ_STAR:
            if (iabs(sx - o->x) <= 5 && iabs(sy - oy) <= 5) {
                o->kind = OBJ_NONE;
                r->sparkle = 12;
                if (r->lives < LIVES) {
                    r->lives++;
                    g->lives = r->lives;
                } else {
                    g->score += 10;
                }
            }
            break;
        default:
            break;
        }
    }

    r->next_row -= STEP_MS;
    if (r->next_row <= 0) {
        spawn_row(g);
        r->next_row += (int32_t)g->budget * ROW_GAP_TENTHS / 10;
    }

    /* The background drifts at a third of the rocks' speed, which is enough to
       read as motion without competing with them. */
    r->sky_acc += v;
    while (r->sky_acc >= 3 * SUB) {
        r->sky_acc -= 3 * SUB;
        for (int i = 0; i < SKY; i++) {
            if (++r->sky[i][1] >= g->play_h) {
                r->sky[i][1] = 0;
                r->sky[i][0] = (uint8_t)game_rand(g, GAME_W);
            }
        }
    }

    if (r->inv) {
        r->inv = (uint16_t)(r->inv > STEP_MS ? r->inv - STEP_MS : 0);
    }
    if (r->flash) {
        r->flash--;
    }
    if (r->warp_fx) {
        r->warp_fx--;
    }
    if (r->sparkle) {
        r->sparkle--;
    }
}

static void racer_tick(struct game *g, uint32_t dt) {
    struct racer *r = R(g);

    if (dt > 200) {
        dt = 200; /* don't fast-forward through a stall */
    }
    r->acc = (uint16_t)(r->acc + dt);
    while (r->acc >= STEP_MS && !g->over) {
        r->acc -= STEP_MS;
        step(g);
    }
}

static void draw_ship(struct game_fb *f, int x, int y) {
    fb_px(f, x, y, 1);
    fb_hline(f, x - 1, y + 1, 3, 1);
    fb_hline(f, x - 1, y + 2, 3, 1);
    fb_hline(f, x - 2, y + 3, 5, 1);
    fb_hline(f, x - 2, y + 4, 2, 1);
    fb_hline(f, x + 1, y + 4, 2, 1);
}

static void racer_draw(struct game *g, struct game_fb *f) {
    struct racer *r = R(g);
    int sx = r->x / SUB;

    for (int i = 0; i < SKY; i++) {
        fb_px(f, r->sky[i][0], r->sky[i][1], 1);
    }

    for (int i = 0; i < MAX_OBJ; i++) {
        const struct obj *o = &r->o[i];
        int oy = o->y / SUB;

        switch (o->kind) {
        case OBJ_ROCK:
            fb_disc(f, o->x, oy, o->r, 1);
            /* A crater or two, so it reads as a rock rather than a ball. */
            fb_px(f, o->x - 1, oy - 1, 0);
            if (o->r >= 4) {
                fb_px(f, o->x + 2, oy + 1, 0);
            }
            break;
        case OBJ_STAR:
            /* A twinkle: plus and cross, alternating. */
            fb_px(f, o->x, oy, 1);
            if ((g->now / 150) & 1) {
                fb_hline(f, o->x - 2, oy, 5, 1);
                fb_vline(f, o->x, oy - 2, 5, 1);
            } else {
                for (int d = 1; d <= 2; d++) {
                    fb_px(f, o->x - d, oy - d, 1);
                    fb_px(f, o->x + d, oy - d, 1);
                    fb_px(f, o->x - d, oy + d, 1);
                    fb_px(f, o->x + d, oy + d, 1);
                }
            }
            break;
        case OBJ_PORTAL: {
            const struct game_prompt *p = &g->prompt[SLOT_BONUS];
            int w = game_prompt_w(p);
            int lx = o->x < GAME_W / 2 ? o->x + o->r + 4 : o->x - o->r - 4 - w;

            fb_circle(f, o->x, oy, o->r, 1);
            fb_circle(f, o->x, oy, ((g->now / 120) % 3) + 1, 1);
            if (p->flags & PROMPT_ON) {
                fb_rect(f, lx - 1, oy - 4, w + 2, GAME_FONT_H + 2, 0);
                game_draw_prompt(f, p, lx, oy - 3);
            }
            break;
        }
        default:
            break;
        }
    }

    /* Blink while invulnerable, so you can see the grace period running out. */
    if (!r->inv || (g->now / 100) & 1) {
        draw_ship(f, sx, r->y);
    }
    if (r->warp_fx) {
        fb_circle(f, sx, r->y + 2, 15 - r->warp_fx, 1);
    }
    if (r->sparkle) {
        fb_circle(f, sx, r->y + 2, 12 - r->sparkle + 3, 1);
    }

    g->actor.x = (int16_t)sx;
    g->actor.y = (int16_t)(r->y + 2);
    g->actor.hw = 3;
    g->actor.spill = -1;

    if (r->flash) {
        fb_frame(f, 0, 0, GAME_W, g->play_h, 2);
    }
}

/* Would a ship at x meet a rock soon? "Soon" is the next 26 px of fall,
   roughly a prompt and a half at the bottom of the screen. */
static bool danger(const struct racer *r, int x) {
    int sy = r->y + 2;

    for (int i = 0; i < MAX_OBJ; i++) {
        const struct obj *o = &r->o[i];
        int oy = o->y / SUB;

        if (o->kind != OBJ_ROCK || oy > sy + o->r + 2 || oy < sy - 26) {
            continue;
        }
        if (iabs(x - o->x) <= o->r + 3) {
            return true;
        }
    }
    return false;
}

static int racer_hint(struct game *g) {
    struct racer *r = R(g);
    int x = r->tx;

    if ((g->prompt[SLOT_BONUS].flags & PROMPT_ON) && r->y < SHIP_LOW(g) - 4) {
        return SLOT_BONUS;
    }
    if (!danger(r, x)) {
        return -1;
    }
    {
        bool lok = x > X_MIN && !danger(r, clampx(x - GLIDE));
        bool rok = x < X_MAX && !danger(r, clampx(x + GLIDE));

        if (lok && rok) {
            return x < GAME_W / 2 ? SLOT_RIGHT : SLOT_LEFT;
        }
        if (lok || rok) {
            return lok ? SLOT_LEFT : SLOT_RIGHT;
        }
    }
    /* Two steps needed: head for the open side. */
    return x < GAME_W / 2 ? SLOT_RIGHT : SLOT_LEFT;
}

/* Wings: the prompts ride with the ship, which is where your eyes are while
   you steer, and a long word has the width of the screen to spread into. */
static const uint8_t RACER_LAYOUTS[] = {LAYOUT_WINGS};

const struct game_def game_racer = {
    .name = "RACER",
    .modes = game_typing_modes,
    .mode_count = GAME_TYPING_MODE_COUNT,
    .layouts = RACER_LAYOUTS,
    .layout_count = sizeof(RACER_LAYOUTS),
    .sides = true,
    .start = racer_start,
    .done = racer_done,
    .tick = racer_tick,
    .draw = racer_draw,
    .hint = racer_hint,
};
