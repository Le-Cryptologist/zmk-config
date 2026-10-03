/*
 * The simulator: the dongle's 128x64 screen, in a terminal.
 *
 * This exists because finding out whether a game is fun is iteration-bound,
 * not code-bound. The same engine and game sources compile here natively, so a
 * tuning change is a two-second rebuild instead of a five-minute build and
 * flash. Only the input and the output differ.
 *
 * SPDX-License-Identifier: MIT
 */

#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "totem_game.h"

/* A terminal can deliver Ctrl and Shift on a letter. It cannot deliver Gui,
   and Alt is unreliable across terminal emulators, so chord prompts here are
   drawn from the two that survive the trip. */
#define SIM_MOD_POOL (GAME_MOD_CTRL | GAME_MOD_SHIFT)

static struct termios saved_tio;
static bool tio_saved;

static void restore(void) {
    if (tio_saved) {
        tcsetattr(STDIN_FILENO, TCSANOW, &saved_tio);
    }
    printf("\x1b[?25h\x1b[0m\n");
    fflush(stdout);
}

static void raw_mode(void) {
    struct termios tio;

    if (tcgetattr(STDIN_FILENO, &saved_tio) != 0) {
        return;
    }
    tio_saved = true;
    atexit(restore);

    tio = saved_tio;
    tio.c_lflag &= (tcflag_t) ~(ICANON | ECHO | ISIG);
    tio.c_iflag &= (tcflag_t) ~(IXON | ICRNL);
    tio.c_cc[VMIN] = 0;
    tio.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &tio);

    fcntl(STDIN_FILENO, F_SETFL, fcntl(STDIN_FILENO, F_GETFL, 0) | O_NONBLOCK);
    printf("\x1b[?25l");
}

static uint32_t now_ms(void) {
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000u + (uint32_t)(ts.tv_nsec / 1000000));
}

/* Two screen rows per terminal row, via the half-block glyphs. 128x64 lands in
   an 128x32 terminal window, which is a normal size. */
static void present(const struct game_fb *f, const char *status) {
    static char out[64 * 1024];
    size_t n = 0;

    n += (size_t)sprintf(out + n, "\x1b[H");
    for (int y = 0; y < GAME_H; y += 2) {
        for (int x = 0; x < GAME_W; x++) {
            int top = fb_get(f, x, y);
            int bot = fb_get(f, x, y + 1);
            const char *px = top && bot ? "█" : top ? "▀" : bot ? "▄" : " ";

            n += (size_t)sprintf(out + n, "%s", px);
        }
        n += (size_t)sprintf(out + n, "\x1b[K\n");
    }
    n += (size_t)sprintf(out + n, "\x1b[K%s", status);
    (void)!write(STDOUT_FILENO, out, n);
}

/* Decode one byte of terminal input into the same shape the firmware will hand
   the engine: a character, a modifier set, and which hand it came from. */
static bool decode(int c, struct game_input *in) {
    memset(in, 0, sizeof(*in));

    if (c >= 1 && c <= 26 && c != '\t' && c != '\n' && c != '\r') {
        in->mods = GAME_MOD_CTRL;
        in->ch = (char)('A' + c - 1);
    } else if (c >= 'A' && c <= 'Z') {
        in->mods = GAME_MOD_SHIFT;
        in->ch = (char)c;
    } else if (c >= 'a' && c <= 'z') {
        in->ch = (char)(c - 'a' + 'A');
    } else if (c >= '0' && c <= '9') {
        in->ch = (char)c;
        return true;
    } else if (c > ' ' && c <= '~') {
        in->ch = (char)c; /* a symbol, for Combos: the Shift that made it is gone */
        return true;
    } else {
        return false;
    }

    {
        int half = game_char_half(in->ch);

        if (half < 0) {
            return false;
        }
        in->half = (uint8_t)half;
    }
    return true;
}

static void type_text(struct game *g, uint32_t at, const char *text, uint8_t mods) {
    for (const char *c = text; *c; c++) {
        struct game_input in;
        int half = game_char_half(*c);

        memset(&in, 0, sizeof(in));
        in.at = at;
        in.ch = *c;
        in.mods = mods;
        in.half = (uint8_t)(half < 0 ? 0 : half);
        game_key(g, &in);
    }
}

int main(int argc, char **argv) {
    struct game g;
    struct game_fb fb;
    int which = 0;
    int mode_ix = 0;
    int level = 0;
    uint32_t seed = now_ms();
    bool autoplay = false;
    bool quiet = false;
    int auto_secs = 300;
    int auto_ms = 1000;
    int char_ms = 200;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-g") && i + 1 < argc) {
            which = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "-m") && i + 1 < argc) {
            mode_ix = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "-l") && i + 1 < argc) {
            level = atoi(argv[++i]) - 1;
        } else if (!strcmp(argv[i], "-s") && i + 1 < argc) {
            seed = (uint32_t)strtoul(argv[++i], NULL, 0);
        } else if (!strcmp(argv[i], "-a")) {
            autoplay = true;
        } else if (!strcmp(argv[i], "-t") && i + 1 < argc) {
            auto_secs = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "-i") && i + 1 < argc) {
            auto_ms = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "-c") && i + 1 < argc) {
            char_ms = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "-q")) {
            quiet = true;
        } else {
            fprintf(stderr,
                    "usage: %s [-g game] [-m mode] [-l level] [-s seed]\n"
                    "          [-a [-i ms] [-c ms] [-t secs] [-q]]\n",
                    argv[0]);
            for (int k = 0; k < game_count; k++) {
                fprintf(stderr, "  -g %d %-8s modes:", k, game_list[k]->name);
                for (int m = 0; m < game_list[k]->mode_count; m++) {
                    fprintf(stderr, " %d=%s", m, game_mode_name(game_list[k]->modes[m]));
                }
                fprintf(stderr, "\n");
            }
            return 2;
        }
    }

    if (which < 0 || which >= game_count) {
        which = 0;
    }
    if (mode_ix < 0 || mode_ix >= game_list[which]->mode_count) {
        mode_ix = 0;
    }
    game_start(&g, game_list[which], game_list[which]->modes[mode_ix],
               (uint8_t)(level < 0 ? 0 : level), SIM_MOD_POOL, now_ms(), seed);

    if (autoplay) {
        /* A headless run with a perfect player who is only so quick: it
           decides, and its keys land `auto_ms` later, plus `char_ms` for each
           character after the first. What it decided can be stale by then,
           as a person's would be. Sweeping auto_ms is how we find out how
           long a player of a given speed lasts. */
        uint32_t t = g.now;
        uint32_t end = t + (uint32_t)auto_secs * 1000u;
        uint32_t land = 0;
        bool pending = false;
        char text[sizeof(g.prompt[0].text)];
        uint8_t mods = 0;
        uint32_t peak_budget = g.budget;
        uint16_t low_budget = g.budget;

        while (t < end && !g.over) {
            t += 16;
            game_tick(&g, t);
            if (pending && t >= land) {
                type_text(&g, t, text, mods);
                pending = false;
            }
            if (!pending && !g.over) {
                int slot = g.def->hint ? g.def->hint(&g) : -1;

                if (slot >= 0 && (g.prompt[slot].flags & PROMPT_ON)) {
                    memcpy(text, g.prompt[slot].text, sizeof(text));
                    mods = g.prompt[slot].mods;
                    land = t + (uint32_t)auto_ms + (uint32_t)(g.prompt[slot].len - 1) * char_ms;
                    pending = true;
                }
            }
            if (g.budget < low_budget) {
                low_budget = g.budget;
            }
        }
        if (!quiet) {
            game_draw(&g, &fb);
            for (int y = 0; y < GAME_H; y += 2) {
                for (int x = 0; x < GAME_W; x++) {
                    int top = fb_get(&fb, x, y), bot = fb_get(&fb, x, y + 1);

                    fputs(top && bot ? "█" : top ? "▀" : bot ? "▄" : " ",
                          stdout);
                }
                fputc('\n', stdout);
            }
        }
        printf("%s/%s every=%dms lived=%.1fs score=%u hits=%u misses=%u pace=%u..%u "
               "level=%u+%u died=%d\n",
               g.def->name, game_mode_name(g.mode), auto_ms, (t - g.started) / 1000.0, g.score,
               g.hits, g.misses, (unsigned)peak_budget, (unsigned)low_budget, g.level + 1u,
               (unsigned)g.level_hits, g.over);
        return 0;
    }

    raw_mode();
    printf("\x1b[2J");

    for (;;) {
        char buf[32];
        ssize_t got = read(STDIN_FILENO, buf, sizeof(buf));
        char status[160];

        for (ssize_t i = 0; i < got; i++) {
            struct game_input in;
            int c = (unsigned char)buf[i];

            if (c == 3 || c == 27) { /* Ctrl-C or Esc */
                return 0;
            }
            if (decode(c, &in)) {
                in.at = now_ms();
                game_key(&g, &in);
            }
        }

        game_tick(&g, now_ms());
        if (game_wants_exit(&g)) {
            printf("\nidle - left game mode\n");
            return 0;
        }

        game_draw(&g, &fb);
        snprintf(status, sizeof(status),
                 " %s  %s  level %u  pace %ums  hits %u  miss %u  best %u   [esc quits]",
                 g.def->name, game_mode_name(g.mode), g.level + 1u, g.budget, g.hits, g.misses,
                 g.best_streak);
        present(&fb, status);

        {
            struct timespec sl = {.tv_sec = 0, .tv_nsec = 20 * 1000000L};

            nanosleep(&sl, NULL);
        }
    }
}
