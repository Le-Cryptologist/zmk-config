/*
 * Game mode on the dongle: while it's on, the keyboard's keycodes go to the
 * menu and games in ../src instead of to the computer, and the screen shows
 * them.
 *
 * Two threads touch it. The keycode listener runs wherever ZMK raises key
 * events; all it does is decide whether a key is the game's and queue it. The
 * menu, the games and the drawing run on the display thread, from the screen's
 * render, so the game's state has the one owner and needs no lock.
 *
 * What's taken is keycodes on the keyboard page, and only those: layers, the
 * mouse, Bluetooth and media keys all still work. A key pressed while game
 * mode was on has its release taken too, even if game mode has ended since,
 * so the computer never sees half a keystroke.
 *
 * With the recorder on, game mode writes G lines alongside its P lines (the K
 * lines stop, since the keycodes never get that far):
 *
 *   G <now> <age> on | off
 *   G <now> <age> play <game> <mode> <level> <layout>   a run starts
 *   G <now> <age> k <prompts> <typed> <mods hex> <h|d|m> <react ms>
 *   G <now> <age> end <score> <hits> <misses> <level> <secs>
 *
 * A k line is a key the game counted: h the next character of a prompt, d
 * its last, m a miss. <prompts> is what was on screen, '/'-joined.
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>

#include <dt-bindings/zmk/hid_usage.h>
#include <dt-bindings/zmk/hid_usage_pages.h>
#include <zmk/event_manager.h>
#include <zmk/events/keycode_state_changed.h>
#include <zmk/game.h>
#include <zmk/keys.h>

#if IS_ENABLED(CONFIG_ZMK_RECORDER)
#include <zmk/recorder.h>
#endif

#include "totem_game.h"

#define HELD_MAX 16
#define QUEUE_LEN 16

K_MSGQ_DEFINE(game_q, sizeof(struct game_input), QUEUE_LEN, 4);

static atomic_t active;
static atomic_t opening;

/* The listener's own state: keys taken, so their releases can be, and which
   of them are modifiers, for chords. */
static struct k_spinlock lock;
static struct {
    uint16_t page;
    uint32_t id;
} held[HELD_MAX];
static uint8_t held_count;
static uint8_t mods_held; /* HID modifier bits */

/* The display thread's. */
static struct game_menu menu;
static struct game_fb fb;
static bool shown;
static bool run_on;
static uint32_t run_started;

/* ============================================================== keycodes */

/* HID modifier bits, left and right alike, as the game's four. */
static uint8_t game_mods(uint8_t hid) {
    return ((hid & 0x11) ? GAME_MOD_CTRL : 0) | ((hid & 0x44) ? GAME_MOD_ALT : 0) |
           ((hid & 0x22) ? GAME_MOD_SHIFT : 0) | ((hid & 0x88) ? GAME_MOD_GUI : 0);
}

/* US symbols, by usage from 0x2D: unshifted, then shifted. 0x32 is the
   non-US hash, which a US Mac doesn't have. */
static const char PUNCT[2][12] = {
    {'-', '=', '[', ']', '\\', 0, ';', '\'', '`', ',', '.', '/'},
    {'_', '+', '{', '}', '|', 0, ':', '"', '~', '<', '>', '?'},
};

/* A keystroke as the game sees it: an uppercase letter with whatever
   modifiers came with it, a digit or symbol with the Shift that made it taken
   off, or one of the keys the menu works with. */
static void to_input(uint32_t id, uint8_t hid, uint32_t at, struct game_input *in) {
    bool shift = hid & 0x22;
    int half;

    memset(in, 0, sizeof(*in));
    in->at = at;
    in->mods = game_mods(hid);

    if (id >= 0x04 && id <= 0x1d) {
        in->ch = (char)('A' + id - 0x04);
    } else if (id >= 0x1e && id <= 0x27) {
        in->ch = shift ? "!@#$%^&*()"[id - 0x1e] : "1234567890"[id - 0x1e];
    } else if (id >= 0x2d && id <= 0x38) {
        in->ch = PUNCT[shift][id - 0x2d];
    } else if (id >= 0x54 && id <= 0x57) {
        in->ch = "/*-+"[id - 0x54];
    } else if (id >= 0x59 && id <= 0x62) {
        in->ch = "1234567890"[id - 0x59];
    } else {
        switch (id) {
        case 0x28:
        case 0x58:
            in->code = GAME_KEY_ENTER;
            break;
        case 0x29:
            in->code = GAME_KEY_ESC;
            break;
        case 0x2c:
            in->code = GAME_KEY_SPACE;
            break;
        case 0x4f:
            in->code = GAME_KEY_RIGHT;
            break;
        case 0x50:
            in->code = GAME_KEY_LEFT;
            break;
        case 0x51:
            in->code = GAME_KEY_DOWN;
            break;
        case 0x52:
            in->code = GAME_KEY_UP;
            break;
        default:
            break;
        }
    }
    if (in->ch && !(in->ch >= 'A' && in->ch <= 'Z')) {
        in->mods &= (uint8_t)~GAME_MOD_SHIFT;
    }
    half = game_char_half(in->ch);
    in->half = (uint8_t)(half < 0 ? 0 : half);
}

static bool take_release(uint16_t page, uint32_t id) {
    for (int i = 0; i < held_count; i++) {
        if (held[i].page == page && held[i].id == id) {
            held[i] = held[--held_count];
            return true;
        }
    }
    return false;
}

static int game_listener(const zmk_event_t *eh) {
    const struct zmk_keycode_state_changed *ev = as_zmk_keycode_state_changed(eh);
    k_spinlock_key_t key;
    bool mod;
    int ret = ZMK_EV_EVENT_BUBBLE;

    if (ev == NULL || ev->usage_page != HID_USAGE_KEY) {
        return ZMK_EV_EVENT_BUBBLE;
    }
    mod = is_mod(ev->usage_page, ev->keycode);

    key = k_spin_lock(&lock);
    if (!ev->state) {
        if (take_release(ev->usage_page, ev->keycode)) {
            if (mod) {
                mods_held &= (uint8_t)~BIT(ev->keycode - HID_USAGE_KEY_KEYBOARD_LEFTCONTROL);
            }
            ret = ZMK_EV_EVENT_HANDLED;
        }
    } else if (atomic_get(&active)) {
        if (held_count < HELD_MAX) {
            held[held_count].page = ev->usage_page;
            held[held_count].id = ev->keycode;
            held_count++;
        }
        if (mod) {
            mods_held |= (uint8_t)BIT(ev->keycode - HID_USAGE_KEY_KEYBOARD_LEFTCONTROL);
        } else {
            struct game_input in;

            to_input(ev->keycode, mods_held | ev->implicit_modifiers | ev->explicit_modifiers,
                     (uint32_t)ev->timestamp, &in);
            k_msgq_put(&game_q, &in, K_NO_WAIT);
        }
        ret = ZMK_EV_EVENT_HANDLED;
    }
    k_spin_unlock(&lock, key);
    return ret;
}

ZMK_LISTENER(totem_game, game_listener);
ZMK_SUBSCRIPTION(totem_game, zmk_keycode_state_changed);

void zmk_game_toggle(void) {
    if (atomic_get(&active)) {
        atomic_clear(&active);
    } else {
        k_msgq_purge(&game_q);
        atomic_set(&opening, 1);
        atomic_set(&active, 1);
    }
}

bool zmk_game_is_active(void) { return atomic_get(&active); }

/* ============================================================== recorder */

#if IS_ENABLED(CONFIG_ZMK_RECORDER)

/* Names with no spaces in them, so a line splits on spaces. */
static void word(char *out, size_t size, const char *name) {
    snprintf(out, size, "%s", name);
    for (char *c = out; *c; c++) {
        if (*c == ' ') {
            *c = '_';
        }
    }
}

static void log_key(const struct game_input *in, int result) {
    const struct game *g = &menu.game;
    char shown_text[14] = "";
    char line[40];
    size_t n = 0;

    for (int i = 0; i < GAME_SLOTS; i++) {
        const struct game_prompt *p = &g->prompt[i];

        if ((p->flags & PROMPT_ON) && p->label[0]) {
            n += (size_t)snprintf(shown_text + n, n < sizeof(shown_text) ? sizeof(shown_text) - n : 0,
                                  "%s%s", n ? "/" : "", p->label);
            if (n >= sizeof(shown_text)) {
                break;
            }
        }
    }
    snprintf(line, sizeof(line), "k %s %c %x %c %u", shown_text[0] ? shown_text : "-",
             in->ch ? in->ch : '?', in->mods,
             result == GAME_KEY_DONE ? 'd' : result == GAME_KEY_HIT ? 'h' : 'm',
             (unsigned)g->react);
    zmk_recorder_game(in->at, line);
}

/* A line when a run starts and when it ends, however it ends. */
static void log_runs(uint32_t now, bool closing) {
    const struct game *g = &menu.game;
    bool on = !closing && menu.playing && !g->over;
    char line[40];

    if (run_on && (!on || g->started != run_started)) {
        uint32_t end = g->over ? g->ended : now;

        snprintf(line, sizeof(line), "end %lu %u %u %u %lu", (unsigned long)g->score,
                 (unsigned)g->hits, (unsigned)g->misses, g->level + 1u,
                 (unsigned long)((end - run_started) / 1000));
        zmk_recorder_game(now, line);
    }
    if (on && (!run_on || g->started != run_started)) {
        char mode[12];

        word(mode, sizeof(mode), game_mode_name(g->mode));
        snprintf(line, sizeof(line), "play %s %s %u %s", g->def->name, mode, g->level + 1u,
                 game_layout_name(g->layout));
        zmk_recorder_game(now, line);
    }
    run_on = on;
    run_started = g->started;
}

#else

static void log_key(const struct game_input *in, int result) {}
static void log_runs(uint32_t now, bool closing) {}

#endif

static void log_mode(uint32_t now, bool on) {
#if IS_ENABLED(CONFIG_ZMK_RECORDER)
    zmk_recorder_game(now, on ? "on" : "off");
#endif
}

/* ================================================================= frame */

bool zmk_game_frame(uint8_t *bits, uint32_t now, int *y0, int *y1) {
    struct game_input in;

    if (!atomic_get(&active)) {
        if (shown) {
            /* Switched off with the combo. */
            log_runs(now, true);
            log_mode(now, false);
            shown = false;
        }
        return false;
    }
    if (atomic_cas(&opening, 1, 0) || !shown) {
        menu_open(&menu, 0, now, k_cycle_get_32());
        log_mode(now, true);
        shown = true;
    }

    while (k_msgq_get(&game_q, &in, K_NO_WAIT) == 0) {
        int result = menu_key(&menu, &in);

        if (result != GAME_KEY_IGNORED) {
            log_key(&in, result);
        }
        log_runs(in.at, false);
    }
    menu_tick(&menu, now);
    log_runs(now, false);

    if (menu_wants_exit(&menu)) {
        log_runs(now, true);
        log_mode(now, false);
        atomic_clear(&active);
        shown = false;
        return false;
    }

    /* Only the rows that changed go to the panel. The canvas still holds
       what it last showed, the status screen the first time round. */
    menu_draw(&menu, &fb);
    *y0 = GAME_H;
    *y1 = -1;
    for (int y = 0; y < GAME_H; y++) {
        if (memcmp(bits + y * GAME_STRIDE, fb.bits + y * GAME_STRIDE, GAME_STRIDE)) {
            *y0 = MIN(*y0, y);
            *y1 = y;
        }
    }
    if (*y1 >= *y0) {
        memcpy(bits + *y0 * GAME_STRIDE, fb.bits + *y0 * GAME_STRIDE,
               (size_t)(*y1 - *y0 + 1) * GAME_STRIDE);
    }
    return true;
}
