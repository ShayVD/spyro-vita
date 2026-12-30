# 32-bit Linux host debug build: headless, deterministic virtual vblanks,
# software renderer for the GR_* layer, PNG screenshots.
file(GLOB LINUX32_SRCS CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/*.c" "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")

# Platform layer without the game, so tests can link it too.
list(FILTER LINUX32_SRCS EXCLUDE REGEX "/main\\.c$")
add_library(spyro_platform_linux32 STATIC ${LINUX32_SRCS})
target_include_directories(spyro_platform_linux32 PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/src/platform/common")
target_include_directories(spyro_platform_linux32 PRIVATE
  "${CMAKE_SOURCE_DIR}/src/game") # present.h only
target_link_libraries(spyro_platform_linux32 PUBLIC spyro_platform_common)
target_compile_options(spyro_platform_linux32 PRIVATE ${SPYRO_HOST_FLAGS})
if(SPYRO_HOST STREQUAL "linux32")
  # With terrain_gpu=1 gpu_soft.c draws the ground in float, pixel by pixel
  # (soft_tri). The i686 default is the x87 unit, which qemu-i386 works out in
  # software: the sweep's owner rows (tests/sweep) were on their way to over
  # three hours, from 17 minutes. That work alone runs 2 to 3.6 times faster there with SSE
  # (#404). Use the same precision for the vertex stage as the Vita and
  # tests/terrain. x87 intermediates there change the interpolated colours
  # even when soft_tri itself already uses SSE (#410).
  set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/gpu_soft.c" PROPERTIES
    COMPILE_OPTIONS "-msse2;-mfpmath=sse")
  set_source_files_properties("${CMAKE_SOURCE_DIR}/src/platform/common/terrain_mesh.c"
    TARGET_DIRECTORY spyro_platform_common PROPERTIES COMPILE_OPTIONS "-msse2;-mfpmath=sse")
endif()

add_executable(spyro main.c)
target_link_libraries(spyro PRIVATE spyro_game spyro_platform_linux32
  spyro_platform_common m pthread)
target_include_directories(spyro PRIVATE "${CMAKE_SOURCE_DIR}/src/game")
target_compile_options(spyro PRIVATE ${SPYRO_HOST_FLAGS})
target_link_options(spyro PRIVATE ${SPYRO_LINK_FLAGS}) # -m32 -no-pie; linux64: -static -no-pie
if(APPLE)
  # macOS (D250 O4): ld64 has no --wrap (prof_draw.c is a stub there); the
  # renderers' hand C, reached only through linux32's wrappers elsewhere, is
  # pulled in by name
  foreach(f func_80050BD0 func_800258F0 func_8001F158 func_8001F798 func_800208FC func_80020F34
            func_80022A2C func_80023AC4 func_80059F8C func_80059A48 func_80058D64 func_8004EBA8)
    target_link_options(spyro PRIVATE "-Wl,-u,_${f}")
  endforeach()
else()
  # --prof-draw (prof_draw.c): the renderers GamestateDraw calls, timed
  target_link_options(spyro PRIVATE
    -Wl,--wrap=GamestateUpdate,--wrap=func_800258F0,--wrap=func_8001F158
    -Wl,--wrap=func_8001F798,--wrap=func_800208FC,--wrap=func_80020F34
    -Wl,--wrap=func_80022A2C,--wrap=func_80023AC4,--wrap=func_80059F8C
    -Wl,--wrap=func_80059A48,--wrap=func_80058D64,--wrap=func_80058BA8
    -Wl,--wrap=func_800573C8,--wrap=func_80050BD0,--wrap=func_8004EBA8
    # The cyclorama set-up's hand C (cyclorama_hand.c, D94) is reached only
    # through its wrapper, from a library linked after the game's: pull it in.
    -Wl,--undefined=func_80050BD0)
  if(SPYRO_NATIVE_MEM)
    # Without the mips2c units (D100) the renderers' hand C is reached only
    # through these wrappers too.
    target_link_options(spyro PRIVATE
      -Wl,--undefined=func_800258F0,--undefined=func_8001F158,--undefined=func_8001F798
      -Wl,--undefined=func_800208FC,--undefined=func_80020F34,--undefined=func_80022A2C
      -Wl,--undefined=func_80023AC4,--undefined=func_80059F8C,--undefined=func_80059A48
      -Wl,--undefined=func_80058D64,--undefined=func_8004EBA8)
  endif()
endif()
if(SPYRO_LOW_IMAGE)
  # linux64 (D174): main() is low_image.c's, which checks the low image and
  # runs this one on the game thread, on a stack in the image.
  set_source_files_properties(main.c PROPERTIES COMPILE_DEFINITIONS main=spyro_host_main)
endif()
