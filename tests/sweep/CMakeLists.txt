# Every level transition at the settings players use (src/game/sweep.c,
# --sweep, decisions D285, docs/whole-game-host.md "Every transition"): every
# homeworld portal, every exit vortex, EXIT LEVEL from a ground, a flight and
# a boss level, and every balloonist ride forward and back, from a new game.
# One test per row of the settings matrix:
#  - sweep_us_1x, sweep_pal_1x: the defaults, US and PAL (PAL 60) discs;
#  - sweep_us_owner, sweep_pal_owner: the owner's Vita settings
#    (draw_distance=400, native_draw, interp, widescreen, 60 Hz logic, the
#    vertex cache and their camera; logs/run5-step-balloon-poke flags.txt),
#    with SPYRO_TERRAIN_GPU=1 and VC_HANDOVER=4, the Vita's defaults (#404).
# Each fails on a crash, a step that doesn't go through, a stray store into
# PS1 kernel RAM, or a draw beyond 1x while a level loads (the D283 load rule,
# counted as tests/lod does).
#  - sweep_mutant: sweep_us_owner with --lod-no-load-rule; the check must
#    catch the broken rule in the balloon rides.
# Long (10 min to over an hour each under qemu) and opt-in: label "sweep", and each test
# skips unless SPYRO_SWEEP=1 is in its environment:
#   TC_TIMEOUT=25200 tools/tc env SPYRO_SWEEP=1 ctest --test-dir build/linux32 -L sweep -j5 --output-on-failure
# TC_TIMEOUT: tools/tc stops its command after 7,200 s by default (D294, #317),
# and with -j5 the rows run side by side for up to their 6 h TIMEOUT below, so
# the whole run can pass 2 h and would be cut off (exit 124). 25,200 s is the
# rows' 6 h plus an hour; with fewer -j than rows they run in turns, so allow
# for that (or TC_TIMEOUT=0, no limit). It goes before tools/tc, on the Mac:
# tools/tc reads it there to set the container's limit, and `tools/tc env
# TC_TIMEOUT=...` would set it only inside, too late (docs/host-build.md,
# "Time limits"). SPYRO_SWEEP=1 is the other way round: tools/tc passes no
# environment into the container, so it goes through `env`.
if(NOT TARGET spyro OR NOT EXISTS "${CMAKE_SOURCE_DIR}/disc/files/manifest.json")
  return()
endif()
set(rows us_1x us_owner mutant)
if(EXISTS "${CMAKE_SOURCE_DIR}/disc/files-pal/manifest.json")
  list(APPEND rows pal_1x pal_owner)
endif()
foreach(row ${rows})
  add_test(NAME sweep_${row}
           COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/sweep_check.py" "$<TARGET_FILE:spyro>"
                   "${CMAKE_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/sweep_${row}" ${row})
  set_tests_properties(sweep_${row} PROPERTIES LABELS "sweep;long" SKIP_RETURN_CODE 77 TIMEOUT 21600)
endforeach()
spyro_mutant_test(sweep_mutant "load rule broken in: .*balloon")
