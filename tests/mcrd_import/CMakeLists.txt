# Memory-card import (src/platform/common/mcrd_import.c, issue #337): cards the
# test makes itself (no save data in Git) as a raw .mcr, DexDrive .gme, VGS
# .mem and a signed PS1 Classics .vmp, each imported through libmcrd.c into a
# card folder and read back as the title screen reads it; bad headers, a bad
# signature, a damaged directory or save, and an existing save are refused.
# The .vmp signature is checked against a known answer computed apart from
# this code (Python's hashlib and OpenSSL's AES-128-ECB).
#   mcrd_import         the checks; passes
#   mcrd_import_mutant  the importer built with the signature not compared:
#                       passes only when the check catches it
foreach(t test_mcrd_import test_mcrd_import_mutant)
  add_executable(${t} test_mcrd_import.c)
  target_link_libraries(${t} PRIVATE spyro_platform_common)
  target_compile_options(${t} PRIVATE -m32 -O1 -g ${SPYRO_GUARD_FLAGS})
  target_link_options(${t} PRIVATE -m32 -no-pie)
endforeach()
# the mutant's own copy of the importer, which the archive's then isn't pulled for
target_sources(test_mcrd_import_mutant PRIVATE "${CMAKE_SOURCE_DIR}/src/platform/common/mcrd_import.c")
target_compile_definitions(test_mcrd_import_mutant PRIVATE PSX_MCRD_IMPORT_MUTANT=1)
add_test(NAME mcrd_import COMMAND test_mcrd_import "${CMAKE_CURRENT_BINARY_DIR}/work")
add_test(NAME mcrd_import_mutant COMMAND test_mcrd_import_mutant "${CMAKE_CURRENT_BINARY_DIR}/work-mutant")
spyro_mutant_test(mcrd_import_mutant "vmp, a signature byte changed: want -2 \\(PSX_IMP_MAC\\) got 0.*test_mcrd_import: FAILED")
