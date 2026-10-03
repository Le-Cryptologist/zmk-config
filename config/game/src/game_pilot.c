/*
 * Pilot — number-pad practice. You are the dot in the middle; asteroids come
 * at you from every side.
 *
 * You don't steer freely. The game calls out two or three numbers, each one a
 * direction on the Totem's number pad (1 2 3 on top, 4 5 6 in the middle,
 * 7 8 9 below, so 2 is up and 9 is down-right), and you can only move by
 * typing one of them. At least one is always safe. So you can't use the pad
 * as arrow keys; you have to read the numbers, find them, and pick.
 *
 * Some options are warps, drawn white-on-black: instead of one step, they
 * fling you all the way to the edge or the corner that way. Sometimes that's
 * the escape, sometimes it's a trap, so watch for them.
 *
 * Two modes: SHOWN draws each number beside the ship in the direction it
 * goes, CALLED only lists them under the screen, so the direction has to come
 * from knowing the pad.
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>
#include <string.h>

#include "totem_game.h"

#define STEP_MS 16
#define SUB 256 /* fine enough that a slow asteroid still flies where it was aimed */
#define MOVE 10 /* px per ordinary move */
#define X_MIN 4
#define X_MAX (GAME_W - 5)
#define Y_MIN 4
#define Y_MAX (GAME_PLAY_H - 5)
#define GLIDE (SUB * 2)
#define WARP_GLIDE (SUB * 8)
#define LIVES 3
#define INV_MS 1000
#define MAX_ROCKS 8
#define HIT 3        /* centre to centre, px, that counts as a hit */
#define SAFE 7       /* clearance an option needs to count as safe */
#define WARP_ODDS 6  /* about one option in six is a warp */
#define LABEL_OFF 9  /* how far from the ship SHOWN mode draws a number */

/* Asteroids are aimed at the ship and arrive in this many prompts' worth of
   the engine's pace, whichever edge they come from. A new one every 2.2 of
   them at first, down to 1.4. */
#define ARRIVE_TENTHS 28
#define GAP_START_TENTHS 22
#define GAP_MIN_TENTHS 14

struct rock {
    int32_t x, y;   /* sub-pixels */
    int16_t vx, vy; /* sub-pixels per step */
    uint8_t on;
    uint8_t seen;   /* has been on screen, so leaving it counts as passed */
};

struct pilot {
    struct rock a[MAX_ROCKS];
    int32_t x, y;   /* ship, sub-pixels */
    uint8_t tx, ty; /* where it's heading, px */
    uint8_t warping;
    uint8_t lives;
    uint8_t flash;
    uint16_t inv;
    uint16_t acc;
    uint16_t recheck;
    int32_t next_rock;
    uint16_t passed;
};

_Static_assert(sizeof(struct pilot) <= GAME_SCENE_BYTES, "pilot state does not fit g->scene");

static struct pilot *P(struct game *g) { return (struct pilot *)g->scene; }

static int iabs(int v) { return v < 0 ? -v : v; }

/* The Totem's number pad is laid out like a phone: 1 2 3 on the top row. */
static void dir_of(int digit, int *dx, int *dy) {
    *dx = (digit - 1) % 3 - 1;
    *dy = (digit - 1) / 3 - 1;
}

/* Where an option would put the ship, or false if it isn't a real move: an
   ordinary move that would leave the field, or a warp that wouldn't go
   further than an ordinary move would. */
static bool dest(const struct pilot *p, int digit, bool warp, int *ox, int *oy) {
    int dx;
    int dy;
    int x;
    int y;

    dir_of(digit, &dx, &dy);
    if (warp) {
        x = dx < 0 ? X_MIN : dx > 0 ? X_MAX : p->tx;
        y = dy < 0 ? Y_MIN : dy > 0 ? Y_MAX : p->ty;
        if ((dx && iabs(x - p->tx) <= MOVE) || (dy && iabs(y - p->ty) <= MOVE)) {
            return false;
        }
    } else {
        x = p->tx + dx * MOVE;
        y = p->ty + dy * MOVE;
        if (x < X_MIN || x > X_MAX || y < Y_MIN || y > Y_MAX) {
            return false;
        }
    }
    *ox = x;
    *oy = y;
    return true;
}

static void glide(int32_t *at, int want, int speed) {
    int32_t w = want * SUB;

    if (*at < w) {
        *at = *at + speed > w ? w : *at + speed;
    } else if (*at > w) {
        *at = *at - speed < w ? w : *at - speed;
    }
}

/* If the ship set off for (x, y) now, the closest any asteroid would come to
   it over the next two prompts' worth of time, as the larger of the x and y
   gaps. It follows the ship along the way, since a step can cross an
   asteroid's path, except on a warp: that's a jump, and nothing can touch the
   ship until it lands. */
static int clearance(const struct game *g, const struct pilot *p, int x, int y, bool warp) {
    int steps = 2 * g->budget / STEP_MS;
    int speed = warp ? WARP_GLIDE : GLIDE;
    int32_t sx = p->x;
    int32_t sy = p->y;
    int best = 99;

    for (int k = 1; k <= steps; k++) {
        bool moving = sx != x * SUB || sy != y * SUB;

        glide(&sx, x, speed);
        glide(&sy, y, speed);
        if ((warp && moving) || (!moving && k % 3)) {
            continue;
        }
        for (int i = 0; i < MAX_ROCKS; i++) {
            const struct rock *a = &p->a[i];
            int dx;
            int dy;

            if (!a->on) {
                continue;
            }
            dx = iabs((int)((a->x + a->vx * k) / SUB) - (int)(sx / SUB));
            dy = iabs((int)((a->y + a->vy * k) / SUB) - (int)(sy / SUB));
            if ((dx > dy ? dx : dy) < best) {
                best = dx > dy ? dx : dy;
            }
        }
    }
    return best;
}

struct option {
    uint8_t digit;
    uint8_t warp;
};

static int option_clearance(struct game *g, const struct option *o) {
    struct pilot *p = P(g);
    int x;
    int y;

    if (!dest(p, o->digit, o->warp, &x, &y)) {
        return -1;
    }
    return clearance(g, p, x, y, o->warp);
}

/* Call out a fresh set of options: two at first, three once you're in the
   swing of it, never 5, never off the field, and at least one safe. */
static void roll(struct game *g) {
    struct pilot *p = P(g);
    uint8_t digits[8] = {1, 2, 3, 4, 6, 7, 8, 9};
    struct option opt[3];
    int want = p->passed < 6 ? 2 : 3;
    int n = 0;
    bool any_safe = false;

    for (int i = 7; i > 0; i--) {
        int j = (int)game_rand(g, (uint32_t)(i + 1));
        uint8_t t = digits[i];

        digits[i] = digits[j];
        digits[j] = t;
    }
    for (int i = 0; i < 8 && n < want; i++) {
        int x;
        int y;
        bool warp = game_rand(g, WARP_ODDS) == 0;

        if (!dest(p, digits[i], warp, &x, &y)) {
            warp = !warp;
            if (!dest(p, digits[i], warp, &x, &y)) {
                continue;
            }
        }
        opt[n].digit = digits[i];
        opt[n].warp = warp;
        n++;
    }

    for (int i = 0; i < n; i++) {
        any_safe |= option_clearance(g, &opt[i]) >= SAFE;
    }
    if (!any_safe && n) {
        /* Swap one out for the safest move there is. */
        struct option best = opt[0];
        int best_c = -1;

        for (int d = 1; d <= 9; d++) {
            for (int w = 0; w < 2 && d != 5; w++) {
                struct option o = {(uint8_t)d, (uint8_t)w};
                bool dup = false;
                int c;

                for (int i = 0; i < n; i++) {
                    dup |= opt[i].digit == d;
                }
                c = dup ? -1 : option_clearance(g, &o);
                if (c > best_c) {
                    best_c = c;
                    best = o;
                }
            }
        }
        if (best_c >= 0) {
            opt[game_rand(g, (uint32_t)n)] = best;
        }
    }

    /* Called out in number order, which is easier to scan. */
    for (int i = 1; i < n; i++) {
        for (int j = i; j > 0 && opt[j - 1].digit > opt[j].digit; j--) {
            struct option t = opt[j];

            opt[j] = opt[j - 1];
            opt[j - 1] = t;
        }
    }
    for (int s = 0; s < GAME_SLOTS; s++) {
        if (s < n) {
            char t[2] = {(char)('0' + opt[s].digit), 0};

            game_set_prompt(g, s, t, opt[s].warp ? PROMPT_INVERT : 0);
        } else {
            game_clear_prompt(g, s);
        }
    }
}

static bool options_safe(struct game *g) {
    for (int s = 0; s < GAME_SLOTS; s++) {
        const struct game_prompt *pr = &g->prompt[s];
        struct option o;

        if (!(pr->flags & PROMPT_ON)) {
            continue;
        }
        o.digit = (uint8_t)(pr->text[0] - '0');
        o.warp = (pr->flags & PROMPT_INVERT) ? 1 : 0;
        if (option_clearance(g, &o) >= SAFE) {
            return true;
        }
    }
    return false;
}

static void spawn(struct game *g) {
    struct pilot *p = P(g);
    struct rock *a = NULL;
    int sx;
    int sy;
    int ax;
    int ay;
    int32_t steps;

    for (int i = 0; i < MAX_ROCKS; i++) {
        if (!p->a[i].on) {
            a = &p->a[i];
            break;
        }
    }
    if (!a) {
        return;
    }

    switch (game_rand(g, 4)) {
    case 0:
        sx = (int)game_rand(g, GAME_W);
        sy = -3;
        break;
    case 1:
        sx = (int)game_rand(g, GAME_W);
        sy = GAME_PLAY_H + 2;
        break;
    case 2:
        sx = -3;
        sy = (int)game_rand(g, GAME_PLAY_H);
        break;
    default:
        sx = GAME_W + 2;
        sy = (int)game_rand(g, GAME_PLAY_H);
        break;
    }
    ax = p->tx + (int)game_rand(g, 9) - 4;
    ay = p->ty + (int)game_rand(g, 9) - 4;
    steps = (int32_t)g->budget * ARRIVE_TENTHS / 10 / STEP_MS;

    memset(a, 0, sizeof(*a));
    a->on = 1;
    a->x = sx * SUB;
    a->y = sy * SUB;
    a->vx = (int16_t)((ax - sx) * SUB / steps);
    a->vy = (int16_t)((ay - sy) * SUB / steps);
    if (!a->vx && !a->vy) {
        a->vy = 1;
    }
}

static void pilot_start(struct game *g) {
    struct pilot *p = P(g);

    memset(p, 0, sizeof(*p));
    p->tx = GAME_W / 2;
    p->ty = GAME_PLAY_H / 2;
    p->x = p->tx * SUB;
    p->y = p->ty * SUB;
    p->lives = LIVES;
    p->next_rock = g->budget; /* a moment to read the first options */
    roll(g);
}

static void pilot_done(struct game *g, int slot) {
    struct pilot *p = P(g);
    const struct game_prompt *pr = &g->prompt[slot];
    bool warp = (pr->flags & PROMPT_INVERT) != 0;
    int x;
    int y;

    if (dest(p, pr->text[0] - '0', warp, &x, &y)) {
        p->tx = (uint8_t)x;
        p->ty = (uint8_t)y;
        p->warping = warp;
    }
    roll(g);
}

static void step(struct game *g) {
    struct pilot *p = P(g);
    int speed = p->warping ? WARP_GLIDE : GLIDE;
    int sx;
    int sy;

    glide(&p->x, p->tx, speed);
    glide(&p->y, p->ty, speed);
    if (p->x == p->tx * SUB && p->y == p->ty * SUB) {
        p->warping = 0;
    }
    sx = (int)(p->x / SUB);
    sy = (int)(p->y / SUB);

    for (int i = 0; i < MAX_ROCKS; i++) {
        struct rock *a = &p->a[i];
        int ax;
        int ay;
        bool inside;

        if (!a->on) {
            continue;
        }
        a->x += a->vx;
        a->y += a->vy;
        ax = (int)(a->x / SUB);
        ay = (int)(a->y / SUB);
        inside = ax >= -3 && ax <= GAME_W + 2 && ay >= -3 && ay <= GAME_PLAY_H + 2;

        if (inside) {
            a->seen = 1;
        } else if (a->seen) {
            a->on = 0;
            p->passed++;
            g->score += 2;
            continue;
        }

        if (!p->inv && !p->warping && iabs(ax - sx) <= HIT && iabs(ay - sy) <= HIT) {
            a->on = 0;
            p->lives--;
            p->inv = INV_MS;
            p->flash = 8;
            g->streak = 0;
            game_setback(g);
            if (p->lives == 0) {
                g->over = true;
                return;
            }
            roll(g);
        }
    }

    p->next_rock -= STEP_MS;
    if (p->next_rock <= 0) {
        int gap = GAP_START_TENTHS - p->passed / 3;

        if (gap < GAP_MIN_TENTHS) {
            gap = GAP_MIN_TENTHS;
        }
        spawn(g);
        p->next_rock += (int32_t)g->budget * gap / 10;
        if (!options_safe(g)) {
            roll(g);
        }
    }

    /* Things move; a set of options that was fine can stop being fine. Check
       a few times a second and call out new ones only if none is safe, so
       the numbers don't change under your finger for no reason. */
    p->recheck = (uint16_t)(p->recheck + STEP_MS);
    if (p->recheck >= 250) {
        p->recheck = 0;
        if (!options_safe(g)) {
            roll(g);
        }
    }

    if (p->inv) {
        p->inv = (uint16_t)(p->inv > STEP_MS ? p->inv - STEP_MS : 0);
    }
    if (p->flash) {
        p->flash--;
    }
}

static void pilot_tick(struct game *g, uint32_t dt) {
    struct pilot *p = P(g);

    if (dt > 200) {
        dt = 200;
    }
    p->acc = (uint16_t)(p->acc + dt);
    while (p->acc >= STEP_MS && !g->over) {
        p->acc -= STEP_MS;
        step(g);
    }
}

static void pilot_draw(struct game *g, struct game_fb *f) {
    struct pilot *p = P(g);
    int sx = (int)(p->x / SUB);
    int sy = (int)(p->y / SUB);
    char buf[8];

    for (int i = 0; i < MAX_ROCKS; i++) {
        const struct rock *a = &p->a[i];

        if (a->on) {
            fb_disc(f, (int)(a->x / SUB), (int)(a->y / SUB), 2, 1);
        }
    }

    if (g->mode == MODE_PAD_SHOWN) {
        for (int s = 0; s < GAME_SLOTS; s++) {
            const struct game_prompt *pr = &g->prompt[s];
            int dx;
            int dy;
            int lx;
            int ly;

            if (!(pr->flags & PROMPT_ON)) {
                continue;
            }
            dir_of(pr->text[0] - '0', &dx, &dy);
            lx = sx + dx * LABEL_OFF - GAME_FONT_W / 2;
            ly = sy + dy * LABEL_OFF - GAME_FONT_H / 2;
            fb_rect(f, lx - 1, ly - 1, GAME_FONT_W + 2, GAME_FONT_H + 2, 0);
            game_draw_prompt(f, pr, lx, ly);
        }
    }

    /* The ship: a dot with four sparks, blinking while it can't be hit. */
    if (!p->inv || (g->now / 100) & 1) {
        fb_rect(f, sx - 1, sy - 1, 3, 3, 1);
        if (g->mode != MODE_PAD_SHOWN) {
            fb_px(f, sx - 3, sy, 1);
            fb_px(f, sx + 3, sy, 1);
            fb_px(f, sx, sy - 3, 1);
            fb_px(f, sx, sy + 3, 1);
        }
    }

    for (int i = 0; i < p->lives; i++) {
        fb_rect(f, GAME_W - 4 - i * 5, 2, 3, 3, 1);
    }
    snprintf(buf, sizeof(buf), "%u", p->passed);
    fb_text(f, 2, 2, buf, 1, 1);

    if (p->flash) {
        fb_frame(f, 0, 0, GAME_W, GAME_PLAY_H, 2);
    }
}

/* Stay put while the current spot is safe; otherwise take the option with the
   most room, preferring an ordinary move to a warp when they tie. */
static int pilot_hint(struct game *g) {
    struct pilot *p = P(g);
    int here = clearance(g, p, p->tx, p->ty, p->warping);
    int best = -1;
    int best_c = here;

    if (here >= SAFE + 2) {
        return -1;
    }
    for (int s = 0; s < GAME_SLOTS; s++) {
        const struct game_prompt *pr = &g->prompt[s];
        struct option o;
        int c;

        if (!(pr->flags & PROMPT_ON)) {
            continue;
        }
        o.digit = (uint8_t)(pr->text[0] - '0');
        o.warp = (pr->flags & PROMPT_INVERT) ? 1 : 0;
        c = option_clearance(g, &o) - (o.warp ? 1 : 0);
        if (c > best_c) {
            best_c = c;
            best = s;
        }
    }
    return best;
}

static const uint8_t PILOT_MODES[] = {MODE_PAD_SHOWN, MODE_PAD_CALLED};

const struct game_def game_pilot = {
    .name = "PILOT",
    .modes = PILOT_MODES,
    .mode_count = sizeof(PILOT_MODES),
    .sides = false,
    .start = pilot_start,
    .done = pilot_done,
    .tick = pilot_tick,
    .draw = pilot_draw,
    .hint = pilot_hint,
};
