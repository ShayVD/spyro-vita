# PS Vita build (decisions D4, D7, D25, D26): the same game and
# src/platform/common as linux32, plus the Vita platform layer here; packed
# as a VPK.
#   cmake -S . -B build/vita -G Ninja -DSPYRO_HOST=vita \
#       -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake
#   cmake --build build/vita      -> build/vita/spyro-vita.vpk
# Packed by Encore's vpk_add_app (third_party/encore/targets/vita/cmake/
# VpkApp.cmake): the toolchain file above sets the vita-* tools it runs.
set(ENCORE_VITA "${CMAKE_SOURCE_DIR}/third_party/encore/targets/vita")
include("${ENCORE_VITA}/cmake/VpkApp.cmake")

set(VITA_APP_NAME "Spyro Vita")
set(VITA_TITLEID "SPYV00001")
include("${CMAKE_SOURCE_DIR}/cmake/version.cmake")
set(VITA_VERSION "${SPYRO_APP_VER}")
# vpk_add_app always sets ATTRIBUTE2=12, the extended memory for the app (D7).
# SPYRO_UNSAFE, off by default: spyro-vita.vpk stays a safe app (CI builds the
# ON variant beside it as spyro-vita-unsafe.vpk, and a release has both, D161). A safe
# app plays the PlayStation Store's PS1 Classic of the game (the digital copy,
# D157) when the player copies its EBOOT.PBP into ux0:data/spyro. ON builds an
# unsafe app (vita-make-fself without -s; the kit's UNSAFE), which the player
# must have enabled in HENkaku's settings, and which also looks for the copy
# where the Store installed it, in ux0:pspemu (cdimage.c's scan, switched on
# from main.c under this definition).
option(SPYRO_UNSAFE "Unsafe app: also reads the PSP emulator's folders for the digital copy (D157)" OFF)
if(SPYRO_UNSAFE)
  set(VPK_UNSAFE UNSAFE)
else()
  set(VPK_UNSAFE "")
endif()

# The native Vita build compiles no PsyCross code, only its headers (stage
# 8e, D118). The moved arena's mips2c units (D116) link the reference
# library: PsyX_render.h types TextureID only for its GL renderers, and
# cmake/psycross.cmake gives it no -O (the linux32 debug build runs it at -O0,
# and its pictures are the reference), so optimise it here (no x87 excess
# precision on ARM).
if(TARGET psycross_ref)
  target_compile_definitions(psycross_ref PRIVATE RENDERER_OGL)
  target_compile_options(psycross_ref PRIVATE ${SPYRO_OPT_FLAGS})
endif()

file(GLOB VITA_SRCS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.c")
# The software rasterizer and display-rect reader are linux32's (D26). The
# rasterizer's GR_* names get a soft_ prefix: gpu.c picks it or the GPU
# renderer (gpu_gl.c) at run time (D35).
set(LINUX32_DIR "${CMAKE_SOURCE_DIR}/src/platform/linux32")
set_source_files_properties("${LINUX32_DIR}/gpu_soft.c" PROPERTIES
  COMPILE_OPTIONS "-include;${CMAKE_CURRENT_SOURCE_DIR}/gpu_soft_names.h")
add_executable(spyro_vita ${VITA_SRCS}
  "${LINUX32_DIR}/gpu_soft.c" "${LINUX32_DIR}/png.c"
  # Encore's Vita modules (third_party/encore/targets/vita/runtime, vendored):
  # the sound port and its thread (audio.c, D107), the touch panels (the
  # backend's enc_touch_read reads them; pad.c's tap judge, D109) and the work
  # counters' lines (perfcount.c, D165)
  "${ENCORE_VITA}/runtime/audioout/vpk_audio_out.c"
  "${ENCORE_VITA}/runtime/touch/vpk_touch.c"
  "${ENCORE_VITA}/runtime/perfcount/vpk_perfcount.c")
if(SPYRO_UNSAFE)
  target_compile_definitions(spyro_vita PRIVATE SPYRO_UNSAFE=1)
endif()
# Encore's platform interface on the Vita (#251): its Vita backend
# (enc_vita.c) and the core files it calls, as encore_vita with plain flags,
# as Encore's own build_conformance.sh builds it (the PC's encore_pc, D247).
# So far the game takes its video from it, in GLES mode (#283: video.c,
# gpu_gl.c), its input (#284: pad.c, enc_pad_read and enc_touch_read) and
# its vblank timing (#286: vblank.c, enc_vblank_count and enc_vblank_wait;
# vpk_vcount's include stays for vblank.c's vcount_test and its fallback
# when the interface didn't start). enc_co.c isn't built (coroutines:
# unused, and its ucontext isn't vendored). The backend logs through three vpk_log calls that video.c
# implements into the game's own log; their header is Encore's
# targets/vita/runtime/log/vpk_log.h once that is vendored, until then the
# same three declarations written here.
set(ENCORE_CORE "${CMAKE_SOURCE_DIR}/third_party/encore/core")
set(ENC_VITA_LOG "${ENCORE_VITA}/runtime/log")
if(NOT EXISTS "${ENC_VITA_LOG}/vpk_log.h")
  set(ENC_VITA_LOG "${CMAKE_CURRENT_BINARY_DIR}/encore_log")
  file(CONFIGURE OUTPUT "${ENC_VITA_LOG}/vpk_log.h" @ONLY CONTENT [=[
/* Written by src/platform/vita/CMakeLists.txt: the calls of Encore's
 * targets/vita/runtime/log/vpk_log.h that enc_vita.c makes (that directory
 * isn't vendored yet), with its signatures. src/platform/vita/video.c
 * defines them. */
#ifndef VPK_LOG_H
#define VPK_LOG_H
int vpk_log_open(const char *path, const char *first_line);
void vpk_log_write(const void *buf, int n);
int vpk_log_flush(void);
#endif
]=])
endif()
add_library(encore_vita STATIC
  "${ENCORE_VITA}/encore/enc_vita.c"
  "${ENCORE_CORE}/src/enc_common.c"
  "${ENCORE_CORE}/src/enc_event.c"
  "${ENCORE_CORE}/src/enc_blit.c")
target_include_directories(encore_vita PUBLIC "${ENCORE_CORE}/include" "${ENC_VITA_LOG}"
  PRIVATE "${ENCORE_VITA}/runtime/audioout" "${ENCORE_VITA}/runtime/touch"
  "${ENCORE_VITA}/runtime/vcount")
target_compile_options(encore_vita PRIVATE -std=gnu99 -O2 -Wall -Wextra -Wno-unused-parameter)
target_include_directories(spyro_vita PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}"
  "${CMAKE_SOURCE_DIR}/src/platform/common" "${LINUX32_DIR}"
  "${ENCORE_VITA}/runtime/vcount" "${ENCORE_VITA}/runtime/touch")
target_compile_options(spyro_vita PRIVATE ${SPYRO_OPT_FLAGS} ${SPYRO_GUARD_FLAGS}
  -Wall -Wno-unused-function)
# Link list from duke-nukem-advance-tc-vita's Common.mak (D7): vitasdk's SDL2
# and the vitaGL stack for the GPU renderer (D35); Encore's backend before
# the stubs it calls.
target_link_libraries(spyro_vita PRIVATE spyro_game spyro_platform_common encore_vita
  SDL2 vitaGL vitashark SceShaccCgExt mathneon taihen_stub SceShaccCg_stub
  SceDisplay_stub SceCtrl_stub SceAudio_stub SceAudioIn_stub SceSysmodule_stub
  SceGxm_stub SceCommonDialog_stub SceAppMgr_stub SceAppUtil_stub SceTouch_stub
  SceHid_stub SceMotion_stub ScePower_stub SceProcessmgr_stub SceIme_stub
  SceKernelDmacMgr_stub SceIofilemgr_stub SceLibKernel_stub stdc++ pthread m)
# gpu_gl.c's shader cache (#201) keys its binaries on the vitaGL and vitashark
# libraries linked: their SHA-1 here, and a new library re-runs CMake.
set(SPYRO_VGL_ID "")
foreach(lib vitaGL vitashark)
  find_library(SPYRO_LIB_${lib} ${lib})
  if(SPYRO_LIB_${lib})
    file(SHA1 "${SPYRO_LIB_${lib}}" sha)
    string(SUBSTRING "${sha}" 0 16 sha)
    string(APPEND SPYRO_VGL_ID "${lib}-${sha};")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${SPYRO_LIB_${lib}}")
  endif()
endforeach()
string(REPLACE ";" " " SPYRO_VGL_ID "${SPYRO_VGL_ID}")
string(STRIP "${SPYRO_VGL_ID}" SPYRO_VGL_ID)
set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/gpu_gl.c" PROPERTIES
  COMPILE_DEFINITIONS "SPYRO_VGL_ID=\"${SPYRO_VGL_ID}\"")
message(STATUS "shader cache key: ${SPYRO_VGL_ID}")
target_link_options(spyro_vita PRIVATE -Wl,-q
  # vita-elf-create appends its SCE data (~3 KB) after the text segment, and
  # the data segment starts at the next 64 KiB boundary: keep 16 KiB free
  # there (vitasdk's linker script reads __sce_headroom), or a build whose
  # text ends just below a boundary fails "segment 1 overlaps" (D32).
  -Wl,--defsym=__sce_headroom=0x4000
  # prof_draw.c times the update and the renderers (the "draw" lines)
  -Wl,--wrap=GamestateUpdate,--wrap=func_800258F0,--wrap=func_8001F158
  -Wl,--wrap=func_8001F798,--wrap=func_800208FC,--wrap=func_80020F34
  -Wl,--wrap=func_80022A2C,--wrap=func_80023AC4,--wrap=func_80059F8C
  -Wl,--wrap=func_80059A48,--wrap=func_80058D64,--wrap=func_80058BA8
  -Wl,--wrap=func_800573C8,--wrap=func_80050BD0,--wrap=func_8004EBA8
  # prof.c times these (the "time" lines in spyro.log)
  -Wl,--wrap=DrawOTag,--wrap=DrawPrim,--wrap=GR_DrawTriangles
  -Wl,--wrap=GR_CopyVRAM,--wrap=GR_ClearVRAM,--wrap=GR_ReadVRAM
  # mixer.c: XA events go to the mixer thread, SPU RAM writes wait for it (D37)
  -Wl,--wrap=psx_xa_sector,--wrap=psx_xa_reset,--wrap=SpuWrite,--wrap=SpuInit
  # vitaGL must set GXM up as for a game, in Vita3K too (gpu_gl.c)
  -Wl,--wrap=sceAppMgrGetBudgetInfo
  # gpu_meter.c: each GXM scene's fence and submit time (D75)
  -Wl,--wrap=sceGxmEndScene,--wrap=sceGxmBeginScene,--wrap=sceKernelExitProcess)
# With 60 Hz logic the update is GamestateUpdate_60 (tick60.c, the update
# path built again: cmake/tick60.cmake), which the GamestateUpdate wrap
# never sees: prof_draw.c times it too, as the same "update" (#223). Only
# where the 60 Hz path is built (not with the moved arena).
if(SPYRO_TICK60)
  target_link_options(spyro_vita PRIVATE -Wl,--wrap=GamestateUpdate_60)
  set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/prof_draw.c" PROPERTIES
    COMPILE_DEFINITIONS "SPYRO_PROF_TICK60=1")
endif()

# Bubble icon and LiveArea (decisions D55): original art drawn by
# tools/vita/make_livearea.py at build time, checked for the Vita's PNG rules
# (8-bit indexed, these sizes) by Encore's livearea_png.py before it's
# packed.
# The art in SPYRO_LIVEAREA_DIR is converted (D59): disc/livearea (gitignored,
# tools/vita/livearea_local.sh) when it's there, else assets/livearea, the
# official art committed at the owner's decision (not under MIT; see its
# README), by livearea_png.py's `from`. With neither, make_livearea.py draws
# D55's original art.
if(EXISTS "${CMAKE_SOURCE_DIR}/disc/livearea/bg.png")
  set(la_default "${CMAKE_SOURCE_DIR}/disc/livearea")
else()
  set(la_default "${CMAKE_SOURCE_DIR}/assets/livearea")
endif()
set(SPYRO_LIVEAREA_DIR "${la_default}" CACHE PATH
  "LiveArea art (icon0.png, bg.png, startup.png)")
set(LA_DIR "${CMAKE_CURRENT_BINARY_DIR}/livearea")
set(LA_PNGS "${LA_DIR}/icon0.png" "${LA_DIR}/bg.png" "${LA_DIR}/startup.png")
set(LA_LOCAL "${SPYRO_LIVEAREA_DIR}/icon0.png" "${SPYRO_LIVEAREA_DIR}/bg.png"
  "${SPYRO_LIVEAREA_DIR}/startup.png")
set(LA_PNG "${ENCORE_VITA}/tools/livearea_png.py")
set(LA_MAKE "${CMAKE_SOURCE_DIR}/tools/vita/make_livearea.py")
set(LA_ARGS "${LA_MAKE}" "${LA_DIR}")
set(LA_DEPS "")
set(la_have_local ON)
foreach(f ${LA_LOCAL})
  if(NOT EXISTS "${f}")
    set(la_have_local OFF)
  endif()
endforeach()
if(la_have_local)
  message(STATUS "LiveArea: art from ${SPYRO_LIVEAREA_DIR}")
  set(LA_ARGS "${LA_PNG}" from "${SPYRO_LIVEAREA_DIR}" "${LA_DIR}")
  set(LA_DEPS ${LA_LOCAL})
endif()
add_custom_command(OUTPUT ${LA_PNGS}
  COMMAND Python3::Interpreter ${LA_ARGS}
  COMMAND Python3::Interpreter "${LA_PNG}" check
    "${LA_DIR}/icon0.png" 128x128 "${LA_DIR}/bg.png" 840x500 "${LA_DIR}/startup.png" 280x158
  DEPENDS "${LA_MAKE}" "${LA_PNG}" ${LA_DEPS}
  COMMENT "LiveArea art")
add_custom_target(spyro_vita_livearea DEPENDS ${LA_PNGS})
set(LA_SRC "${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/livearea/contents")
# The licences travel with the binary (MIT, BSD, Apache and the LGPL ask for
# it; THIRD_PARTY_NOTICES.md, decisions D56).
set(VPK_LICENSES "${CMAKE_SOURCE_DIR}/LICENSE" licenses/LICENSE
  "${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" licenses/THIRD_PARTY_NOTICES.md)
file(GLOB license_texts CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/licenses/*.txt")
foreach(f ${license_texts})
  get_filename_component(n "${f}" NAME)
  list(APPEND VPK_LICENSES "${f}" "licenses/${n}")
endforeach()

# Also refuses a link without _newlib_heap_size_user / sceUserMainThreadStackSize
# (main.c). The VPK lands at the top of the build tree: build/vita/spyro-vita.vpk.
vpk_add_app(spyro_vita VPK "${CMAKE_BINARY_DIR}/spyro-vita.vpk" ${VPK_UNSAFE}
  TITLE_ID ${VITA_TITLEID} VERSION ${VITA_VERSION} NAME "${VITA_APP_NAME}"
  FILE "${LA_DIR}/icon0.png" sce_sys/icon0.png
       "${LA_DIR}/bg.png" sce_sys/livearea/contents/bg.png
       "${LA_DIR}/startup.png" sce_sys/livearea/contents/startup.png
       "${LA_SRC}/template.xml" sce_sys/livearea/contents/template.xml
       "${CMAKE_SOURCE_DIR}/README.md" README.md
       ${VPK_LICENSES}
  DEPENDS spyro_vita_livearea)
