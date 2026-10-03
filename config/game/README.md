# The dongle game

A small game engine that runs on the Totem dongle's 128×64 screen and is
played with the keyboard itself. Each game has modes, and each mode is a
kind of typing — single letters, the commonest letter pairs, triples, whole
words, chords, the number pad — so the same game can drill whichever you
need.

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
include/totem_game.h   the whole API: framebuffer, font, input, engine, games
src/fb.c               framebuffer and text rendering
src/font5x7.c          generated — do not edit
src/engine.c           prompts, modes, pace, scoring, the auto-exit
src/english.c          letter, pair, triple and word frequencies
src/game_catch.c       Catch, Racer, Balance, Pilot
src/game_racer.c
src/game_balance.c
src/game_pilot.c
sim/sim.c              the terminal harness, and the autoplay sweep
web/                   the browser harness (emscripten)
tools/mkfont.py        glyph art → src/font5x7.c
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

`web/game.js` is the engine and all the games compiled to WebAssembly with
emscripten, embedded in one file so the page works straight from disk. The
page draws the dongle's exact 128×64 framebuffer at six times size, with a
game picker, a mode picker and a stats readout. Play it with the Totem itself:
home-row mods work, so Chords mode is real here. `←` `→` switch game, `↑` `↓`
switch mode, `Enter` restarts. Letters and digits are game input, so nothing
else is bound. It remembers the last game and each game's last mode.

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
caps the run (300 s by default) and `-s` picks the seed:

```sh
for m in 0 1 2 3 4; do for i in 700 1000 1300 1600; do ./sim -a -q -g 1 -m $m -i $i -s 3; done; done
```

That sweep is how the paces were tuned. A player reacting in 0.7 s should get
through the five minutes in every mode; one at 1–1.6 s should last one to four
minutes, the slower the shorter. Before this round the bottom of that range
died in seconds.

## Modes

Every prompt is drawn from how often English actually uses it
(`src/english.c`; the figures are approximate and only used as weights).

| Mode | Prompt | What it trains |
| --- | --- | --- |
| Letters | one letter per hand | Where each letter lives. Starts on the home row (A R S T, N E I O) and opens one more letter per hand every 12 hits, commonest first; a new letter is underlined, comes up next, and repeats a few times before it changes. |
| Bigrams | e.g. `TH` | The fifty commonest pairs, top ten first, more as you go. |
| Trigrams | e.g. `ING` | Forty common triples that sit inside words. |
| Words | e.g. `WHICH` | The hundred commonest words. |
| Chords | a mark and a letter, e.g. `^T` | Home-row mods. `^` Ctrl, `~` Alt, `+` Shift, `*` Gui. |
| Shown / Called | a digit | Pilot only: the number pad. |

A prompt's side is the hand its first letter is on, and no two prompts on
screen ever start with the same key, so the first key you press says which
one you meant. A wrong key part-way through a word starts over; it only counts
as a miss if it doesn't start anything else.

### Pace

Each mode has its own **pace**, the time the game gives you per prompt, and
every game takes its speed from it: how fast Catch's things fall, how fast
Racer's rocks come, how hard Balance's wind blows, how soon Pilot's asteroids
arrive. It starts slow and every key you type takes a fiftieth of the way
towards that mode's fastest, so a word speeds things up as much as the same
letters typed one at a time. Losing a life gives back a quarter of what you've
gained.

| Mode | Starts at | Fastest |
| --- | --- | --- |
| Letters | 1500 ms | 500 ms |
| Bigrams | 2000 ms | 700 ms |
| Trigrams | 2500 ms | 900 ms |
| Words | 3000 ms | 1100 ms |
| Chords | 2200 ms | 800 ms |
| Pilot, Shown | 1800 ms | 600 ms |
| Pilot, Called | 2100 ms | 700 ms |

## The games

Catch, Racer and Balance share one input scheme: two prompts on screen at
once, bottom-left moves you left and bottom-right moves you right, and you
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
way, but the corner may not be where you want to be. **Shown** draws each
number beside the ship in the direction it goes; **Called** only lists them
under the screen, so the direction has to come from knowing the pad. Three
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

## Auto-exit

Game mode swallows keystrokes before they reach the Mac, so it must never be
possible to be stuck in it. After `GAME_IDLE_ASK_MS` of no keys the engine puts
up **STILL PLAYING?**; any key answers it. `GAME_ASK_GRACE_MS` of silence after
that sets `game_wants_exit()`, and the firmware drops back to the status
screen. The world freezes while the question is up — being asked whether you're
there must not be able to kill you.
