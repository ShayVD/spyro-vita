# The global audit expects ELF symbol names and GNU nm output.
if(NOT SPYRO_HOST STREQUAL "macos")
  # Save states (decisions D51): every game global outside the arena is saved
  # or known not to change (tools/savestate_globals.py).
  add_test(NAME savestate_globals
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/savestate_globals.py"
      --nm "${CMAKE_NM}" --bin "$<TARGET_FILE:spyro>"
      "$<TARGET_OBJECTS:spyro_game_main>" "$<TARGET_OBJECTS:spyro_game_ovl>"
      "$<TARGET_OBJECTS:spyro_game_m2c>" "$<TARGET_OBJECTS:spyro_game_port>"
      ${T60_GAME_SRCS} # the 60 Hz rules' object (D130)
    COMMAND_EXPAND_LISTS)
endif()

if(SPYRO_HOST MATCHES "^(linux64|linuxa64|macos)$" AND
   EXISTS "${CMAKE_SOURCE_DIR}/disc/files/manifest.json" AND
   EXISTS "${CMAKE_SOURCE_DIR}/disc/files/SCUS_942.28")
  add_test(NAME savestate_overlay
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/overlay.py" "$<TARGET_FILE:spyro>")
  set_tests_properties(savestate_overlay PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
endif()
