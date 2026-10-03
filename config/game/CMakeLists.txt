# The game core in src/ is plain C with no Zephyr in it, so the same files
# build the browser and terminal harnesses. firmware/ is what joins it to ZMK.
zephyr_include_directories(include)

# Straight onto the app target, like the recorder, and this module is listed
# ahead of the recorder in ZMK_EXTRA_MODULES: that puts the game's listener
# first in line for keycodes, so in game mode it can take them before the
# recorder logs them or the computer is sent them.
if (CONFIG_ZMK_TOTEM_GAME AND ((NOT CONFIG_ZMK_SPLIT) OR CONFIG_ZMK_SPLIT_ROLE_CENTRAL))
  target_sources(app PRIVATE
    firmware/game_mode.c
    src/engine.c
    src/menu.c
    src/fb.c
    src/font5x7.c
    src/english.c
    src/game_catch.c
    src/game_racer.c
    src/game_pilot.c
    src/game_balance.c
  )
  target_sources_ifdef(CONFIG_ZMK_BEHAVIOR_GAME_TOGGLE app PRIVATE firmware/behavior_game_toggle.c)
endif()
