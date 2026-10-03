# The dongle game

A small game engine that runs on the Totem dongle's 128×64 screen and is
played with the keyboard itself. Each game has modes, and each mode is a
kind of typing — one hand at a time, the commonest letter pairs, triples,
whole words, chords, the combo symbols, the number pad — so the same game can
drill whichever you need.

On the dongle, **Q+W** opens game mode (since v11): a menu, then the game.
While it's on, every key goes to the game and nothing reaches the computer.
Esc in a game goes back to the menu, Esc in the menu (or Q+W again) gives the
keyboard back.

The point is not only that it's a game. Every prompt it shows you is a key or
a chord on your own layout, and every hit and miss is a data point about which
ones your hands actually know.

## Why it lives here and not in the shield

`config/game/` is **portable C**: no ZMK, no Zephyr, no LVGL. It draws into a
plain 1 KB framebuffer laid out exactly like the dongle's LVGL canvas —
128 px wide, 16 bytes per row, most-significant bit leftmost — so the finished
frame can be handed straight to the screen.

That buys the thing that matters: the same sources compile natively on the Mac
against a terminal harness. Finding out whether a game is fun is
iteration-bound, not code-bound, and a rebuild here takes two seconds instead
of the five minutes a build-and-flash cycle costs.

## Layout

```
include/totem_game.h   the whole API: framebuffer, font, input, engine, games, menu
src/fb.c               framebuffer and text rendering
src/font5x7.c          generated — do not edit
src/engine.c           prompts, modes, levels, pace, scoring, the auto-exit
src/menu.c             the menu game mode opens on
src/english.c          generated — letter, pair, triple and word frequencies
src/game_catch.c       Catch, Racer, Pilot, Balance
src/game_racer.c
src/game_pilot.c
src/game_balance.c
sim/sim.c              the terminal harness, and the autoplay sweep
web/                   the browser harness (emscripten)
tools/mkfont.py        glyph art → src/font5x7.c
tools/mkenglish.py     Norvig's Google Books word counts → src/english.c

firmware/game_mode.c   the ZMK side: takes the keycodes, runs the menu, draws
firmware/behavior_game_toggle.c   &game_toggle, bound to Q+W
include/zmk/game.h     what the dongle screen calls
CMakeLists.txt, Kconfig, zephyr/, dts/   the Zephyr module around it
```

## Playing it on the Mac

Two harnesses. Both compile the same sources; neither has any game logic of
its own.

### In the browser — the one to use

```sh
cd web
nix shell nixpkgs#emscripten -c make    # once, or whenever the C changes
open index.html
```

`web/game.js` is the menu, the engine and all the games compiled to
WebAssembly with emscripten, embedded in one file so the page works straight
from disk. The page draws the dongle's exact 128×64 framebuffer at six times
size, with a stats readout under it, and hands every key to the menu just as
the dongle does — so it plays exactly like game mode. Play it with the Totem
itself: home-row mods work, so Chords mode is real here, and the combos type
their symbols. When the menu exits, `Enter` opens it again.

The browser can't take Gui chords without triggering its own shortcuts, so
Chords mode draws from Ctrl, Alt and Shift (`g.mod_pool`).

### In a terminal — for headless measurement

```sh
cd sim
make
./sim -g 1 -m 1     # -g picks the game, -m the mode; ./sim -h lists both
```

The terminal renderer needs a window **at least 128 columns by 34 rows** and a
font whose half-block characters (`▀ ▄ █`) join up; in the stock Terminal.app
they don't, and at 24 rows the frame scrolls. It exists for the autoplay sweep
below, not for playing.

### Measuring instead of guessing

`-a` runs a player headlessly, choosing with the game's `hint()`, and prints
how long it lasted and how far the pace fell. `-i` is how long that player
takes to react to a prompt and `-c` how long each further letter takes, which
together are the numbers that separate a beginner from a fluent typist. `-t`
caps the run (300 s by default), `-s` picks the seed, and `-l` starts a
progression on a later level; the last figure printed is the level reached
and the prompts done on it:

```sh
for m in 0 1 2 3 4; do for i in 700 1000 1300 1600; do ./sim -a -q -g 1 -m $m -i $i -s 3; done; done
```

That sweep is how the paces were tuned (`-m 0` and `-m 1` are the
progressions). A player reacting in 0.7 s should get
through the five minutes in every mode; one at 1–1.6 s should last one to four
minutes, the slower the shorter. Before this round the bottom of that range
died in seconds.

## The menu

Game mode opens on a menu. Up and down pick a row, left and right change it:
the arrow keys, or **N E I O** on their own, which is where the Text layer has
its arrows. Space or Enter plays.

| Row | What it sets |
| --- | --- |
| the game | Catch, Racer, Pilot, Balance |
| MODE | what the prompts are made of (below) |
| PROMPTS | where the prompts go, for a game that offers a choice |
| START AT LEVEL | for the two progressions: start on pairs or triples instead of letters |

It remembers each game's mode, layout and level, and the best score for each
mode, until the dongle restarts. Nothing on it animates: it's opened from the
keyboard over and over, and an animated menu feels slower than a still one.

## Modes

Every prompt is drawn from how often English actually uses it:
`tools/mkenglish.py` counts letters, pairs and triples inside the words of
Peter Norvig's Google Books word counts, and writes `src/english.c`.

| Mode | Prompt | What it trains |
| --- | --- | --- |
| One hand | letters, then pairs, then triples, each typed by one hand alone | Each hand on its own. Three levels: the left prompt is all left-hand keys and the right all right-hand, commonest first. |
| Lead hand | the same three levels, but only the first letter is the hand's own | Starting from the right hand, then going wherever the pair or triple goes. |
| Bigrams | e.g. `TH` | The fifty commonest pairs, top ten first, more as you go. |
| Trigrams | e.g. `ING` | The fifty commonest triples inside words. |
| Words | e.g. `WHICH` | The hundred commonest words of two to seven letters. |
| Chords | a mark and a letter, e.g. `^T` | Home-row mods. `^` Ctrl, `~` Alt, `+` Shift, `*` Gui. |
| Combos | a symbol, e.g. `(` | The symbols the base layer's combos type, by the hand that makes them. |
| Shown / Called | a digit | Pilot only: the number pad. |

A prompt's side is the hand its first letter is on, and no two prompts on
screen ever start with the same key, so the first key you press says which
one you meant. A wrong key part-way through a word starts over; it only counts
as a miss if it doesn't start anything else.

### Levels

The two progressions level up: letters for 48 prompts, pairs for 60, then
triples for as long as you last. A level starts steady — a letter repeats four
times before it changes, a pair three — and the repeats come down until every
prompt is new; the letters level opens one more letter per hand every four
prompts, from the home row out, and the pair and triple lists open up the same
way. The line above the bottom strip fills in as the next level gets closer.
A banner says when you've gone up, and the game waits while it's up. Dying
starts the next run on the level you reached.

### Pace

Each kind of prompt has its own **pace**, the time the game gives you per
prompt, and every game takes its speed from it: how fast Catch's things fall,
how fast Racer's rocks come, how hard Balance's wind blows, how soon Pilot's
asteroids arrive. It starts slow and every key you type takes a fiftieth of
the way towards the fastest, so a word speeds things up as much as the same
letters typed one at a time. Losing a life gives back a quarter of what you've
gained. A progression takes its level's pace, and starts slow again on each
new level.

| Prompts | Starts at | Fastest |
| --- | --- | --- |
| Letters (first level) | 1800 ms | 500 ms |
| Bigrams | 2000 ms | 700 ms |
| Trigrams | 2500 ms | 900 ms |
| Words | 3000 ms | 1100 ms |
| Chords, Combos | 2200 ms | 800 ms |
| Pilot, Shown | 1800 ms | 600 ms |
| Pilot, Called | 2100 ms | 700 ms |

### Where the prompts go

| Layout | Used by | |
| --- | --- | --- |
| Corners | Catch (default), Balance | the two prompts in the bottom corners, under the playfield |
| Wings | Racer; Catch and Balance as an option | each prompt beside the thing it moves, on the side it moves it |
| Tabs | Pilot | the numbers on a tab at the screen's edge |

## The games

Catch, Racer and Balance share one input scheme: two prompts on screen at
once, the left one moves you left and the right one moves you right, and you
choose which to answer. That is deliberate: if the game told you which key to
press, it would be a typing test. Choosing which key to press is what makes it
a game. They play in every typing mode. Pilot is the number-pad game and has
its own two.

### Catch — discrete

Five lanes. Things fall, one at a time, and you have to be underneath when
they land. A prompt moves the basket exactly one lane — no momentum, no glide
— so the game is entirely "which lane, and how fast can you get there". The
next thing always lands within two lanes and falls in three prompts' worth of
pace. A wrong key stuns the basket for a third of a second. Three lives.

### Racer — the rock field

It replaced Drift, which had nothing to look at but two walls. Rocks fall in
rows; each prompt glides the ship a step left or right, and a wrong key costs
nothing but the streak. Every row you pass lifts the ship a little further up
the screen, leaving less room to see what's coming. Fly into a star for a life
back. A portal ring carries its own prompt, one mode up from the one you're
in (a pair when you're on letters): type it while the ring is on screen and
the ship warps back to the bottom. Three lives.

### Balance — no death

A ball on a beam, with a wind that keeps leaning on it. Thirty seconds on the
clock; every moment the ball spends in the marked middle zone scores, and
falling off costs two seconds while it resets. Nothing kills you and the round
always ends on time, which makes it the cleanest measure of one thing: how
quickly you answer the prompt on the side the ball is drifting away from. A
wrong key does nothing.

### Pilot — the number pad

You are the dot in the middle and asteroids come at you from every side. You
can't steer freely: the game calls out two or three digits, each a direction
on the Totem's number layer, and you move by typing one of them. The layer is
laid out like a phone, so 2 is up and 9 is down-right:

```
1 2 3
4 · 6
7 8 9
```

At least one called-out option is always safe, including the path there, so
you have to read the numbers, find them and pick; the pad can't be used as
arrow keys. Some options are warps, drawn white on black, that fling you all
the way to the edge or corner that way — a jump, so nothing can hit you on the
way, but the corner may not be where you want to be. **Shown** maps the
numbers on a little pad on a tab at the right; **Called** only lists them on a
tab at the top, so the direction has to come from knowing the pad. Three
lives.

## Adding a game

Fill in a `struct game_def` and add it to `game_list`. The engine owns the
prompts, the modes, the pace, the scoring and the auto-exit. A game never sees
a keystroke: it gets `done(g, slot)` when a prompt is completed and,
optionally, `miss(g)`. A game that sets `.sides` gets the left/right prompt
pair managed for it; one that doesn't (Pilot) sets its own prompts with
`game_set_prompt()`. Its speed should come from `g->budget`, the pace. State
lives in `g->scene`, which is `GAME_SCENE_BYTES` of scratch you can cast to
your own struct — no allocation, because there is none to have on the dongle.

## On the dongle

`firmware/game_mode.c` joins the portable core to ZMK. Its listener is the
first in line for keycodes (the module comes first in the Justfile's
`ZMK_EXTRA_MODULES`, ahead of the recorder; check
`.build/<dongle>/zephyr/zmk.map` for the `zmk_event_sub_*` order). While game
mode is on it takes every keyboard-page keycode, turns it into a letter,
digit, symbol or menu key, and queues it; a key pressed in game mode has its
release taken too. Layers, the mouse, media and Bluetooth keys still work.
The dongle screen (`totem_screen.c`) calls `zmk_game_frame()` from its own
render, on the display thread, and sends the panel only the rows that
changed.

With the recorder on, game mode writes `G` lines: `on`/`off`, `play` and
`end` for each run, and a `k` line for every key the game counted — what was
on screen, what you typed, hit or miss, and how long it took. The format is
at the top of `firmware/game_mode.c`.

## Auto-exit

Game mode swallows keystrokes before they reach the Mac, so it must never be
possible to be stuck in it. After `GAME_IDLE_ASK_MS` of no keys the engine puts
up **STILL PLAYING?**; any key answers it. `GAME_ASK_GRACE_MS` of silence after
that sets `game_wants_exit()`, and the firmware drops back to the status
screen. The menu leaves on its own after the same time with no keys.

The world freezes while the question is up — being asked whether you're there
must not be able to kill you.
