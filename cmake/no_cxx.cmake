# SPDX-License-Identifier: GPL-3.0-or-later
# Family rule (project rule 4): C11 only. Fails if any C++ source lives
# under src/ or tests/. Script mode: cmake -DTOD_ROOT=<repo> -P no_cxx.cmake
file(GLOB_RECURSE _cxx
  ${TOD_ROOT}/src/*.cpp ${TOD_ROOT}/src/*.cc ${TOD_ROOT}/src/*.cxx
  ${TOD_ROOT}/src/*.hpp ${TOD_ROOT}/src/*.hh ${TOD_ROOT}/src/*.hxx
  ${TOD_ROOT}/tests/*.cpp ${TOD_ROOT}/tests/*.cc ${TOD_ROOT}/tests/*.cxx
  ${TOD_ROOT}/tests/*.hpp ${TOD_ROOT}/tests/*.hh ${TOD_ROOT}/tests/*.hxx)
if(_cxx)
  string(REPLACE ";" "\n  " _cxx_list "${_cxx}")
  message(FATAL_ERROR "C++ sources found (C11 only, project rule 4):\n  ${_cxx_list}")
endif()
