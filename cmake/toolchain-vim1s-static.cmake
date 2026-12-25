# SPDX-License-Identifier: GPL-3.0-or-later
# L0-7 VIM1S cross toolchain A — static musl (family bring-up path, isleforge
# docs/VIM1S.md §4.1): musl.cc GCC + a static SDL2 (dummy video/audio +
# software renderer), everything linked -static. One binary that runs as-is on
# the board's Buildroot/musl image, under qemu-aarch64, and in the VIM1S-class
# cgroup cross-ctest (CMAKE_CROSSCOMPILING_EMULATOR prefixes every ctest
# binary). GL paths are deliberately absent here — the GL gate is toolchain B
# (toolchain-vim1s-gl.cmake).
#
# Environment overrides (see docs/VIM1S.md):
#   TOD_MUSL_TC              musl.cc toolchain root
#   TOD_SDL2_STATIC_PREFIX   static SDL2 install prefix (lib/libSDL2.a)
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_TRY_COMPILE_PLATFORM_VARIABLES TOD_MUSL_TC TOD_SDL2_STATIC_PREFIX)

if(NOT DEFINED TOD_MUSL_TC OR TOD_MUSL_TC STREQUAL "")
  set(TOD_MUSL_TC "$ENV{TOD_MUSL_TC}")
  set(TOD_MUSL_TC "$ENV{TOD_MUSL_TC}" CACHE PATH "musl.cc cross toolchain root" FORCE)
endif()
if("${TOD_MUSL_TC}" STREQUAL "")
  message(FATAL_ERROR "Set the TOD_MUSL_TC environment variable to the musl cross toolchain root")
endif()
set(TOD_MUSL_TC "${TOD_MUSL_TC}" CACHE PATH "musl.cc cross toolchain root")
set(CMAKE_C_COMPILER ${TOD_MUSL_TC}/bin/aarch64-linux-musl-gcc)

if(NOT DEFINED TOD_SDL2_STATIC_PREFIX OR TOD_SDL2_STATIC_PREFIX STREQUAL "")
  set(TOD_SDL2_STATIC_PREFIX "$ENV{TOD_SDL2_STATIC_PREFIX}")
  set(TOD_SDL2_STATIC_PREFIX "$ENV{TOD_SDL2_STATIC_PREFIX}" CACHE PATH "static SDL2 prefix" FORCE)
endif()
if("${TOD_SDL2_STATIC_PREFIX}" STREQUAL "")
  message(FATAL_ERROR "Set the TOD_SDL2_STATIC_PREFIX environment variable to the static SDL2 prefix")
endif()
set(TOD_SDL2_STATIC_PREFIX "${TOD_SDL2_STATIC_PREFIX}" CACHE PATH "static SDL2 prefix")

# Resolve SDL2 through pkg-config against the static prefix only — never the
# host's x86_64 sdl2.pc. (The tod top-level CMake falls back to pkg-config.)
set(ENV{PKG_CONFIG_LIBDIR} ${TOD_SDL2_STATIC_PREFIX}/lib/pkgconfig)
set(ENV{PKG_CONFIG_PATH} "")

set(CMAKE_FIND_ROOT_PATH ${TOD_MUSL_TC}/aarch64-linux-musl)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)

# Fully static binary; musl keeps math/pthread/dlopen in libc, libm.a is a
# provided stub — -lm stays for toolchains that split it.
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static -L${TOD_SDL2_STATIC_PREFIX}/lib")
set(CMAKE_C_STANDARD_LIBRARIES_INIT "-lm")

# Cross-ctest: every test target is run through user-mode qemu on the host
# (wrapped in the VIM1S-class cgroup, tools/vim1s-build.sh run-qemu).
set(CMAKE_CROSSCOMPILING_EMULATOR "/usr/bin/qemu-aarch64" CACHE STRING
    "qemu user-mode emulator prefixing ctest binaries")
