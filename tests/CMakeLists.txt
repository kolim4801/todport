# SPDX-License-Identifier: GPL-3.0-or-later
# ctest harness (L0-1). Plain C11 tests, no framework: the CHECK macro returns
# nonzero on first failure (NDEBUG-safe, unlike assert()).
# The Windows installer core is provided by the Windows port.
if(NOT WIN32)
add_executable(test_installer test_installer.c)
target_link_libraries(test_installer PRIVATE todsetup tod_platform)
target_compile_definitions(test_installer PRIVATE
  TOD_TEST_TMP_DIR="${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME installer COMMAND test_installer)
add_test(NAME installer_gui_selftest COMMAND todport-setup-gui --selftest)
set_tests_properties(installer_gui_selftest PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=dummy")
endif()

add_executable(test_components test_components.c)
target_include_directories(test_components PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_components PRIVATE
  tod_core tod_platform tod_vfs tod_fmt tod_sim tod_ai
  tod_input tod_ui tod_render tod_audio)
add_test(NAME components COMMAND test_components)

# L0-2 platform gate: INI reader, logging, tick accumulator, dummy-driver
# window — headless by design so ctest stays green on the server and in ASan.
add_executable(test_platform test_platform.c)
target_include_directories(test_platform PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_platform PRIVATE tod_platform tod_core)
add_test(NAME platform COMMAND test_platform)

# L0-3 render gate: scene determinism, oracle semantics, and the presenter
# (AUTO GLES2->software fallback + forced software) bit-exact at the gate
# resolutions via the dummy video driver — headless on server, qemu and board.
add_executable(test_render test_render.c)
target_include_directories(test_render PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_render PRIVATE tod_render tod_platform tod_core)
target_compile_definitions(test_render PRIVATE
  TOD_TEST_TMP_DIR="${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME render COMMAND test_render)

# L0-4 input gate: neutral-event translation (incl. the SDL_TOUCH_MOUSEID
# filter), mouse+KB reference commands, data-driven bindings, pad hotplug +
# seat adoption/ownership, deadzone math and the D-003a menu-only touch
# boundary (gameplay touch rejected + counted).
add_executable(test_input test_input.c)
target_include_directories(test_input PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_input PRIVATE tod_input tod_platform tod_core m)
add_test(NAME input COMMAND test_input)

# L0-5 determinism gate: FNV-1a/64 goldens, xoshiro256**/SplitMix64 golden
# streams, unbiased uniform + degenerate no-draw, save/restore resume, and
# the replay contract (same seed+inputs => identical digest, seed/tick
# divergence, mid-run checkpoint resume).
add_executable(test_determinism test_determinism.c)
target_include_directories(test_determinism PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_determinism PRIVATE tod_sim tod_core)
add_test(NAME determinism COMMAND test_determinism)

# L0-6 coop gate: leash math (safe-rect clamping per edge + axis-independent
# diagonals, degenerate-view midpoint collapse, map-only clamp for
# unguarded seats), camera feasibility clamp (owner cannot strand others,
# empty intersection holds the axis), camera-owner rules (lowest-joined
# init, accept transfer, ascending slot on simultaneous requests, latched
# requests, disconnect/death fallback, -1 stable view, revival), handoff at
# split keeps bounds, HUD placement (ascending panels + owner marker,
# gameplay rect excludes the strip, guard independent of the drawing
# canvas) and whole-state determinism.
add_executable(test_coop test_coop.c)
target_include_directories(test_coop PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_coop PRIVATE tod_sim tod_core)
add_test(NAME coop COMMAND test_coop)

# L0-7 board-smoke hook already runs headless on x86_64 (--replay joins L0-5).
add_test(NAME todport_headless_ticks COMMAND todport --ticks 7)
set_tests_properties(todport_headless_ticks PROPERTIES
  PASS_REGULAR_EXPRESSION "headless: 7 ticks @ 30 Hz")

# --replay gate as a golden-digest regex: the printed digest is a pure
# function of (N, seed), so the SAME values must match under aarch64 qemu
# and on the VIM1S board — this regex IS the L0-7 cross-arch MATCH target.
add_test(NAME todport_replay_gate_seed1 COMMAND todport --replay 64 --seed 1)
set_tests_properties(todport_replay_gate_seed1 PROPERTIES
  PASS_REGULAR_EXPRESSION "replay: 64 ticks seed=1 digest=0xb2dfd1f48c10c061")
add_test(NAME todport_replay_gate_seed2 COMMAND todport --replay 64 --seed 2)
set_tests_properties(todport_replay_gate_seed2 PROPERTIES
  PASS_REGULAR_EXPRESSION "replay: 64 ticks seed=2 digest=0x11082c034f191c1e")

# Family rule (project rule 4): C11 only — no C++ sources under src/ or tests/.
add_test(NAME no_cxx
  COMMAND ${CMAKE_COMMAND} -DTOD_ROOT=${CMAKE_SOURCE_DIR}
          -P ${CMAKE_SOURCE_DIR}/cmake/no_cxx.cmake)

# Clean-room scan (project rule 1) as part of every ctest run, label "clean".
add_test(NAME check_clean
  COMMAND /bin/sh -c [=[
    if [ "$(git -C "$1" rev-parse --is-inside-work-tree 2>/dev/null)" != true ]; then
      echo "check_clean: skipped outside a Git work tree"
      exit 0
    fi
    exec /bin/sh "$1/tools/check-clean.sh" "$1"
  ]=] check_clean "${CMAKE_SOURCE_DIR}")
set_tests_properties(check_clean PROPERTIES LABELS "clean"
  SKIP_REGULAR_EXPRESSION "check_clean: skipped outside a Git work tree")

# perf-check anchor (label "perf", MASTER-PLAN §7): the VIM1S budget table must
# stay documented; real budget measurements attach to this label from L2 on.
add_test(NAME perf_budgets_documented
  COMMAND ${CMAKE_COMMAND} -DTOD_ROOT=${CMAKE_SOURCE_DIR}
          -P ${CMAKE_SOURCE_DIR}/cmake/perf_budgets.cmake)
set_tests_properties(perf_budgets_documented PROPERTIES LABELS "perf")

add_executable(test_vfs_lot test_vfs_lot.c)
target_include_directories(test_vfs_lot PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_vfs_lot PRIVATE tod_fmt tod_vfs tod_core)
target_compile_definitions(test_vfs_lot PRIVATE
  TOD_TEST_TMP_DIR="${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME fmt_sha256 COMMAND test_vfs_lot --portable)
add_test(NAME vfs_lot COMMAND test_vfs_lot)

add_executable(test_xml_bin test_xml_bin.c)
target_include_directories(test_xml_bin PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_xml_bin PRIVATE tod_fmt tod_vfs tod_core)
target_compile_definitions(test_xml_bin PRIVATE
  TOD_TEST_TMP_DIR="${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME xml_bin COMMAND test_xml_bin)

add_executable(test_s8 test_s8.c)
target_include_directories(test_s8 PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_s8 PRIVATE tod_fmt tod_vfs tod_platform tod_core)
target_compile_definitions(test_s8 PRIVATE
  TOD_TEST_TMP_DIR="${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME s8 COMMAND test_s8)

add_executable(test_s8_anim test_s8_anim.c)
target_link_libraries(test_s8_anim PRIVATE tod_fmt tod_vfs tod_platform tod_core)
target_compile_definitions(test_s8_anim PRIVATE
  TOD_TEST_TMP_DIR="${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME s8_anim COMMAND test_s8_anim)

add_executable(test_world test_world.c)
target_link_libraries(test_world PRIVATE tod_fmt tod_vfs tod_platform tod_core)
target_compile_definitions(test_world PRIVATE
  TOD_TEST_TMP_DIR="${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME world COMMAND test_world)

add_executable(test_playable test_playable.c)
target_link_libraries(test_playable PRIVATE
  tod_render tod_sim tod_platform tod_fmt tod_vfs tod_core)
target_compile_definitions(test_playable PRIVATE
  TOD_TEST_TMP_DIR="${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME playable COMMAND test_playable)

add_executable(test_endgame test_endgame.c)
target_compile_definitions(test_endgame PRIVATE
  TOD_TEST_TMP_DIR="${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(test_endgame PRIVATE
  tod_render tod_sim tod_platform tod_fmt tod_vfs tod_core)
add_test(NAME endgame COMMAND test_endgame)

add_executable(test_audio test_audio.c)
target_link_libraries(test_audio PRIVATE tod_audio tod_core)
add_test(NAME audio COMMAND test_audio)

add_executable(tod_test_spells test_spells.c)
target_include_directories(tod_test_spells PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_options(tod_test_spells PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(tod_test_spells PRIVATE tod_sim tod_fmt tod_vfs tod_platform tod_core)
add_test(NAME spells COMMAND tod_test_spells)

add_executable(tod_test_services test_services.c)
target_include_directories(tod_test_services PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(tod_test_services PRIVATE tod_sim tod_fmt tod_vfs tod_core)
add_test(NAME services COMMAND tod_test_services)

add_executable(tod_test_ai test_ai.c)
target_include_directories(tod_test_ai PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_options(tod_test_ai PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(tod_test_ai PRIVATE tod_ai tod_sim tod_fmt tod_vfs tod_platform tod_core)
add_test(NAME ai COMMAND tod_test_ai)

add_executable(tod_test_quests test_quests.c)
target_include_directories(tod_test_quests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(tod_test_quests PRIVATE tod_sim tod_fmt tod_vfs tod_platform tod_core)
add_test(NAME quests COMMAND tod_test_quests)

add_executable(tod_test_paperdoll test_paperdoll.c)
target_include_directories(tod_test_paperdoll PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_options(tod_test_paperdoll PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(tod_test_paperdoll PRIVATE tod_sim tod_fmt tod_vfs tod_platform tod_core)
add_test(NAME paperdoll COMMAND tod_test_paperdoll)

add_executable(tod_test_bink test_bink.c)
target_include_directories(tod_test_bink PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_options(tod_test_bink PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(tod_test_bink PRIVATE tod_fmt tod_vfs tod_core)
add_test(NAME bink COMMAND tod_test_bink)

add_executable(tod_test_bink_yuv test_bink_yuv.c)
target_include_directories(tod_test_bink_yuv PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME bink_yuv COMMAND tod_test_bink_yuv)

add_executable(tod_test_orig_save test_orig_save.c)
target_include_directories(tod_test_orig_save PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_options(tod_test_orig_save PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(tod_test_orig_save PRIVATE tod_sim tod_fmt tod_vfs tod_platform tod_core)
add_test(NAME orig_save COMMAND tod_test_orig_save)
