/*
 * Balance — the game with no way to die.
 *
 * A ball sits on a beam and the wind keeps trying to push it off. You push
 * back. Thirty seconds on the clock; every moment the ball spends in the
 * middle zone scores, and falling off costs you two seconds while it resets.
 * No scrolling, no lives: a fixed-length round that isolates one thing —
 * how quickly you can answer the prompt on the side the ball is drifting
 * away from.
 *
 * The wind's strength and how long a gust lasts both come from the engine's
 * pace, so it starts as a breeze one push per prompt can easily answer and
 * stiffens as you type faster. A wrong key does nothing to the ball.
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>
#include <string.h>

#include "totem_game.h"

#define ROUND_MS 30000
#define RESET_MS 2000
#define STEP_MS 16
#define SUB 1024 /* fine, because a slow wind is a very small number per step */
#define BEAM_Y(g) ((g)->play_h - 14)
#define BEAM_X0 8
#define BEAM_W (GAME_W - 2 * BEAM_X0)
#define ZONE_HW 12 /* half-width of the scoring zone, px */
#define BALL_R 3
/* Velocity keeps 15/16 of itself each step, so a push carries the ball 15
   times its size: 18 px. */
#define IMPULSE (SUB * 6 / 5)
/* The same drag settles the ball at 15 times the wind per step. WIND_K over
   the pace gives a strongest wind of about 11 px / pace — 7 px/s at the
   start, 22 px/s at the fastest — which is a bit over half what one push a
   prompt can answer. Half the gusts are weaker than that. */
#define WIND_K 12000

struct balance {
    int32_t x;       /* ball, sub-pixels */
    int32_t vx;      /* sub-pixels per step */
    int32_t wind;    /* sub-pixels per step, applied every step */
    uint16_t acc;
    uint16_t reset;  /* ms left of the off-the-edge reset */
    uint16_t gust;   /* steps until the wind changes */
    uint32_t elapsed;
    uint16_t in_zone_ms;
    uint8_t falls;
};

_Static_assert(sizeof(struct balance) <= GAME_SCENE_BYTES, "balance state too big");

static struct balance *B(struct game *g) {
    return (struct balance *)g->scene;
}

static void balance_start(struct game *g) {
    struct balance *b = B(g);

    memset(b, 0, sizeof(*b));
    b->x = (GAME_W / 2) * SUB;
}

static void balance_done(struct game *g, int slot) {
    struct balance *b = B(g);

    if (b->reset || slot > SLOT_RIGHT) {
        return;
    }
    b->vx += slot == SLOT_LEFT ? -IMPULSE : IMPULSE;
}

static void step(struct game *g) {
    struct balance *b = B(g);
    int px;

    if (b->gust == 0) {
        /* The wind leans one way for a while, then another. It is biased away
           from the centre, because a fair wind would be a boring one. */
        int lean = b->x < (GAME_W / 2) * SUB ? -1 : 1;
        int32_t most = WIND_K / g->budget;
        int32_t strength = most / 2 + (int32_t)game_rand(g, (uint32_t)(most / 2 + 1));

        b->wind = game_rand(g, 4) ? lean * strength : -lean * strength;
        /* One to three prompts' worth of time per gust. */
        b->gust = (uint16_t)(g->budget / STEP_MS * (1 + game_rand(g, 3)));
    }
    b->gust--;

    b->vx += b->wind;
    b->vx = b->vx * 15 / 16;
    b->x += b->vx;

    px = (int)(b->x / SUB);
    if (px < BEAM_X0 || px >= BEAM_X0 + BEAM_W) {
        b->reset = RESET_MS;
        b->falls++;
        b->vx = 0;
        g->streak = 0;
        game_setback(g);
    } else if (px >= GAME_W / 2 - ZONE_HW && px <= GAME_W / 2 + ZONE_HW) {
        b->in_zone_ms = (uint16_t)(b->in_zone_ms + STEP_MS);
        if (b->in_zone_ms >= 250) {
            b->in_zone_ms = 0;
            g->score++;
        }
    }
}

static void balance_tick(struct game *g, uint32_t dt) {
    struct balance *b = B(g);

    if (dt > 200) {
        dt = 200;
    }
    b->elapsed += dt;
    if (b->elapsed >= ROUND_MS) {
        g->over = true;
        return;
    }

    if (b->reset) {
        b->reset = (uint16_t)(b->reset > dt ? b->reset - dt : 0);
        if (!b->reset) {
            b->x = (GAME_W / 2) * SUB;
            b->gust = 0;
        }
        return;
    }

    b->acc = (uint16_t)(b->acc + dt);
    while (b->acc >= STEP_MS && !b->reset) {
        b->acc -= STEP_MS;
        step(g);
    }
}

static void balance_draw(struct game *g, struct game_fb *f) {
    struct balance *b = B(g);
    int px = (int)(b->x / SUB);
    int left = ROUND_MS - (int)b->elapsed;
    int beam = BEAM_Y(g);

    /* The clock goes in the strip, as a bar that empties. */
    g->meter = (int16_t)(left > 0 ? left * 1000 / ROUND_MS : 0);

    /* The beam, with the scoring zone marked underneath it. */
    fb_hline(f, BEAM_X0, beam, BEAM_W, 1);
    fb_hline(f, BEAM_X0, beam + 1, BEAM_W, 1);
    fb_vline(f, BEAM_X0, beam - 2, 4, 1);
    fb_vline(f, BEAM_X0 + BEAM_W - 1, beam - 2, 4, 1);
    for (int x = GAME_W / 2 - ZONE_HW; x <= GAME_W / 2 + ZONE_HW; x += 2) {
        fb_px(f, x, beam + 3, 1);
    }
    fb_px(f, GAME_W / 2, beam + 4, 1);
    fb_px(f, GAME_W / 2, beam + 5, 1);

    /* The wind: a streak of dashes at ball height, pointing the way it blows
       and longer when it is strong. */
    {
        int32_t most = WIND_K / g->budget;
        int32_t w = b->wind < 0 ? -b->wind : b->wind;
        int n = most ? (int)((w * 4 + most - 1) / most) / 2 : 0;
        int dir = b->wind < 0 ? -1 : 1;
        /* High enough to stay out of the way of WINGS's prompts. */
        int y = beam - 22;

        for (int i = 0; i < n * 2; i++) {
            int x = GAME_W / 2 + dir * (6 + i * 4);

            fb_hline(f, x, y, 2, 1);
        }
        if (n) {
            int tip = GAME_W / 2 + dir * (6 + n * 2 * 4);

            fb_px(f, tip, y, 1);
            fb_px(f, tip - dir, y - 1, 1);
            fb_px(f, tip - dir, y + 1, 1);
        }
    }

    if (b->reset) {
        /* Falling: the ball drops below the beam and the beam blinks. */
        int drop = (RESET_MS - b->reset) / 60;

        if (drop > 10) {
            drop = 10;
        }

        fb_rect(f, px - BALL_R, beam + 2 + drop, BALL_R * 2 + 1, BALL_R * 2 + 1, 1);
        if ((b->reset / 150) & 1) {
            fb_hline(f, BEAM_X0, beam, BEAM_W, 2);
        }
    } else {
        for (int i = -BALL_R; i <= BALL_R; i++) {
            int w = BALL_R - (i < 0 ? -i : i) / 2;

            fb_hline(f, px - w, beam - BALL_R - 1 + i, w * 2 + 1, 1);
        }
    }

    /* The prompts sit just above the beam, either side of the ball. */
    g->actor.x = (int16_t)px;
    g->actor.y = (int16_t)(beam - 9);
    g->actor.hw = BALL_R + 1;
    g->actor.spill = -1;
}

static int balance_hint(struct game *g) {
    struct balance *b = B(g);
    /* Where the ball will be a prompt from now if nobody pressed: its coast,
       plus the wind's drift over that time. */
    int32_t steps = g->budget / STEP_MS;
    int rest = (int)((b->x + b->vx * 15 + b->wind * 15 * steps) / SUB);

    if (b->reset) {
        return -1;
    }
    if (rest < GAME_W / 2 - 4) {
        return SLOT_RIGHT;
    }
    if (rest > GAME_W / 2 + 4) {
        return SLOT_LEFT;
    }
    return -1;
}

static const uint8_t BALANCE_LAYOUTS[] = {LAYOUT_CORNERS, LAYOUT_WINGS};

const struct game_def game_balance = {
    .name = "BALANCE",
    .modes = game_typing_modes,
    .mode_count = GAME_TYPING_MODE_COUNT,
    .layouts = BALANCE_LAYOUTS,
    .layout_count = sizeof(BALANCE_LAYOUTS),
    .sides = true,
    .start = balance_start,
    .done = balance_done,
    .tick = balance_tick,
    .draw = balance_draw,
    .hint = balance_hint,
};
