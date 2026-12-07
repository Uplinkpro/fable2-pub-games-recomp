# fablepub - ReXGlue Recompiled Project
#
# The SDK package provides rexglue_project and the rexglue_setup_* functions.

cmake_minimum_required(VERSION 3.25)
project(fablepub LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if (REXSDK_DIR)
  add_subdirectory("${REXSDK_DIR}" rexglue-sdk)
else ()
  find_package(rexglue 0.13.1 REQUIRED CONFIG)
endif ()
rexglue_project(fablepub OUTPUT_DIR generated/default)

# Host sources. src/main.cpp stays on the executable.
set(FABLEPUB_HOST_SOURCES src/fablepub_hooks.cpp src/virtual_pad.cpp src/pointer_input.cpp
    src/xui_tree.cpp src/point_and_click.cpp src/flash_movie.cpp src/flash_pointer.cpp)

# Logging wrappers around guest functions, for boot debugging (see PLAN.md, Phase 3).
option(FABLEPUB_DIAG_HOOKS "Build the diagnostic guest-function hooks in src/diag_hooks.cpp" ON)
if (FABLEPUB_DIAG_HOOKS)
  list(APPEND FABLEPUB_HOST_SOURCES src/diag_hooks.cpp)
endif ()

# OBJECT and never STATIC, an archive drops the REX_EXPORT symbols.
add_library(fablepub_common OBJECT ${FABLEPUB_HOST_SOURCES})
rexglue_setup_host_library(fablepub_common)

if (WIN32)
  add_executable(fablepub WIN32 src/main.cpp)
else ()
  add_executable(fablepub src/main.cpp)
endif ()

rexglue_setup_target(fablepub)
target_link_libraries(fablepub PRIVATE fablepub_common)
