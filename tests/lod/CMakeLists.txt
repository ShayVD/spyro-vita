# The longer draw distance (src/game/lod.c, D49).
#  - lod_balloon_load: the load rule (D283). Route B (new game, the tour to
#    Peace Keepers, its balloonist to Magic Crafters) at --draw-distance 4:
#    the balloon ride draws while LoadLevel loads the next homeworld, and
#    every one of those draws must be at 1x (load_check.sh). Without the rule
#    the longer box drew mobys whose faces the CD was still reading, which
#    crashed the owner's Vita (logs/hw-crash-balloon-1032).
#  - lod_balloon_load_mutant: the same run with the rule off
#    (--lod-no-load-rule), which the check must catch.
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
