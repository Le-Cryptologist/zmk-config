# Build the game core natively, for tuning on the Mac.
#   make && ./sim                 Catch, single letters
#   make && ./sim -g 1 -m 1       Racer, bigrams (./sim -h lists games and modes)
#   make && ./sim -a -i 900 -q    headless: how long a player 900 ms a prompt lasts

CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Wno-unused-parameter -I../include
SRC = sim.c ../src/fb.c ../src/font5x7.c ../src/english.c ../src/engine.c ../src/menu.c \
      ../src/game_catch.c ../src/game_racer.c ../src/game_balance.c ../src/game_pilot.c

sim: $(SRC) ../include/totem_game.h ../src/english.h
	$(CC) $(CFLAGS) -o $@ $(SRC)

clean:
	rm -f sim

.PHONY: clean
