# drawpath: the draw-path test of #367 (README.md). A project of its own, not part of the port's build:
#   cmake -S tools/vita/drawpath -B build/drawpath -G Ninja \
#     -DCMAKE_TOOLCHAIN_FILE=/usr/local/vitasdk/share/vita.toolchain.cmake
#   cmake --build build/drawpath        # build/drawpath/drawpath.vpk
cmake_minimum_required(VERSION 3.16)
project(drawpath C CXX)
include("${VITASDK}/share/vita.cmake" REQUIRED)
add_executable(drawpath main.c)
target_compile_options(drawpath PRIVATE -O2 -Wall)
target_link_options(drawpath PRIVATE -Wl,-q -Wl,--wrap=sceAppMgrGetBudgetInfo)
target_link_libraries(drawpath PRIVATE vitaGL vitashark SceShaccCgExt mathneon taihen_stub
  SceShaccCg_stub SceDisplay_stub SceCtrl_stub SceSysmodule_stub SceGxm_stub SceCommonDialog_stub
  SceAppMgr_stub SceAppUtil_stub SceTouch_stub SceIme_stub ScePower_stub SceProcessmgr_stub
  SceKernelDmacMgr_stub SceIofilemgr_stub SceLibKernel_stub stdc++ pthread m)
vita_create_self(eboot.bin drawpath)
vita_create_vpk(drawpath.vpk SPYT00367 eboot.bin VERSION 01.00 NAME "Spyro drawpath test")
