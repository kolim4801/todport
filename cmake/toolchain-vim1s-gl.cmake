# SPDX-License-Identifier: GPL-3.0-or-later
# L0-7 VIM1S cross toolchain B — Board-SDL2 GL build: musl.cc GCC + SDL2
# built against the live board's own GL stack (libdrm/libgbm linked from the
# board sysroot, EGL/GLES2 dlopen'd at runtime), dynamic musl binary. This is
# the on-board render-gate binary: SDL_VIDEODRIVER=kmsdrm (bare KMS, needs DRM
# master) or wayland (the vim1s-console compositor) lets AUTO engage the real
# GLES2 path and the bit-exact oracle actually validates it (L0-3 gate).
#
# Environment overrides (see docs/VIM1S.md):
#   TOD_MUSL_TC              musl.cc toolchain root
#   TOD_VIM1S_WORK           L0-7 work dir (board sysroot + SDL2 prefix)
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_TRY_COMPILE_PLATFORM_VARIABLES TOD_MUSL_TC TOD_VIM1S_WORK)

if(NOT DEFINED TOD_MUSL_TC OR TOD_MUSL_TC STREQUAL "")
  set(TOD_MUSL_TC "$ENV{TOD_MUSL_TC}")
  set(TOD_MUSL_TC "$ENV{TOD_MUSL_TC}" CACHE PATH "musl.cc cross toolchain root" FORCE)
endif()
if("${TOD_MUSL_TC}" STREQUAL "")
  message(FATAL_ERROR "Set the TOD_MUSL_TC environment variable to the musl cross toolchain root")
endif()
set(TOD_MUSL_TC "${TOD_MUSL_TC}" CACHE PATH "musl.cc cross toolchain root")
set(CMAKE_C_COMPILER ${TOD_MUSL_TC}/bin/aarch64-linux-musl-gcc)

if(NOT DEFINED TOD_VIM1S_WORK OR TOD_VIM1S_WORK STREQUAL "")
  set(TOD_VIM1S_WORK "$ENV{TOD_VIM1S_WORK}")
  set(TOD_VIM1S_WORK "$ENV{TOD_VIM1S_WORK}" CACHE PATH "L0-7 work dir" FORCE)
endif()
if("${TOD_VIM1S_WORK}" STREQUAL "")
  message(FATAL_ERROR "Set the TOD_VIM1S_WORK environment variable to the work directory")
endif()
set(TOD_VIM1S_WORK "${TOD_VIM1S_WORK}" CACHE PATH "L0-7 work dir")

# SDL2 (static lib, kmsdrm+wayland+GLES2) from the work prefix; board GL
# libraries resolve from the pulled board sysroot.
set(ENV{PKG_CONFIG_LIBDIR}
    ${TOD_VIM1S_WORK}/prefix-gl/lib/pkgconfig:${TOD_VIM1S_WORK}/sysroot-board/usr/lib/pkgconfig)
set(ENV{PKG_CONFIG_PATH} "")

set(CMAKE_FIND_ROOT_PATH ${TOD_MUSL_TC}/aarch64-linux-musl)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)

# Dynamic musl link: libdrm/libgbm (SDL2 kmsdrm) plus libgbm's own closure
# (libexpat, libwayland-client) are the DT_NEEDED set besides libc — all in
# the board's /usr/lib. EGL/GLES2 are dlopen'd by SDL. These must follow
# libSDL2.a on the link line (sdl2.pc carries them only in Libs.private).
# --allow-shlib-undefined: the pulled sysroot carries only the direct GL libs;
# libgbm's deeper closure (libexpat, libwayland-client -> libffi) stays on the
# board and is resolved by its own loader at runtime.
set(CMAKE_EXE_LINKER_FLAGS_INIT "-L${TOD_VIM1S_WORK}/prefix-gl/lib -L${TOD_VIM1S_WORK}/sysroot-board/usr/lib -Wl,--allow-shlib-undefined")
set(CMAKE_C_STANDARD_LIBRARIES_INIT "-ldrm -lgbm -lexpat -lwayland-client -lwayland-cursor -lwayland-egl -lxkbcommon -lm")
