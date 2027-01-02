# A portal's sky and its face, their corners at their own places (#381, #404, src/platform/common/
# psx_sky_cut.h, sky_cut.c): the lists the clipper keeps them in. The walk's side is
# tests/vcache's test_vcache_sky.
#  - sky_cut: the rules alone: one place for a corner whichever triangle asks, the
#    8 pixels, a side parallel to the line, a corner on it, the clipper's six
#    cases, a side nearly along the line from both of its triangles, a full list,
#    two portals in a draw, a draw with none, and the lists under the game's two
#    threads; and where a corner of a portal's face goes, and when a whole face is
#    left to the vertex table.
#  - sky_cut_env: the clipper itself (func_8004F4BC and func_80050240,
#    src/game/sky_clip_hand.c) over a sky the test makes: with 1 what it leaves in
#    memory and hands to the vertex table is as with 0; every side of every
#    polygon lies on the outline or has its neighbour's, to the last bit (at most
#    2 pixels off it, in a draw with a corner by the clipper's own pixel); every
#    cut starts inside the line; and each corner's depth is the sky's there. Then
#    4,000 draws per seed of 5,000 portals, NTSC and PAL, from both sides, near and
#    far, in 4:3 and in 16:9, through func_80050BD0: a face is answered whole or not
#    at all. In single-portal draws the corners are on or inside the outline within
#    rounding error (two pixels at picture corners). The gap limit is 3
#    pixels, 7 for a thin one, where the clipper's own pixels cover it.
#  - their mutants: one deliberate error each (sky_cut.c MUTANT; test_sky_cut.c
#    says which), which they must catch.
# sky_cut.c is compiled here again with SKY_CUT_TEST, which holds the mutants;
# every other build has none of it.
set(SKY_CUT_C "${CMAKE_SOURCE_DIR}/src/platform/common/sky_cut.c")
add_executable(test_sky_cut test_sky_cut.c "${SKY_CUT_C}")
target_include_directories(test_sky_cut PRIVATE "${CMAKE_SOURCE_DIR}/src/platform/common")
target_compile_definitions(test_sky_cut PRIVATE SKY_CUT_TEST=1)
target_compile_options(test_sky_cut PRIVATE ${SPYRO_HOST_FLAGS})
target_link_options(test_sky_cut PRIVATE -m32 -no-pie)
target_link_libraries(test_sky_cut PRIVATE m pthread)
add_test(NAME sky_cut COMMAND test_sky_cut)
foreach(m 1 2 3 4 5 6 7 8 10 11 12 13 14 15 16 17 18 19 20 21 22 24 25 26 27 28 29 30 31 32 33 34 35 36 37 40)
  add_test(NAME sky_cut_mutant${m} COMMAND test_sky_cut -m ${m})
endforeach()
set(SC_END ".*sky cut: [0-9]+ checks, [1-9]")
spyro_mutant_test(sky_cut_mutant1 "sky cut FAIL: shared: [1-9][0-9]* of 200000 cuts at another place${SC_END}")
spyro_mutant_test(sky_cut_mutant2 "sky cut FAIL: shared: [1-9][0-9]* of 200000 cuts at another place${SC_END}")
spyro_mutant_test(sky_cut_mutant3 "sky cut FAIL: one vertex, one place: .*${SC_END}")
spyro_mutant_test(sky_cut_mutant4 "sky cut FAIL: 8 pixels: 8.5 from the clipper's corner.*${SC_END}")
spyro_mutant_test(sky_cut_mutant5 "sky cut FAIL: past the end: a crossing the side doesn't reach.*${SC_END}")
spyro_mutant_test(sky_cut_mutant6 "sky cut FAIL: parallel: .*${SC_END}")
spyro_mutant_test(sky_cut_mutant7 "sky cut FAIL: on the line: .*${SC_END}")
spyro_mutant_test(sky_cut_mutant8 "sky cut FAIL: full: .*${SC_END}")
spyro_mutant_test(sky_cut_mutant10 "sky cut FAIL: two portals: .*${SC_END}")
spyro_mutant_test(sky_cut_mutant11 "sky cut FAIL: no portal: .*${SC_END}")
spyro_mutant_test(sky_cut_mutant12 "sky cut FAIL: threads: .*${SC_END}")
spyro_mutant_test(sky_cut_mutant13 "sky cut FAIL: split: .*${SC_END}")
spyro_mutant_test(sky_cut_mutant14 "sky cut FAIL: written over: .*${SC_END}")
spyro_mutant_test(sky_cut_mutant15 "sky cut FAIL: drawn twice: .*${SC_END}")
spyro_mutant_test(sky_cut_mutant16 "sky cut FAIL: 8 pixels: the crossing's depth .*${SC_END}")
spyro_mutant_test(sky_cut_mutant17 "sky cut FAIL: by the line: from pixel .*${SC_END}")
spyro_mutant_test(sky_cut_mutant18 "sky cut FAIL: the limit: 0 of 2 crossings just 8 pixels away taken${SC_END}")
spyro_mutant_test(sky_cut_mutant19 "sky cut FAIL: neighbours: [1-9][0-9]* of [0-9]+ corners by the clipper's pixel at another place${SC_END}")
spyro_mutant_test(sky_cut_mutant20 "sky cut FAIL: neighbours: a corner [0-9.]+ pixels off the line${SC_END}")
spyro_mutant_test(sky_cut_mutant21 "sky cut FAIL: no length: .*${SC_END}")
spyro_mutant_test(sky_cut_mutant22 "sky cut FAIL: face, a point the GTE clamped: 8 of 8.*${SC_END}")
spyro_mutant_test(sky_cut_mutant24 "sky cut FAIL: face, two sides that meet: .*${SC_END}")
spyro_mutant_test(sky_cut_mutant25 "sky cut FAIL: face, a side that ends before the border: .*${SC_END}")
spyro_mutant_test(sky_cut_mutant26 "sky cut FAIL: faces: 0 of 6, 0 of 9.*${SC_END}")
spyro_mutant_test(sky_cut_mutant27 "sky cut FAIL: face, an opening: .*${SC_END}")
spyro_mutant_test(sky_cut_mutant28 "sky cut FAIL: face, its outline open: 8 of 8.*${SC_END}")
spyro_mutant_test(sky_cut_mutant29 "sky cut FAIL: face, a fold: .* 0 faces left to the table.*${SC_END}")

spyro_mutant_test(sky_cut_mutant30 "sky cut FAIL: face area case 1${SC_END}")
spyro_mutant_test(sky_cut_mutant31 "sky cut FAIL: face area case 2${SC_END}")
spyro_mutant_test(sky_cut_mutant32 "sky cut FAIL: face endpoint case 0${SC_END}")
spyro_mutant_test(sky_cut_mutant33 "sky cut FAIL: face endpoint case 1${SC_END}")
spyro_mutant_test(sky_cut_mutant34 "sky cut FAIL: face endpoint case 3${SC_END}")
spyro_mutant_test(sky_cut_mutant35 "sky cut FAIL: face queue overflow accepted${SC_END}")
spyro_mutant_test(sky_cut_mutant36 "sky cut FAIL: face accepted too many points${SC_END}")
spyro_mutant_test(sky_cut_mutant37 "sky cut FAIL: face area case 3${SC_END}")
spyro_mutant_test(sky_cut_mutant40 "sky cut FAIL: clipped outline with 4 teeth${SC_END}")
if(NOT TARGET spyro_platform_linux32)
  return()
endif()
# As tests/terrain's test_terrain_env: the game's libraries, which refer to each other
add_executable(test_sky_cut_env test_sky_cut_env.c "${SKY_CUT_C}")
target_include_directories(test_sky_cut_env PRIVATE
  "${CMAKE_SOURCE_DIR}/src/game" "${CMAKE_SOURCE_DIR}/src/platform/common")
target_compile_definitions(test_sky_cut_env PRIVATE SKY_CUT_TEST=1)
target_link_libraries(test_sky_cut_env PRIVATE -Wl,--start-group spyro_game
  spyro_platform_linux32 spyro_platform_common -Wl,--end-group m pthread)
target_compile_options(test_sky_cut_env PRIVATE ${SPYRO_HOST_FLAGS})
target_link_options(test_sky_cut_env PRIVATE -m32 -no-pie)
add_test(NAME sky_cut_env COMMAND test_sky_cut_env)
add_test(NAME sky_cut_env_pal COMMAND test_sky_cut_env --pal 77)
add_test(NAME sky_cut_env_seed COMMAND test_sky_cut_env --seed 1)
foreach(m 3 13 16 17 19 22 23 25 26 27 28 38 39)
  add_test(NAME sky_cut_env_mutant${m} COMMAND test_sky_cut_env -m ${m})
endforeach()
spyro_mutant_test(sky_cut_env_mutant3 "sky cut env FAIL: [1-9][0-9]* sides without a neighbour.*sky cut env: FAILED")
spyro_mutant_test(sky_cut_env_mutant13 "sky cut env FAIL: [1-9][0-9]* polygons left out.*sky cut env: FAILED")
spyro_mutant_test(sky_cut_env_mutant16 "sky cut env FAIL: [1-9][0-9]* corners at another depth.*sky cut env: FAILED")
spyro_mutant_test(sky_cut_env_mutant17 "sky cut env FAIL: [1-9][0-9]* of [0-9]+ sides over 2 pixels inside.*sky cut env: FAILED")
spyro_mutant_test(sky_cut_env_mutant19 "sky cut env FAIL: [1-9][0-9]* of [0-9]+ sides over 2 pixels inside.*sky cut env: FAILED")
spyro_mutant_test(sky_cut_env_mutant22 "sky cut env FAIL: faces: [1-9][0-9]* with a point behind the eye.*sky cut env: FAILED")
spyro_mutant_test(sky_cut_env_mutant23 "sky cut env FAIL: faces: [1-9][0-9]* corners outside the outline.*sky cut env: FAILED")
spyro_mutant_test(sky_cut_env_mutant25 "sky cut env FAIL: faces: [1-9][0-9]* open more than 3 pixels.*sky cut env: FAILED")
spyro_mutant_test(sky_cut_env_mutant26 "sky cut env FAIL: faces: [1-9][0-9]* corners outside the outline.*sky cut env: FAILED")
spyro_mutant_test(sky_cut_env_mutant28 "sky cut env FAIL: faces: a thin one open .*sky cut env: FAILED")
spyro_mutant_test(sky_cut_env_mutant27 "sky cut env FAIL: faces: [1-9][0-9]* open more than 3 pixels.*sky cut env: FAILED")
spyro_mutant_test(sky_cut_env_mutant38 "sky cut env FAIL: concave outline")
spyro_mutant_test(sky_cut_env_mutant39 "sky cut env FAIL: picture corner tolerance")
