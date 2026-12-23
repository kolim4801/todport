# SPDX-License-Identifier: GPL-3.0-or-later
# The Windows installer core is provided by the Windows port.
if(NOT WIN32)
add_library(todsetup STATIC todsetup_core.c todsetup_files.c todsetup_run.c)
target_link_libraries(todsetup PUBLIC tod_core)
target_include_directories(todsetup PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
add_executable(todport-setup todsetup_cli.c)
target_link_libraries(todport-setup PRIVATE todsetup)

add_executable(todport-setup-gui todsetup_gui.c)
target_link_libraries(todport-setup-gui PRIVATE
  todsetup tod_render tod_core ${TOD_SDL2_TARGET} Threads::Threads)
if(TOD_HAVE_C11_THREADS)
  target_compile_definitions(todport-setup-gui PRIVATE TOD_HAVE_C11_THREADS=1)
elseif(CMAKE_USE_PTHREADS_INIT)
  target_compile_definitions(todport-setup-gui PRIVATE TOD_HAVE_PTHREAD=1)
endif()
endif()
