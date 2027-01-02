# The vertex cache's generations' check (#218, vcache.c gc_check, host
# builds only): a renderer that changes an NgteProj field after a projection
# without ngte_proj_regen must be counted (gen_stale), under the renderer
# context that returns next; a new generation, or none, must not; and the
# check is off unless asked for.
# The cache alone (vcache.c from the common library) with the GTE register
# file; the test gives the platform's log.
add_executable(test_vcache_gen test_vcache_gen.c
  "${CMAKE_SOURCE_DIR}/src/game/gte_regs.c" "${CMAKE_SOURCE_DIR}/src/game/gte_ops.c")
target_link_libraries(test_vcache_gen PRIVATE spyro_platform_common m pthread)
target_include_directories(test_vcache_gen PRIVATE
  "${CMAKE_SOURCE_DIR}/src/game" "${CMAKE_SOURCE_DIR}/src/platform/common")
target_compile_options(test_vcache_gen PRIVATE ${SPYRO_HOST_FLAGS})
target_link_options(test_vcache_gen PRIVATE -m32 -no-pie)
add_test(NAME vcache_gen COMMAND test_vcache_gen)

# The core-2 helper's claim protocol (#282, docs/vcache-core2.md): a model
# of vcache.c's table, store and lz_need with three threads (game, walk,
# helper) over frames shaped like Artisans' at 60 Hz, many times; every
# projection worked out exactly once and every answer the single thread's.
# No game code: it links nothing of the game's. The mutants (one deliberate
# error each in the protocol) must fail.
add_executable(test_vcache_helper test_vcache_helper.c)
target_link_libraries(test_vcache_helper PRIVATE pthread)
target_compile_options(test_vcache_helper PRIVATE ${SPYRO_HOST_FLAGS})
target_link_options(test_vcache_helper PRIVATE -m32 -no-pie)
add_test(NAME vcache_helper_race COMMAND test_vcache_helper --iters 60)
add_test(NAME vcache_helper_race_stress COMMAND test_vcache_helper --iters 30 --stress --seed 2)
foreach(m 1 2 3)
  add_test(NAME vcache_helper_mutant${m} COMMAND test_vcache_helper --iters 6 --seed ${m})
  set_tests_properties(vcache_helper_mutant${m} PROPERTIES ENVIRONMENT VC_RACE_MUTANT=${m})
  spyro_mutant_test(vcache_helper_mutant${m} "vcache helper race: [0-9]+ worked out twice, [0-9]+ never, [0-9]+ answers different, [0-9]+ reads different.*test_vcache_helper: FAILED")
endforeach()

# #272: the same protocol in the real code. vcache.c itself, compiled here
# with VH_TEST (a delay before each of the helper's projections and its
# mutants; compiled out of every other build), driven through gte_native.h's
# RTPS, psx_vcache_frame_take/ot_done/frame_use and psx_vcache_poly by a game
# thread, a walk thread and psx_vcache_helper_loop on a third: every
# polygon's answers with vc_helper=2 and with vc_helper=1 under varied timing
# equal vc_helper=0's, and every projection is worked out exactly once.
add_executable(test_vcache_helper_real test_vcache_helper_real.c
  "${CMAKE_SOURCE_DIR}/src/platform/common/vcache.c"
  "${CMAKE_SOURCE_DIR}/src/game/gte_regs.c" "${CMAKE_SOURCE_DIR}/src/game/gte_ops.c")
target_link_libraries(test_vcache_helper_real PRIVATE spyro_platform_common m pthread)
target_include_directories(test_vcache_helper_real PRIVATE
  "${CMAKE_SOURCE_DIR}/src/game" "${CMAKE_SOURCE_DIR}/src/platform/common")
target_compile_definitions(test_vcache_helper_real PRIVATE VH_TEST=1)
target_compile_options(test_vcache_helper_real PRIVATE ${SPYRO_HOST_FLAGS})
target_link_options(test_vcache_helper_real PRIVATE -m32 -no-pie)
add_test(NAME vcache_helper_real COMMAND test_vcache_helper_real --passes 8 --frames 8)
add_test(NAME vcache_helper_real_stress COMMAND test_vcache_helper_real --passes 6 --frames 8 --stress --seed 3)
foreach(m 1 2 3)
  add_test(NAME vcache_helper_real_mutant${m} COMMAND test_vcache_helper_real --passes 2 --frames 6 --seed ${m})
  set_tests_properties(vcache_helper_real_mutant${m} PROPERTIES ENVIRONMENT VC_RACE_MUTANT=${m})
  spyro_mutant_test(vcache_helper_real_mutant${m} "vcache helper real: [0-9]+ answers different, [0-9]+ passes with projections worked out twice, [0-9]+ with some never.*test_vcache_helper_real: FAILED")
endforeach()

# ... and under ThreadSanitizer where the toolchain has it (not i686's: TSan
# needs a 64-bit target; docs/vcache-core2.md gives the native macOS run)
include(CheckCSourceCompiles)
set(CMAKE_REQUIRED_FLAGS -fsanitize=thread)
set(CMAKE_REQUIRED_LINK_OPTIONS -fsanitize=thread)
check_c_source_compiles("int main(void) { return 0; }" SPYRO_HAVE_TSAN)
unset(CMAKE_REQUIRED_FLAGS)
unset(CMAKE_REQUIRED_LINK_OPTIONS)
if(SPYRO_HAVE_TSAN)
  add_executable(test_vcache_helper_tsan test_vcache_helper.c)
  target_link_libraries(test_vcache_helper_tsan PRIVATE pthread)
  target_compile_options(test_vcache_helper_tsan PRIVATE -O1 -g -fsanitize=thread)
  target_link_options(test_vcache_helper_tsan PRIVATE -fsanitize=thread)
  add_test(NAME vcache_helper_race_tsan COMMAND test_vcache_helper_tsan --iters 20)
  set_tests_properties(vcache_helper_race_tsan PROPERTIES FAIL_REGULAR_EXPRESSION "ThreadSanitizer")
else()
  message(STATUS "test_vcache_helper: no ThreadSanitizer in this toolchain, its TSan run skipped")
endif()

# #336: a near model's vertices at the GTE's capped divide (vcache.c
# near_model), the real code again; its mutants (no cap; the capped place at
# the real depth) must fail.
add_executable(test_vcache_near test_vcache_near.c
  "${CMAKE_SOURCE_DIR}/src/platform/common/vcache.c"
  "${CMAKE_SOURCE_DIR}/src/game/gte_regs.c" "${CMAKE_SOURCE_DIR}/src/game/gte_ops.c")
target_link_libraries(test_vcache_near PRIVATE spyro_platform_common m pthread)
target_include_directories(test_vcache_near PRIVATE
  "${CMAKE_SOURCE_DIR}/src/game" "${CMAKE_SOURCE_DIR}/src/platform/common")
target_compile_definitions(test_vcache_near PRIVATE VH_TEST=1)
target_compile_options(test_vcache_near PRIVATE ${SPYRO_HOST_FLAGS})
target_link_options(test_vcache_near PRIVATE -m32 -no-pie)
add_test(NAME vcache_near COMMAND test_vcache_near)
foreach(m 4 5)
  add_test(NAME vcache_near_mutant${m} COMMAND test_vcache_near)
  set_tests_properties(vcache_near_mutant${m} PROPERTIES ENVIRONMENT VC_NEAR_MUTANT=${m})
  spyro_mutant_test(vcache_near_mutant${m} "test_vcache_near: FAILED")
endforeach()

# #357: terrain_gpu=1's CPU faces beside the GPU's (psx_vcache.h's notes): two
# points on one pixel, each drawn at its own place. The mutant leaves them on
# the whole pixel, as every other list's are.
add_executable(test_vcache_seam test_vcache_seam.c
  "${CMAKE_SOURCE_DIR}/src/platform/common/vcache.c"
  "${CMAKE_SOURCE_DIR}/src/game/gte_regs.c" "${CMAKE_SOURCE_DIR}/src/game/gte_ops.c")
target_link_libraries(test_vcache_seam PRIVATE spyro_platform_common m pthread)
target_include_directories(test_vcache_seam PRIVATE
  "${CMAKE_SOURCE_DIR}/src/game" "${CMAKE_SOURCE_DIR}/src/platform/common")
target_compile_definitions(test_vcache_seam PRIVATE VH_TEST=1)
target_compile_options(test_vcache_seam PRIVATE ${SPYRO_HOST_FLAGS})
target_link_options(test_vcache_seam PRIVATE -m32 -no-pie)
add_test(NAME vcache_seam COMMAND test_vcache_seam)
add_test(NAME vcache_seam_mutant6 COMMAND test_vcache_seam)
set_tests_properties(vcache_seam_mutant6 PROPERTIES ENVIRONMENT VC_SEAM_MUTANT=6)
spyro_mutant_test(vcache_seam_mutant6 "test_vcache_seam: FAILED")

# #375: a renderer's own corners handed to the walk (psx_vcache.h VcHand): each
# drawn at its exact place, a list walked twice the same both times, a later
# list's records and names that don't fit looked up in the table. The mutants:
# 7 a range good for ever; 8 no near rule; 9 a corner behind the eye taken as a
# place; 10 good in its own frame only; 11 the names' mark not compared;
# 12 a dropped triangle's corners left apart (a crack where it is missing);
# #376's draws of many models: 13 a model without room taken as handed over;
# 14 a square facing the screen at a near corner's capped place; 15 a draw begun
# past a full pool; 16 a two-sided triangle pinned in one order only; 17 a
# moby's record whose set was written over not counted; 18 a model handed over
# looked up in the table once another had no room;
# 19 a dropped triangle with its corners in a line left apart;
# #329's shadows and glows: 20 a near corner of theirs at the models' capped
# place; 21 a moved corner not marked as drawn at its own place; 22 their
# record whose set was written over not counted; 23 a moved corner's line not
# taken back;
# #380's lit mobys: 24 their record whose set was written over not counted;
# 25 a model's own screen offset ignored; 26 a dropped quad's second half
# pinned as if it faced the other way;
# #382's twins of a pinned vertex: 33 only the named one pinned; 34 its pixel
# not compared; 35 its place and depth not compared; 36 the twins of the draw's
# last model only;
# #387's log line: 37 a refusal for lack of entries counted as one for lack of
# pool words; 38 one for lack of ranges as one for lack of entries; 39 one for
# lack of pool words as one for lack of entries; 40 the most of a window kept in
# the next; 41 the entries of a model dropped whole left out of the most;
# #400's corners of the ground: 77 one behind the eye given a depth in front of
# it; 78 one in the eye's plane left with no depth; 79 the depth's sign read as
# the other draws', a clamped place; 80 the next draw in the ground's range
# answered as the ground's.
add_executable(test_vcache_hand test_vcache_hand.c
  "${CMAKE_SOURCE_DIR}/src/platform/common/vcache.c"
  "${CMAKE_SOURCE_DIR}/src/game/gte_regs.c" "${CMAKE_SOURCE_DIR}/src/game/gte_ops.c")
target_link_libraries(test_vcache_hand PRIVATE spyro_platform_common m pthread)
target_include_directories(test_vcache_hand PRIVATE
  "${CMAKE_SOURCE_DIR}/src/game" "${CMAKE_SOURCE_DIR}/src/platform/common")
target_compile_definitions(test_vcache_hand PRIVATE VH_TEST=1)
target_compile_options(test_vcache_hand PRIVATE ${SPYRO_HOST_FLAGS})
target_link_options(test_vcache_hand PRIVATE -m32 -no-pie)
add_test(NAME vcache_hand COMMAND test_vcache_hand)
foreach(m 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 33 34 35 36 37 38 39 40 41 77 78 79 80)
  add_test(NAME vcache_hand_mutant${m} COMMAND test_vcache_hand)
  set_tests_properties(vcache_hand_mutant${m} PROPERTIES ENVIRONMENT VC_HAND_MUTANT=${m})
  spyro_mutant_test(vcache_hand_mutant${m} "test_vcache_hand: FAILED")
endforeach()

# #381: a portal's sky from the lists its clipper keeps (psx_sky_cut.h): walked in
# place, later out of the walk's copy, and by the presenter on its own thread; and
# what isn't in the list as without them. The mutants: 66 a walk on its own thread asks
# for the list linked last by then, not its own; 67 the copy's addresses taken for the
# memory's; 68 perspective with a corner behind the eye; 69 a clamped corner's depth left
# negative; 70 the presenter's thread's answers put with the game's; 71 the presenter's
# polygons looked for in the game's lists; 72 a quad asked for too.
add_executable(test_vcache_sky test_vcache_sky.c
  "${CMAKE_SOURCE_DIR}/src/platform/common/vcache.c"
  "${CMAKE_SOURCE_DIR}/src/game/gte_regs.c" "${CMAKE_SOURCE_DIR}/src/game/gte_ops.c")
target_link_libraries(test_vcache_sky PRIVATE spyro_platform_common m pthread)
target_include_directories(test_vcache_sky PRIVATE
  "${CMAKE_SOURCE_DIR}/src/game" "${CMAKE_SOURCE_DIR}/src/platform/common")
target_compile_definitions(test_vcache_sky PRIVATE VH_TEST=1)
target_compile_options(test_vcache_sky PRIVATE ${SPYRO_HOST_FLAGS})
target_link_options(test_vcache_sky PRIVATE -m32 -no-pie)
add_test(NAME vcache_sky COMMAND test_vcache_sky)
foreach(m 66 67 68 69 70 71 72)
  add_test(NAME vcache_sky_mutant${m} COMMAND test_vcache_sky)
  set_tests_properties(vcache_sky_mutant${m} PROPERTIES ENVIRONMENT VC_SKY_MUTANT=${m})
  spyro_mutant_test(vcache_sky_mutant${m} "test_vcache_sky: FAILED")
endforeach()
# 81: another point on the pixel gives a face's corner its place (#404)
add_test(NAME vcache_sky_mutant81 COMMAND test_vcache_sky)
set_tests_properties(vcache_sky_mutant81 PROPERTIES ENVIRONMENT VC_SKY_MUTANT=81)
spyro_mutant_test(vcache_sky_mutant81 "FAIL a face: corner [0-9] at another place than its own.*test_vcache_sky: FAILED")

# #378, #379: the table out of room: a corner the grid moved in a frame whose
# order log is full (and one on a pixel with many points there, left alone), and
# a vertex whose record's probe found no free slot. The mutants: 27 the order
# read to the log's end only; 28 the overflow read for SkyDraw's polygons only;
# 31 an entry with places past the log alone keeps an earlier frame's; 32 the
# order not read again when the frame has grown since; 44 a projection in the
# overflow takes no place in the order; 45 one with no entry takes none; 46 that
# one's place names another's entry; 47 a corner on that one's key is derived;
# 43 so are all in its frame when there is no memory to note it; 48 a world polygon
# that can't derive its corner leaves it on its pixel, 49 one that can asks the
# order and not the corner's key: the edge between the two tears; 50 a corner with no
# entry moved onto the same pixel is forgotten; 51 a projection whose pixel has other
# points is taken for a corner's own; 52 a corner beside one behind the eye is moved (#266).
# #386, a grid's corner on a model's pixel: 58 taken with one other of its piece in place, 59
# with the corners in the wrong order, 60 with another point of the grid there, 61 with every
# grid's row 3 long; 62 the second of two that fit;
# 63 only a corner's last eight projections looked at; 64 one the full table had no entry for
# counts against it; 65 the moved one taken though its new pixel is such a key.
add_executable(test_vcache_full test_vcache_full.c
  "${CMAKE_SOURCE_DIR}/src/platform/common/vcache.c"
  "${CMAKE_SOURCE_DIR}/src/game/gte_regs.c" "${CMAKE_SOURCE_DIR}/src/game/gte_ops.c")
target_link_libraries(test_vcache_full PRIVATE spyro_platform_common m pthread)
target_include_directories(test_vcache_full PRIVATE
  "${CMAKE_SOURCE_DIR}/src/game" "${CMAKE_SOURCE_DIR}/src/platform/common")
target_compile_definitions(test_vcache_full PRIVATE VH_TEST=1)
target_compile_options(test_vcache_full PRIVATE ${SPYRO_HOST_FLAGS})
target_link_options(test_vcache_full PRIVATE -m32 -no-pie)
add_test(NAME vcache_full COMMAND test_vcache_full)
# #383: resolve full logs on request. Mutant 83 reuses a different selection.
add_test(NAME vcache_full_resolve COMMAND test_vcache_full)
set_tests_properties(vcache_full_resolve PROPERTIES ENVIRONMENT "VC_TEST_RESOLVE=1;VC_RESOLVE_FULL=1")
# 84 drops a repeated selection instead of copying its depths.
foreach(m 83 84)
  add_test(NAME vcache_full_mutant${m} COMMAND test_vcache_full)
  set_tests_properties(vcache_full_mutant${m} PROPERTIES ENVIRONMENT "VC_TEST_RESOLVE=1;VC_RESOLVE_FULL=1;VC_FULL_MUTANT=${m}")
  spyro_mutant_test(vcache_full_mutant${m} "test_vcache_full: FAILED")
endforeach()
# #401: the same cases with grid_corner=0, but the rule's own
add_test(NAME vcache_full_grid0 COMMAND test_vcache_full)
set_tests_properties(vcache_full_grid0 PROPERTIES ENVIRONMENT VC_FULL_GRID0=1)
foreach(m 27 28 31 32 43 44 45 46 47 48 49 50 51 52 58 59 60 61 62 63 64 65 82)
  add_test(NAME vcache_full_mutant${m} COMMAND test_vcache_full)
  set_tests_properties(vcache_full_mutant${m} PROPERTIES ENVIRONMENT VC_FULL_MUTANT=${m})
  spyro_mutant_test(vcache_full_mutant${m} "test_vcache_full: FAILED")
endforeach()
# 48's and 51's corner is the grid rule's with grid_corner=1: only without it is it theirs to place
foreach(m 48 51)
  set_tests_properties(vcache_full_mutant${m} PROPERTIES ENVIRONMENT "VC_FULL_MUTANT=${m};VC_FULL_GRID0=1")
endforeach()

# #401: grid_corner and sky_cut are on without a line, and a 0 wins, set before the cache
# starts or after; the sky's lists take memory only where they are used, and without memory
# sky_cut is off and says so. The mutants: 73 the start puts the defaults back over a value
# set; 74 the lists' memory taken though nothing is recorded; 75 the start doesn't turn
# sky_cut on; 76 the log's line says it is on without memory.
add_executable(test_vcache_rules test_vcache_rules.c
  "${CMAKE_SOURCE_DIR}/src/platform/common/vcache.c"
  "${CMAKE_SOURCE_DIR}/src/game/gte_regs.c" "${CMAKE_SOURCE_DIR}/src/game/gte_ops.c")
target_link_libraries(test_vcache_rules PRIVATE spyro_platform_common m pthread)
target_include_directories(test_vcache_rules PRIVATE
  "${CMAKE_SOURCE_DIR}/src/game" "${CMAKE_SOURCE_DIR}/src/platform/common")
target_compile_definitions(test_vcache_rules PRIVATE VH_TEST=1)
target_compile_options(test_vcache_rules PRIVATE ${SPYRO_HOST_FLAGS})
target_link_options(test_vcache_rules PRIVATE -m32 -no-pie -Wl,--wrap=calloc)
add_test(NAME vcache_rules COMMAND test_vcache_rules)
add_test(NAME vcache_stats COMMAND test_vcache_rules --stats)
add_test(NAME vcache_missed COMMAND test_vcache_rules --missed)
foreach(m 73 74 75 76)
  add_test(NAME vcache_rules_mutant${m} COMMAND test_vcache_rules)
  set_tests_properties(vcache_rules_mutant${m} PROPERTIES ENVIRONMENT VC_RULES_MUTANT=${m})
  spyro_mutant_test(vcache_rules_mutant${m} "test_vcache_rules: 10 cases, FAILED")
endforeach()
