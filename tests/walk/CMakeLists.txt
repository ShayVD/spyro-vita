# The OT walk (src/platform/common/gpu_walk.c, stage 8d, D117) against
# PsyCross's, the reference library's: random packets of every GP0 kind
# through both walks (spyro --walk-check-synth; it needs no game data and
# runs nothing else). The mutants (gpu_walk.c's WALK_MUTATE) must fail.
# Only where the game links the reference walk (the arena build). COMMAND
# names the target, so ctest runs it under the toolchain's emulator (qemu-i386).
if(NOT SPYRO_NATIVE_MEM)
  set(walk_args --disc "${CMAKE_CURRENT_BINARY_DIR}/no-disc" --walk-check-synth 100000)
  add_test(NAME walk_synth COMMAND spyro ${walk_args}
    --log "${CMAKE_CURRENT_BINARY_DIR}/walk_synth.log")
  foreach(m 1 2)
    add_test(NAME walk_synth_mutant${m} COMMAND spyro ${walk_args}
      --log "${CMAKE_CURRENT_BINARY_DIR}/walk_synth_mutant${m}.log")
    set_tests_properties(walk_synth_mutant${m} PROPERTIES ENVIRONMENT WALK_MUTATE=${m})
    spyro_mutant_test(walk_synth_mutant${m} "walk check: packet [0-9]+ \\(len .*walk check: [0-9]+ packets through both walks .*, [1-9][0-9]* differ. .*\\(D117, mutant ${m}\\)")
  endforeach()
endif()

# terrain_gpu=1, 2 and 3 (#355, #357): random lists through order_table.c and
# gpu_walk.c, drawn in the walk's order and by the depth keys. _native: the
# native build's memory, where a list's 24-bit links wrap. The mutant's depth
# test ("less") must fail, and so must a walk that keys a list without any of
# the GPU's terrain (#404). No game data.
if(SPYRO_HOST STREQUAL "linux32" AND NOT SPYRO_NATIVE_MEM)
  foreach(t test_terrain_gpu test_terrain_gpu_native test_terrain_gpu_mutant test_terrain_gpu_plain_mutant)
    add_executable(${t} test_terrain_gpu.c "${CMAKE_SOURCE_DIR}/src/game/order_table.c"
      "${CMAKE_SOURCE_DIR}/src/platform/common/gpu_walk.c")
    target_include_directories(${t} PRIVATE
      "${CMAKE_SOURCE_DIR}/src/game" "${CMAKE_SOURCE_DIR}/src/platform/common"
      "${CMAKE_SOURCE_DIR}/src/compat")
    target_link_libraries(${t} PRIVATE psycross_headers)
    target_compile_options(${t} PRIVATE ${SPYRO_HOST_FLAGS})
    target_link_options(${t} PRIVATE -m32 -no-pie)
  endforeach()
  target_compile_definitions(test_terrain_gpu_native PRIVATE SPYRO_NATIVE_MEM=1)
  target_compile_definitions(test_terrain_gpu_mutant PRIVATE TERRAIN_MUTANT=1)
  target_compile_definitions(test_terrain_gpu_plain_mutant PRIVATE GPU_WALK_PLAIN_MUTANT=1)
  add_test(NAME terrain_gpu COMMAND test_terrain_gpu 400)
  add_test(NAME terrain_gpu_native COMMAND test_terrain_gpu_native 400)
  add_test(NAME terrain_gpu_mutant COMMAND test_terrain_gpu_mutant 100)
  spyro_mutant_test(terrain_gpu_mutant "terrain_gpu: [0-9]+ pixels, [1-9][0-9]* wrong .*FAILED")
  add_test(NAME terrain_gpu_plain_mutant COMMAND test_terrain_gpu_plain_mutant 100)
  spyro_mutant_test(terrain_gpu_plain_mutant "without the GPU's terrain, walk [01], alone: not mode 0's.*keyed one: [1-9][0-9]* wrong .*FAILED")
endif()
