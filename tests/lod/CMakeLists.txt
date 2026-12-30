# The longer draw distance (src/game/lod.c, D49).
#  - lod_balloon_load: the load rule (D283). Route B (new game, the tour to
#    Peace Keepers, its balloonist to Magic Crafters) at --draw-distance 4:
#    the balloon ride draws while LoadLevel loads the next homeworld, and
#    every one of those draws must be at 1x (load_check.sh). Without the rule
#    the longer box drew mobys whose faces the CD was still reading, which
#    crashed the owner's Vita (logs/hw-crash-balloon-1032).
#  - lod_balloon_load_mutant: the same run with the rule off
#    (--lod-no-load-rule), which the check must catch.
#  - lod_fog: the fog rule (#334). A new game to Misty Bog at 16:9 and
#    --draw-distance 2 (--lod-guards-only): every draw in that fog level must
#    be at 1x, and Artisans' before it at 2x (fog_check.sh). A longer
#    distance there thinned the fog and drew the world past it in its own
#    colours (Beast Makers, Misty Bog, Jacques).
#  - lod_fog_mutant: the same run with the rule off (--lod-no-fog-rule).
#  - terrain_fill_synth, terrain_fill_levels: the fill rule's marks (#354,
#    src/game/terrain_fill.h): sectors the test packs itself, and every level
#    of the user's disc, whose marks must be the same on every target.
#  - terrain_fill_env: the game's low-poly pass with them (env_hand.c, lod.c):
#    a marked face keeps the original's distance at 4x, the rest don't, and 1x
#    doesn't change; and a sector listed for its marked faces costs those
#    faces and their vertices, no more (#368).
#  - lod_gpu_limits, lod_gpu_levels: the distance of the GPU's terrain
#    (terrain_gpu=1, #360): the limiter given what each draw cost, and the
#    renderer over every level with all of its sectors claimed, none, or no
#    packet at all (test_lod_gpu.c).
#  - their mutants: one deliberate error each, which the tests must catch.
set(FILL_WAD "${CMAKE_SOURCE_DIR}/disc/files/WAD.WAD")
add_executable(test_terrain_fill test_terrain_fill.c)
target_include_directories(test_terrain_fill PRIVATE "${CMAKE_SOURCE_DIR}/src/game")
target_compile_options(test_terrain_fill PRIVATE ${SPYRO_HOST_FLAGS})
target_link_options(test_terrain_fill PRIVATE -m32 -no-pie)
add_test(NAME terrain_fill_synth COMMAND test_terrain_fill synth)
add_test(NAME terrain_fill_levels COMMAND test_terrain_fill levels "${FILL_WAD}")
set_tests_properties(terrain_fill_levels PROPERTIES SKIP_RETURN_CODE 77)
# 1 the height gap, 2 only the sector's own HP, 3 the walls' axis, 4 a corner
# the sector doesn't have; a sector's marks taken at once (#368): 5 from a
# whole byte, 6 with the next sector's
foreach(m 1 2 3 4 5 6)
  add_test(NAME terrain_fill_synth_mutant${m} COMMAND test_terrain_fill synth -m ${m})
endforeach()
spyro_mutant_test(terrain_fill_synth_mutant1 "FAIL: gap: a slope.*synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_fill_synth_mutant2 "FAIL: sectors: another.*synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_fill_synth_mutant3 "FAIL: axis 0: .*synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_fill_synth_mutant4 "FAIL: malformed: .*synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_fill_synth_mutant5 "FAIL: row: [0-9]+ marks other.*synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_fill_synth_mutant6 "FAIL: row: [0-9]+ marks past.*synth: [0-9]+ checks, [1-9]")

# As tests/terrain's test_terrain_env. The renderer is compiled here again,
# with its counters and mutants (#368); every other build has neither.
add_library(terrain_fill_low OBJECT "${CMAKE_SOURCE_DIR}/src/game/env_hand.c")
target_compile_definitions(terrain_fill_low PRIVATE
  $<TARGET_PROPERTY:spyro_game_port,COMPILE_DEFINITIONS> TF_COUNT=1 TERRAIN_FILL_TEST=1)
target_include_directories(terrain_fill_low PRIVATE $<TARGET_PROPERTY:spyro_game_port,INCLUDE_DIRECTORIES>)
target_link_libraries(terrain_fill_low PRIVATE psycross_headers)
target_compile_options(terrain_fill_low PRIVATE ${SPYRO_HOST_FLAGS})
add_executable(test_terrain_fill_env test_terrain_fill_env.c $<TARGET_OBJECTS:terrain_fill_low>)
target_compile_definitions(test_terrain_fill_env PRIVATE TF_COUNT=1)
target_include_directories(test_terrain_fill_env PRIVATE
  "${CMAKE_SOURCE_DIR}/src/game" "${CMAKE_SOURCE_DIR}/src/platform/common"
  "${CMAKE_BINARY_DIR}/patched/spyro-1/include")
target_link_libraries(test_terrain_fill_env PRIVATE -Wl,--start-group spyro_game
  spyro_platform_linux32 spyro_platform_common -Wl,--end-group m pthread)
target_compile_options(test_terrain_fill_env PRIVATE ${SPYRO_HOST_FLAGS})
target_link_options(test_terrain_fill_env PRIVATE -m32 -no-pie)
add_test(NAME terrain_fill_env COMMAND test_terrain_fill_env "${FILL_WAD}")
set_tests_properties(terrain_fill_env PROPERTIES SKIP_RETURN_CODE 77)
# 1 the marks thrown away, 2 every face marked; in the renderer: 7 a marked
# face's last corner forgotten, 8 every vertex transformed all the same, 9 the
# longer distance for the faces it lists a sector for, 10 and for the marked
# ones of the other sectors
foreach(m 1 2 7 8 9 10)
  add_test(NAME terrain_fill_env_mutant${m} COMMAND test_terrain_fill_env "${FILL_WAD}" -m ${m})
  set_tests_properties(terrain_fill_env_mutant${m} PROPERTIES SKIP_RETURN_CODE 77)
endforeach()
spyro_mutant_test(terrain_fill_env_mutant1 "FAIL: level [0-9]+: no marked face.*terrain fill env: FAILED")
spyro_mutant_test(terrain_fill_env_mutant2 "weren't dropped.*terrain fill env: FAILED")
spyro_mutant_test(terrain_fill_env_mutant7 "FAIL: level [0-9]+: every face marked isn't.*terrain fill env: FAILED")
spyro_mutant_test(terrain_fill_env_mutant8 "FAIL: level [0-9]+: work: vertices.*terrain fill env: FAILED")
spyro_mutant_test(terrain_fill_env_mutant9 "FAIL: level [0-9]+: every face marked isn't.*terrain fill env: FAILED")
spyro_mutant_test(terrain_fill_env_mutant10 "FAIL: level [0-9]+: every face marked isn't.*terrain fill env: FAILED")

# lod.c and the renderer again: with the limiter's mutants, and with the
# GPU's calls answered by the test (#360)
add_library(lod_gpu_lod OBJECT "${CMAKE_SOURCE_DIR}/src/game/lod.c")
target_compile_definitions(lod_gpu_lod PRIVATE LOD_TEST=1)
add_library(lod_gpu_env OBJECT "${CMAKE_SOURCE_DIR}/src/game/env_hand.c")
target_compile_definitions(lod_gpu_env PRIVATE nd_begin=test_nd_begin terrain_frame=test_terrain_frame
  terrain_claim=test_terrain_claim terrain_sector_moved=test_terrain_sector_moved
  terrain_frame_end=test_terrain_frame_end)
foreach(t lod_gpu_lod lod_gpu_env)
  target_compile_definitions(${t} PRIVATE $<TARGET_PROPERTY:spyro_game_port,COMPILE_DEFINITIONS>)
  target_include_directories(${t} PRIVATE $<TARGET_PROPERTY:spyro_game_port,INCLUDE_DIRECTORIES>)
  target_link_libraries(${t} PRIVATE psycross_headers)
  target_compile_options(${t} PRIVATE ${SPYRO_HOST_FLAGS})
endforeach()
add_executable(test_lod_gpu test_lod_gpu.c $<TARGET_OBJECTS:lod_gpu_lod> $<TARGET_OBJECTS:lod_gpu_env>)
target_include_directories(test_lod_gpu PRIVATE
  "${CMAKE_SOURCE_DIR}/src/game" "${CMAKE_SOURCE_DIR}/src/platform/common"
  "${CMAKE_BINARY_DIR}/patched/spyro-1/include")
target_link_libraries(test_lod_gpu PRIVATE -Wl,--start-group spyro_game
  spyro_platform_linux32 spyro_platform_common -Wl,--end-group m pthread)
target_compile_options(test_lod_gpu PRIVATE ${SPYRO_HOST_FLAGS})
target_link_options(test_lod_gpu PRIVATE -m32 -no-pie)
add_test(NAME lod_gpu_limits COMMAND test_lod_gpu limits)
add_test(NAME lod_gpu_levels COMMAND test_lod_gpu levels "${FILL_WAD}")
set_tests_properties(lod_gpu_levels PROPERTIES SKIP_RETURN_CODE 77)
# 1 the terrain's distance for terrain the CPU draws too, 2 past 1x in a fog
# level, 3 the mobys grow with the GPU full, 4 the terrain comes back with the
# mobys, not after them, 5 never for the budget, 6 nor for the vertices, 7 nor
# at once for a full buffer, 8 by halves, 9 the budget never under 48 KB,
# 10 no distance of its own, 11 at once to 2x where logic is at 30 Hz, 12 the
# fill rule at the mobys' distance, 13 its marks a few sectors a draw,
# 14 a single late frame counts
foreach(m 1 2 3 4 5 6 7 8 9 10 11 14)
  add_test(NAME lod_gpu_limits_mutant${m} COMMAND test_lod_gpu limits -m ${m})
endforeach()
spyro_mutant_test(lod_gpu_limits_mutant1 "FAIL: stopped: .*limits: [0-9]+ checks, [1-9]")
spyro_mutant_test(lod_gpu_limits_mutant2 "FAIL: fog: .*limits: [0-9]+ checks, [1-9]")
spyro_mutant_test(lod_gpu_limits_mutant3 "FAIL: vertices: the mobys grew.*limits: [0-9]+ checks, [1-9]")
spyro_mutant_test(lod_gpu_limits_mutant4 "FAIL: time: a draw 2 KB over.*limits: [0-9]+ checks, [1-9]")
spyro_mutant_test(lod_gpu_limits_mutant5 "FAIL: time: the terrain is still.*limits: [0-9]+ checks, [1-9]")
spyro_mutant_test(lod_gpu_limits_mutant6 "FAIL: vertices: x.*limits: [0-9]+ checks, [1-9]")
spyro_mutant_test(lod_gpu_limits_mutant7 "FAIL: buffer: x.*limits: [0-9]+ checks, [1-9]")
spyro_mutant_test(lod_gpu_limits_mutant8 "FAIL: steps: down.*limits: [0-9]+ checks, [1-9]")
spyro_mutant_test(lod_gpu_limits_mutant9 "FAIL: late: x.*limits: [0-9]+ checks, [1-9]")
spyro_mutant_test(lod_gpu_limits_mutant10 "FAIL: own: the terrain stops.*limits: [0-9]+ checks, [1-9]")
spyro_mutant_test(lod_gpu_limits_mutant11 "FAIL: pause: .*limits: [0-9]+ checks, [1-9]")
spyro_mutant_test(lod_gpu_limits_mutant14 "FAIL: hitch: .*limits: [0-9]+ checks, [1-9]")
foreach(m 1 2 12 13)
  add_test(NAME lod_gpu_levels_mutant${m} COMMAND test_lod_gpu levels "${FILL_WAD}" -m ${m})
  set_tests_properties(lod_gpu_levels_mutant${m} PROPERTIES SKIP_RETURN_CODE 77)
endforeach()
spyro_mutant_test(lod_gpu_levels_mutant1 "FAIL: level [0-9]+: stopped: .*levels: [0-9]+ checks, [1-9]")
spyro_mutant_test(lod_gpu_levels_mutant2 "FAIL: level [0-9]+: a fog level.*levels: [0-9]+ checks, [1-9]")
spyro_mutant_test(lod_gpu_levels_mutant12 "FAIL: level [0-9]+: all back: .*levels: [0-9]+ checks, [1-9]")
spyro_mutant_test(lod_gpu_levels_mutant13 "FAIL: level [0-9]+: fill: no marks.*levels: [0-9]+ checks, [1-9]")
if(NOT TARGET spyro OR NOT EXISTS "${CMAKE_SOURCE_DIR}/disc/files/manifest.json")
  return()
endif()
foreach(t lod_balloon_load lod_balloon_load_mutant)
  set(extra "")
  if(t STREQUAL "lod_balloon_load_mutant")
    set(extra "--lod-no-load-rule")
  endif()
  add_test(NAME ${t}
           COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/load_check.sh" "$<TARGET_FILE:spyro>" "${CMAKE_SOURCE_DIR}"
                   "${CMAKE_BINARY_DIR}/${t}" ${extra})
endforeach()
spyro_mutant_test(lod_balloon_load_mutant "load rule broken: [1-9][0-9]* of [0-9]+ draws")
foreach(t lod_fog lod_fog_mutant)
  set(extra "")
  if(t STREQUAL "lod_fog_mutant")
    set(extra "--lod-no-fog-rule")
  endif()
  add_test(NAME ${t}
           COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/fog_check.sh" "$<TARGET_FILE:spyro>" "${CMAKE_SOURCE_DIR}"
                   "${CMAKE_BINARY_DIR}/${t}" ${extra})
endforeach()
spyro_mutant_test(lod_fog_mutant "fog rule broken: [1-9][0-9]* of [0-9]+ draws")
