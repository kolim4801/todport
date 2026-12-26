# SPDX-License-Identifier: GPL-3.0-or-later
# throne-of-darkness port build: C11, CMake + Ninja, family warn level.
# The src/ tree mirrors ARCHITECTURE.md 1:1 — one static lib per component.
cmake_minimum_required(VERSION 3.20)
project(todport VERSION 1.0.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(TOD_SANITIZE "ASan+UBSan" OFF)
find_package(Threads REQUIRED)
include(CheckSymbolExists)
set(CMAKE_REQUIRED_LIBRARIES Threads::Threads)
check_symbol_exists(mtx_init "threads.h" TOD_HAVE_C11_THREADS)
unset(CMAKE_REQUIRED_LIBRARIES)
if(NOT WIN32 AND NOT TOD_HAVE_C11_THREADS AND NOT CMAKE_USE_PTHREADS_INIT)
  message(FATAL_ERROR "C11 <threads.h> (mtx_init) or POSIX pthreads is required")
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(CMAKE_REQUIRED_DEFINITIONS -D_GNU_SOURCE)
  check_symbol_exists(O_PATH "fcntl.h" TOD_HAVE_O_PATH)
  check_symbol_exists(getrandom "sys/random.h" TOD_HAVE_GETRANDOM)
  check_symbol_exists(arc4random_buf "stdlib.h" TOD_HAVE_ARC4RANDOM_BUF)
  unset(CMAKE_REQUIRED_DEFINITIONS)
  if(NOT TOD_HAVE_O_PATH)
    message(FATAL_ERROR "Linux O_PATH is required for race-free regular-file opens (target: Linux x86_64/ARM64)")
  endif()
  if(NOT TOD_HAVE_GETRANDOM AND NOT TOD_HAVE_ARC4RANDOM_BUF)
    message(FATAL_ERROR "Kernel CSPRNG (getrandom or arc4random_buf) is required")
  endif()
elseif(APPLE)
  check_symbol_exists(arc4random_buf "stdlib.h" TOD_HAVE_ARC4RANDOM_BUF)
  if(NOT TOD_HAVE_ARC4RANDOM_BUF)
    message(FATAL_ERROR "Kernel CSPRNG (arc4random_buf) is required")
  endif()
endif()

# SDL2 (D-002 dependency surface: the single media/window dependency).
# Prefer the CMake config, fall back to pkg-config (Debian/quilt layouts).
find_package(SDL2 QUIET CONFIG)
if(NOT TARGET SDL2::SDL2)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
  set(TOD_SDL2_TARGET PkgConfig::SDL2)
else()
  set(TOD_SDL2_TARGET SDL2::SDL2)
endif()

if(APPLE)
  add_compile_definitions(_DARWIN_C_SOURCE)
endif()

if(WIN32)
  add_compile_definitions(WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0601 SDL_MAIN_HANDLED)
  if(MINGW)
    add_compile_definitions(__USE_MINGW_ANSI_STDIO=1)
  endif()
endif()

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-Wall -Wextra -Wpedantic)
  if(TOD_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
  endif()
endif()

# Canonical component order — must mirror g_components in src/core/core.c,
# the module-contract table in ARCHITECTURE.md and tests/test_components.c.
# No net component: multiplayer is local couch only (project rule 3).
set(TOD_COMPONENTS core platform vfs fmt sim ai input ui render audio)

foreach(comp IN LISTS TOD_COMPONENTS)
  add_library(tod_${comp} STATIC src/${comp}/${comp}.c)
  if(comp STREQUAL "core")
    target_compile_definitions(tod_core PUBLIC TOD_VERSION="${PROJECT_VERSION}")
  endif()
  target_include_directories(tod_${comp} PUBLIC src)
endforeach()

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang" AND NOT TOD_SANITIZE)
  foreach(comp render fmt audio sim)
    target_compile_options(tod_${comp} PRIVATE $<$<CONFIG:Release,RelWithDebInfo>:-O3>)
  endforeach()
endif()

target_sources(tod_core PRIVATE src/core/sha256.c)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  target_sources(tod_platform PRIVATE src/platform/platform_fs_linux.c)
else()
  target_sources(tod_platform PRIVATE src/platform/platform_fs_portable.c)
endif()
target_sources(tod_vfs PRIVATE src/vfs/lot.c)
target_sources(tod_fmt PRIVATE src/fmt/bink.c src/fmt/bink_video.c src/fmt/bink_audio.c src/fmt/seq.c src/fmt/xml_bin.c src/fmt/s8.c src/fmt/s8_anim.c src/fmt/world.c)
target_sources(tod_render PRIVATE src/render/canvas.c src/render/world_view.c)
target_sources(tod_sim PRIVATE src/sim/game.c src/sim/game_save.c src/sim/orig_save.c src/sim/quests.c src/sim/mod_overlay.c src/sim/endgame.c
                              src/sim/spells.c src/sim/services.c)
target_sources(tod_audio PRIVATE src/audio/audio_decode.c src/audio/mp3_decode.c src/audio/audio_game.c)
target_include_directories(tod_audio PRIVATE ${CMAKE_SOURCE_DIR}/third_party/minimp3)

# "May consume" layering per the ARCHITECTURE.md module contracts (L0-1:
# identity stubs only; SDL2 arrives with L0-2 platform). The input<->ui
# context relation of the contracts resolves when real code lands — never
# as a CMake link cycle.
target_link_libraries(tod_platform PUBLIC tod_core ${TOD_SDL2_TARGET})
target_link_libraries(tod_platform PRIVATE Threads::Threads)
if(WIN32)
  target_link_libraries(tod_platform PRIVATE
    winmm imm32 ole32 uuid version setupapi gdi32 user32 shell32 ntdll advapi32)
endif()
if(TOD_HAVE_C11_THREADS)
  target_compile_definitions(tod_platform PRIVATE TOD_HAVE_C11_THREADS=1)
elseif(CMAKE_USE_PTHREADS_INIT)
  target_compile_definitions(tod_platform PRIVATE TOD_HAVE_PTHREAD=1)
elseif(WIN32)
  target_compile_definitions(tod_platform PRIVATE TOD_HAVE_WIN32_THREADS=1)
endif()
if(TOD_HAVE_GETRANDOM)
  target_compile_definitions(tod_platform PRIVATE TOD_HAVE_GETRANDOM=1)
endif()
if(TOD_HAVE_ARC4RANDOM_BUF)
  target_compile_definitions(tod_platform PRIVATE TOD_HAVE_ARC4RANDOM_BUF=1)
endif()
target_link_libraries(tod_vfs PUBLIC tod_core tod_platform)
target_link_libraries(tod_fmt PUBLIC tod_core tod_vfs)
if(UNIX AND NOT APPLE)
  target_link_libraries(tod_fmt PRIVATE m)
endif()
target_link_libraries(tod_sim PUBLIC tod_core tod_fmt tod_platform)
target_link_libraries(tod_ai PUBLIC tod_core tod_sim)
target_link_libraries(tod_input PUBLIC tod_core tod_platform)
if(NOT MSVC)
  target_link_libraries(tod_input PUBLIC m)
endif()
target_link_libraries(tod_ui PUBLIC tod_core tod_input)
# L0-3: render consumes the platform adapters (window handle, logging) and
# SDL2 for presentation — the scene API itself stays SDL-free (render.h).
target_link_libraries(tod_render PUBLIC tod_core tod_fmt tod_sim tod_platform ${TOD_SDL2_TARGET})
target_link_libraries(tod_render PRIVATE Threads::Threads)
if(NOT WIN32 AND CMAKE_USE_PTHREADS_INIT)
  target_compile_definitions(tod_render PRIVATE TOD_HAVE_PTHREAD=1)
endif()
target_link_libraries(tod_audio PUBLIC tod_core tod_fmt tod_vfs tod_platform ${TOD_SDL2_TARGET})
target_link_libraries(tod_audio PRIVATE tod_sim)
if(NOT WIN32)
  target_link_libraries(tod_audio PUBLIC m)
endif()

add_executable(todport src/main.c)
target_link_libraries(todport PRIVATE
  tod_ui tod_sim tod_ai tod_audio tod_render
  tod_platform tod_input tod_vfs tod_fmt tod_core)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_executable(lotx tools/lotx.c)
  target_link_libraries(lotx PRIVATE tod_fmt tod_vfs tod_core)
endif()
add_subdirectory(installer)
enable_testing()
add_subdirectory(tests)

add_custom_target(check-clean
  COMMAND /bin/sh ${CMAKE_SOURCE_DIR}/tools/check-clean.sh ${CMAKE_SOURCE_DIR}
  USES_TERMINAL)
add_custom_target(perf-check
  COMMAND ${CMAKE_CTEST_COMMAND} --test-dir ${CMAKE_BINARY_DIR} -L perf --output-on-failure
  USES_TERMINAL)
