# Stage 7e (decisions D125): the presenter's draw (src/game/pres/).
#  - pres_link: from GamestateDraw_pres, every name the presenter's object
#    reaches outside itself is its own (context, snapshot, renderers), read
#    only, its output (none since 7f, D126), or a game function that names no
#    writable data (link_check.py), so the presenter writes nothing of the
#    game's by name.
#  - pres_demo: the attract demo to vblank 5,000 with --interp --pres-check:
#    every in-between frame in play the same from the presenter as from
#    D30's pass, record for record.
#  - pres_border: the letterbox bars' height in the in-between frame
#    (present_border.h, #335) lies between the two ticks'; pres_border_mutant
#    (the presenter's step from the last tick's height, as before) must fail.
#  - pres_blend: the other rules of the in-between frame, each alone
#    (pres/pres_blend.h, #353): the camera after an undrawn update, line
#    particles, the credits' letters, a reversal with a new pose;
#    pres_blend_mutant_1..4 put one back each and must fail.
add_executable(test_border test_border.c)
target_include_directories(test_border PRIVATE "${CMAKE_SOURCE_DIR}/src/game")
add_test(NAME pres_border COMMAND test_border)
add_executable(test_border_mutant test_border.c)
target_include_directories(test_border_mutant PRIVATE "${CMAKE_SOURCE_DIR}/src/game")
target_compile_definitions(test_border_mutant PRIVATE BORDER_MUTANT)
add_test(NAME pres_border_mutant COMMAND test_border_mutant)
spyro_mutant_test(pres_border_mutant "border: [0-9]+ cases, 0 strictly between, [1-9][0-9]* bad")
add_executable(test_blend test_blend.c)
target_include_directories(test_blend PRIVATE "${CMAKE_SOURCE_DIR}/src/game")
add_test(NAME pres_blend COMMAND test_blend)
foreach(m 1 2 3 4)
  add_executable(test_blend_mutant_${m} test_blend.c)
  target_include_directories(test_blend_mutant_${m} PRIVATE "${CMAKE_SOURCE_DIR}/src/game")
  target_compile_definitions(test_blend_mutant_${m} PRIVATE BLEND_MUTANT=${m})
  add_test(NAME pres_blend_mutant_${m} COMMAND test_blend_mutant_${m})
  spyro_mutant_test(pres_blend_mutant_${m} "blend: [0-9]+ checks, [1-9][0-9]* bad")
endforeach()
if(NOT TARGET spyro_pres_decomp)
  return()
endif()
# Python by its path: ctest runs an imported executable target under the
# cross-compiling emulator (qemu-i386)
add_test(NAME pres_link
         COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/link_check.py" "${CMAKE_OBJDUMP}" "${CMAKE_NM}"
                 "${CMAKE_BINARY_DIR}/pres_draw.o" "$<TARGET_OBJECTS:spyro_game_port>"
                 "$<TARGET_OBJECTS:spyro_platform_common>" "$<TARGET_OBJECTS:spyro_game_main>")
if(TARGET spyro AND EXISTS "${CMAKE_SOURCE_DIR}/disc/files/manifest.json")
  add_test(NAME pres_demo
           COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/demo_check.sh" "$<TARGET_FILE:spyro>" "${CMAKE_SOURCE_DIR}/disc/files"
                   "${CMAKE_BINARY_DIR}/pres_demo")
endif()
