# The terrain decoder and the C reference of its vertex stage
# (src/platform/common/terrain_mesh.c, psx_terrain.h; #356, step 2 of the GPU
# terrain trial, docs/terrain-gpu.md).
#  - terrain_synth: sectors the test packs itself; malformed ones refused.
#  - terrain_levels: every level of the user's disc against the design's
#    counts (section 2). Exit 77 (skipped) without disc/files/WAD.WAD.
#  - terrain_env: every level again, through the game's own renderer
#    (func_800258F0, env_hand.c) from random cameras: slot, band, fog row,
#    winding, places, colours. Skipped without the disc too.
#  - split_last: the renderer's last list (env_hand.c SplitLast, #399), which
#    pieces it leaves out with the wobble fix on and off. No disc.
#  - the mutants: the same checks with one deliberate error in the decoder
#    (terrain_mesh.c MUT_*), which they must catch.
# The decoder is compiled here again with TERRAIN_TEST, which holds the
# mutants; every other build has none of it.
set(TERRAIN_C "${CMAKE_SOURCE_DIR}/src/platform/common/terrain_mesh.c")
set(TERRAIN_WAD "${CMAKE_SOURCE_DIR}/disc/files/WAD.WAD")

# 32-bit floats as the shader's and every other target's, not the x87's
set(TERRAIN_FP -msse2 -mfpmath=sse)
add_executable(test_terrain test_terrain.c "${TERRAIN_C}")
target_include_directories(test_terrain PRIVATE "${CMAKE_SOURCE_DIR}/src/platform/common")
target_compile_definitions(test_terrain PRIVATE TERRAIN_TEST=1)
target_compile_options(test_terrain PRIVATE ${SPYRO_HOST_FLAGS} ${TERRAIN_FP})
target_link_options(test_terrain PRIVATE -m32 -no-pie)
target_link_libraries(test_terrain PRIVATE m)
add_test(NAME terrain_synth COMMAND test_terrain synth)
# Duplicate triangles in the two pools used to fool the greedy comparison (#371).
foreach(seed 8 9 11)
  add_test(NAME terrain_synth_seed${seed} COMMAND test_terrain synth -s ${seed})
endforeach()
add_test(NAME terrain_levels COMMAND test_terrain levels "${TERRAIN_WAD}")
set_tests_properties(terrain_levels PROPERTIES SKIP_RETURN_CODE 77)
# 1 winding, 2 OT bias, 3 colour number, 4 centroid, 5 texture rotation,
# 6 the bounds check, 8 marks that come after the mesh (#357); sectors that
# move (#358): 9 a stale one kept, 10 a buffer a picture on its way reads
# written over, 11 the same of what the renderer hasn't placed yet, 12 the
# stored radius trusted, 13 a texture's changed record missed, 14 a moved
# face's place in its pool forgets the faces before it; 15 the LP's near limit
# on the face's mean depth alone (#370). Near faces (#359): 16 never 4x4, 19 a
# texture's place taken from a picture on its way, 20 the edges left open, 21 a
# piece behind the camera dropped, 22 those facing away cut too, 23 room asked
# for that the pieces don't need, 24 the triangles along the edges of a part
# that faces away, 25 a moved sector's version without its top bits. The parts
# of terrain_check=1 (#388, psx_terrain.h): 26 all in one draw, 27 a vertex
# left out after each part. 28 a mesh for a draw nobody will see (#404)
foreach(m 1 2 3 4 5 6 8 9 10 11 12 13 14 15 16 19 20 21 22 23 24 25 26 27 28)
  add_test(NAME terrain_synth_mutant${m} COMMAND test_terrain synth -m ${m})
endforeach()
spyro_mutant_test(terrain_synth_mutant1 "terrain FAIL: winding: .*terrain synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_synth_mutant2 "terrain FAIL: [a-z ]*: OT bias .*terrain synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_synth_mutant3 "terrain FAIL: [a-z]*: corner . colour .*terrain synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_synth_mutant4 "terrain FAIL: triangle, rotation .: corner . centroid .*terrain synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_synth_mutant5 "terrain FAIL: triangle, rotation .: corner . texture place .*terrain synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_synth_mutant6 "terrain FAIL: bounds: read past the end of the block")
spyro_mutant_test(terrain_synth_mutant8 "terrain FAIL: marks: finished after the mesh, not taken.*terrain synth: [0-9]+ checks, [1-9]")

spyro_mutant_test(terrain_synth_mutant9 "terrain FAIL: moving: a stale sector.*terrain synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_synth_mutant10 "terrain FAIL: moving: a picture on its way lost sector .*terrain synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_synth_mutant11 "terrain FAIL: moving: late: .*terrain synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_synth_mutant12 "terrain FAIL: moving: near: .*terrain synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_synth_mutant13 "terrain FAIL: textures: a record that changed .*terrain synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_synth_mutant14 "terrain FAIL: parts: .*terrain synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_synth_mutant15 "terrain FAIL: stage: LP keep .*terrain synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_synth_mutant16 "terrain FAIL: near: 4x4: .*terrain synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_synth_mutant19 "terrain FAIL: near: a place: .*terrain synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_synth_mutant20 "terrain FAIL: near: 2x2: face 0: an open edge.*terrain synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_synth_mutant21 "terrain FAIL: near: a piece behind the camera.*terrain synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_synth_mutant22 "terrain FAIL: near: 5 backs cut.*terrain synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_synth_mutant23 "terrain FAIL: room: the whole level and a full atlas: no room.*terrain synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_synth_mutant24 "terrain FAIL: near: bent: face .: a line where it faces away.*terrain synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_synth_mutant25 "terrain FAIL: near: bent: face .: an open edge.*terrain synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_synth_mutant26 "terrain FAIL: check's parts: 16385 vertices: a draw of 16385.*terrain synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_synth_mutant27 "terrain FAIL: check's parts: 16385 vertices: 1 in no part.*terrain synth: [0-9]+ checks, [1-9]")
spyro_mutant_test(terrain_synth_mutant28 "terrain FAIL: hidden: 1 demos: the level after them has no mesh.*terrain synth: [0-9]+ checks, [1-9]")

# As tests/m2c_diff: the game's libraries, which refer to each other
add_executable(test_terrain_env test_terrain_env.c "${TERRAIN_C}")
target_include_directories(test_terrain_env PRIVATE
  "${CMAKE_SOURCE_DIR}/src/game" "${CMAKE_SOURCE_DIR}/src/platform/common")
target_compile_definitions(test_terrain_env PRIVATE TERRAIN_TEST=1)
target_link_libraries(test_terrain_env PRIVATE -Wl,--start-group spyro_game
  spyro_platform_linux32 spyro_platform_common -Wl,--end-group m pthread)
target_compile_options(test_terrain_env PRIVATE ${SPYRO_HOST_FLAGS} ${TERRAIN_FP})
target_link_options(test_terrain_env PRIVATE -m32 -no-pie)
add_test(NAME terrain_env COMMAND test_terrain_env "${TERRAIN_WAD}")
set_tests_properties(terrain_env PROPERTIES SKIP_RETURN_CODE 77)
# (7: the half units the GTE cuts from each corner's depth left out; near
# faces (#359): 17 a near texture's orientation, 18 all pieces at the face's own
# corners' depth)
foreach(m 1 2 3 4 5 7 15 16 17 18)
  add_test(NAME terrain_env_mutant${m} COMMAND test_terrain_env "${TERRAIN_WAD}" -c 10 -m ${m})
  set_tests_properties(terrain_env_mutant${m} PROPERTIES SKIP_RETURN_CODE 77)
endforeach()
spyro_mutant_test(terrain_env_mutant1 "terrain env FAIL: winding.*terrain env: FAILED")
spyro_mutant_test(terrain_env_mutant2 "terrain env FAIL: slot: off by more than one.*terrain env: FAILED")
spyro_mutant_test(terrain_env_mutant3 "terrain env FAIL: colours.*terrain env: FAILED")
spyro_mutant_test(terrain_env_mutant4 "terrain env FAIL: slot: .*terrain env: FAILED")
spyro_mutant_test(terrain_env_mutant5 "terrain env FAIL: texture places.*terrain env: FAILED")
spyro_mutant_test(terrain_env_mutant7 "terrain env FAIL: slot: too many HP faces.*terrain env: FAILED")
spyro_mutant_test(terrain_env_mutant15 "terrain env FAIL: near limit: .*terrain env: FAILED")
spyro_mutant_test(terrain_env_mutant16 "terrain env FAIL: near faces: others than the game's.*terrain env: FAILED")
spyro_mutant_test(terrain_env_mutant17 "terrain env FAIL: near faces: a piece isn't the game's.*terrain env: FAILED")
spyro_mutant_test(terrain_env_mutant18 "terrain env FAIL: near faces: a piece's slot.*terrain env: FAILED")

# env_hand.c again with SPLIT_TEST: the mutants and two entries. Its symbols
# come before the library's, which then leaves its own out.
add_executable(test_split_last test_split_last.c "${CMAKE_SOURCE_DIR}/src/game/env_hand.c")
target_include_directories(test_split_last PRIVATE
  "${CMAKE_SOURCE_DIR}/src/game" "${CMAKE_SOURCE_DIR}/src/platform/common")
target_compile_definitions(test_split_last PRIVATE SPLIT_TEST=1 ${M2C_REPLAY_DEF} ${M2C_HAND_DEFS} ${M2C_PROF_DEF})
target_link_libraries(test_split_last PRIVATE -Wl,--start-group spyro_game
  spyro_platform_linux32 spyro_platform_common -Wl,--end-group m pthread)
target_compile_options(test_split_last PRIVATE ${SPYRO_HOST_FLAGS})
target_link_options(test_split_last PRIVATE -m32 -no-pie)
add_test(NAME split_last COMMAND test_split_last)
# 1 the asm's rule with the wobble fix too, 2 no split point off a side, 3 off
# a side when either end is, 4 a queued piece's sides from its pixels again, 5
# the kept sides written past the end, 6 an end behind the camera (or as close)
# off every side. near_split=1 (#400): 7 a piece the asm doesn't queue on the
# game's list, 8 the renderer's own list without its bound, 9 one handed over
# after one without room, 10 split without room, 11 a point of the GTE's scale
# of 16 taken as it is, 12 a split point at an end, 13 the slot's chain cut, 14
# a piece the asm drops drawn whole without room, 15 a point behind the eye off
# every side of the screen, 16 a piece's winding by its pixels, 17 one taken back
# without room in the primitive buffer, 18 its bytes counted by the draw
# distance's bound
foreach(m RANGE 1 18)
  add_test(NAME split_last_mutant${m} COMMAND test_split_last -n 6000 -m ${m})
endforeach()
spyro_mutant_test(split_last_mutant1 "split last FAIL: one end off.*split last: FAILED")
spyro_mutant_test(split_last_mutant2 "split last FAIL: both ends off.*split last: FAILED")
spyro_mutant_test(split_last_mutant3 "split last FAIL: ends off different sides.*split last: FAILED")
spyro_mutant_test(split_last_mutant4 "split last FAIL: queued again: a piece in view left out.*split last: FAILED")
spyro_mutant_test(split_last_mutant5 "split last FAIL: limit: written past the end.*split last: FAILED")
spyro_mutant_test(split_last_mutant6 "split last FAIL: behind the camera: a piece in view left out.*split last: FAILED")
spyro_mutant_test(split_last_mutant7 "split last FAIL: near: a piece the asm doesn't queue is on the game's list.*split last: FAILED")
spyro_mutant_test(split_last_mutant8 "split last FAIL: near: the renderer's own list written past its end.*split last: FAILED")
spyro_mutant_test(split_last_mutant9 "split last FAIL: near: ((handed over|split) after one without room|a piece the asm drops isn.t dropped without room).*split last: FAILED")
spyro_mutant_test(split_last_mutant10 "split last FAIL: near: .*split last: FAILED")
spyro_mutant_test(split_last_mutant11 "split last FAIL: near: a grid point's place.*split last: FAILED")
spyro_mutant_test(split_last_mutant12 "split last FAIL: near: a corner's (place|depth).*split last: FAILED")
spyro_mutant_test(split_last_mutant13 "split last FAIL: near: the slot's chain broken.*split last: FAILED")
spyro_mutant_test(split_last_mutant14 "split last FAIL: near: a piece the asm drops isn't dropped without room.*split last: FAILED")
spyro_mutant_test(split_last_mutant15 "split last FAIL: near: a piece in view not seen.*split last: FAILED")
spyro_mutant_test(split_last_mutant17 "split last FAIL: near: a piece taken back with the primitive buffer nearly full.*split last: FAILED")
spyro_mutant_test(split_last_mutant18 "split last FAIL: near: the pieces taken back make.*split last: FAILED")
spyro_mutant_test(split_last_mutant16 "split last FAIL: near: a piece (in view not seen|seen from behind).*split last: FAILED")

# #390. No disc or graphics device required.
foreach(t draw_limit draw_limit_mutant)
  add_executable(test_${t} test_draw_limit.c)
  target_compile_options(test_${t} PRIVATE ${SPYRO_HOST_FLAGS})
  target_link_options(test_${t} PRIVATE -m32 -no-pie)
  add_test(NAME ${t} COMMAND test_${t})
endforeach()
target_compile_definitions(test_draw_limit_mutant PRIVATE SPYRO_TEST_UNBOUNDED_DRAW=1)
spyro_mutant_test(draw_limit_mutant "unsafe draw of 49155 vertices")

add_executable(test_pres_pressure test_pres_pressure.c)
target_compile_options(test_pres_pressure PRIVATE ${SPYRO_HOST_FLAGS})
target_link_options(test_pres_pressure PRIVATE -m32 -no-pie)
add_test(NAME pres_pressure COMMAND test_pres_pressure)

# #412. A GPU copy can contain nonzero bytes and still give an all-black frame.
add_executable(test_readback test_readback.c)
target_compile_options(test_readback PRIVATE ${SPYRO_HOST_FLAGS})
target_link_options(test_readback PRIVATE -m32 -no-pie)
add_test(NAME readback_rgb555 COMMAND test_readback)
