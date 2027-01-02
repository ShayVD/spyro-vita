# libcd over files and the minimal libspu (src/platform/common, docs/porting-plan.md §6).
# The CD cases need the extracted disc; they skip (exit 77) when it is missing.
# The image cases (D60) need the user's dump in disc/image as well.
add_executable(test_cd test_cd.c)
target_link_libraries(test_cd PRIVATE spyro_platform_common)
target_compile_options(test_cd PRIVATE -m32 -O1 -g ${SPYRO_GUARD_FLAGS})
target_link_options(test_cd PRIVATE -m32 -no-pie)
add_test(NAME cd COMMAND test_cd "${CMAKE_SOURCE_DIR}/disc/files" "${CMAKE_SOURCE_DIR}/disc/image"
  "${CMAKE_CURRENT_BINARY_DIR}/disc-verified.txt")
set_tests_properties(cd PROPERTIES SKIP_RETURN_CODE 77)
# #417 was seen with SCES-01438 in BIN/CUE format. Its WAD starts at a different LBA.
add_test(NAME cd_async_pal COMMAND test_cd --async-pal "${CMAKE_SOURCE_DIR}/disc/files-pal"
  "${CMAKE_SOURCE_DIR}/disc/image-pal")
set_tests_properties(cd_async_pal PROPERTIES SKIP_RETURN_CODE 77)
add_test(NAME cd_vita_policy COMMAND test_cd --vita-policy)
