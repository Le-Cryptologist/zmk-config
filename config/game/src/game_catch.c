/*
 * Catch — the simplest game, and the most predictable.
 *
 * Five lanes. Things fall, one at a time, and you have to be underneath when
 * they land. A completed prompt moves the basket exactly one lane, so there
 * is no momentum to manage: the whole game is "which lane, and how fast can
 * you get there". Three lives.
 *
 * The next thing always lands within two lanes, and takes three prompts' worth
 * of the engine's pace to fall: two to get there and one to spare. As the pace
 * tightens with every prompt you type, it falls faster.
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>
#include <string.h>

#include "totem_game.h"

#define LANES 5
#define LANE_W (GAME_W / LANES) /* 25 px, with 3 px spare on the right */
#define LANE_X0 ((GAME_W - LANE_W * LANES) / 2)
#define BASKET_ROW(g) ((g)->play_h - 7)
#define BASKET_W 15
#define STEP_MS 16
#define SUB 64
#define STUN_MS 350
#define LIVES 3
#define REACH 2        /* lanes away the next thing can land, at most */
#define FALL_BUDGETS 3 /* prompts' worth of time it takes to fall */

struct catch_state {
    int8_t lane;      /* where the basket is */
    int8_t obj_lane;  /* where the falling thing is */
    int32_t obj_y;    /* sub-pixels */
    uint16_t acc;
    uint16_t stun;    /* ms left of the wrong-key stun */
    uint16_t caught;
    uint8_t lives;
    uint8_t flash;    /* frames of "lost a life" */
    uint8_t pop;      /* frames of "caught it" */
};

_Static_assert(sizeof(struct catch_state) <= GAME_SCENE_BYTES, "catch state too big");

static struct catch_state *S(struct game *g) {
    return (struct catch_state *)g->scene;
}

static int lane_cx(int lane) {
    return LANE_X0 + lane * LANE_W + LANE_W / 2;
}

static void spawn(struct game *g) {
    struct catch_state *s = S(g);
    int lane;

    /* Never the lane you're already in: the point is to move. */
    do {
        int lo = s->lane - REACH < 0 ? 0 : s->lane - REACH;
        int hi = s->lane + REACH >= LANES ? LANES - 1 : s->lane + REACH;

        lane = lo + (int)game_rand(g, (uint32_t)(hi - lo + 1));
    } while (lane == s->lane);

    s->obj_lane = (int8_t)lane;
    s->obj_y = 0;
}

static void catch_start(struct game *g) {
    struct catch_state *s = S(g);

    memset(s, 0, sizeof(*s));
    s->lane = LANES / 2;
    s->lives = LIVES;
    g->lives = LIVES;
    spawn(g);
}

static void catch_done(struct game *g, int slot) {
    struct catch_state *s = S(g);

    if (s->stun || slot > SLOT_RIGHT) {
        return;
    }
    s->lane = (int8_t)(s->lane + (slot == SLOT_LEFT ? -1 : 1));
    if (s->lane < 0) {
        s->lane = 0;
    }
    if (s->lane >= LANES) {
        s->lane = LANES - 1;
    }
}

static void catch_miss(struct game *g) {
    S(g)->stun = STUN_MS;
}

static void catch_tick(struct game *g, uint32_t dt) {
    struct catch_state *s = S(g);

    if (dt > 200) {
        dt = 200;
    }
    if (s->stun) {
        s->stun = (uint16_t)(s->stun > dt ? s->stun - dt : 0);
    }
    if (s->flash) {
        s->flash--;
    }
    if (s->pop) {
        s->pop--;
    }

    s->acc = (uint16_t)(s->acc + dt);
    while (s->acc >= STEP_MS && !g->over) {
        s->acc -= STEP_MS;
        /* Recomputed every step from the pace, so each prompt you type speeds
           up even the thing already falling. */
        s->obj_y += (int32_t)(BASKET_ROW(g) - 2) * SUB * STEP_MS / (FALL_BUDGETS * g->budget);

        if (s->obj_y / SUB >= BASKET_ROW(g) - 2) {
            if (s->obj_lane == s->lane) {
                s->caught++;
                g->score += 5;
                s->pop = 6;
            } else {
                s->lives--;
                g->lives = s->lives;
                s->flash = 6;
                g->streak = 0;
                game_setback(g);
                if (s->lives == 0) {
                    g->over = true;
                    return;
                }
            }
            spawn(g);
        }
    }
}

static void catch_draw(struct game *g, struct game_fb *f) {
    struct catch_state *s = S(g);
    int bx = lane_cx(s->lane);
    int ox = lane_cx(s->obj_lane);
    int oy = (int)(s->obj_y / SUB);

    /* Lane markers: a dotted line between lanes so the target reads at a
       glance without walling the screen off. */
    for (int l = 1; l < LANES; l++) {
        int x = LANE_X0 + l * LANE_W;

        for (int y = 2; y < g->play_h; y += 4) {
            fb_px(f, x, y, 1);
        }
    }

    /* The falling thing: a diamond. */
    for (int i = -2; i <= 2; i++) {
        int w = 2 - (i < 0 ? -i : i);

        fb_hline(f, ox - w, oy + i, w * 2 + 1, 1);
    }

    /* The basket: a cup, drawn hollow when stunned so the penalty is visible
       and solid-bottomed otherwise. It jumps a pixel when it catches. */
    {
        int y = BASKET_ROW(g) - (s->pop ? 1 : 0);

        fb_vline(f, bx - BASKET_W / 2, y - 3, 4, 1);
        fb_vline(f, bx + BASKET_W / 2, y - 3, 4, 1);
        fb_hline(f, bx - BASKET_W / 2, y, BASKET_W, 1);
        if (!s->stun) {
            fb_hline(f, bx - BASKET_W / 2 + 1, y + 1, BASKET_W - 2, 1);
        }
    }

    g->actor.x = (int16_t)bx;
    g->actor.y = (int16_t)(BASKET_ROW(g) - 2);
    g->actor.hw = BASKET_W / 2 + 1;
    g->actor.spill = -1;

    if (s->flash) {
        fb_frame(f, 0, 0, GAME_W, g->play_h, 2);
    }
}

static int catch_hint(struct game *g) {
    struct catch_state *s = S(g);

    return s->obj_lane > s->lane ? SLOT_RIGHT : s->obj_lane < s->lane ? SLOT_LEFT : -1;
}

/* Corners by default: the basket sits on the bottom edge, and Wings would put
   the prompts down there with it, away from what's falling. */
static const uint8_t CATCH_LAYOUTS[] = {LAYOUT_CORNERS, LAYOUT_WINGS};

const struct game_def game_catch = {
    .name = "CATCH",
    .modes = game_typing_modes,
    .mode_count = GAME_TYPING_MODE_COUNT,
    .layouts = CATCH_LAYOUTS,
    .layout_count = sizeof(CATCH_LAYOUTS),
    .sides = true,
    .start = catch_start,
    .done = catch_done,
    .miss = catch_miss,
    .tick = catch_tick,
    .draw = catch_draw,
    .hint = catch_hint,
};
