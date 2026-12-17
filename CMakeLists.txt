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
    src/xui_tree.cpp src/point_and_click.cpp src/flash_movie.cpp src/flash_pointer.cpp
    src/fable_art.cpp src/fable_skin.cpp src/fable_achievements.cpp src/fable2_link.cpp)

# Logging wrappers around guest functions, for boot debugging (see PLAN.md, Phase 3).
option(FABLEPUB_DIAG_HOOKS "Build the diagnostic guest-function hooks in src/diag_hooks.cpp" ON)
if (FABLEPUB_DIAG_HOOKS)
  list(APPEND FABLEPUB_HOST_SOURCES src/diag_hooks.cpp)
endif ()

# OBJECT and never STATIC, an archive drops the REX_EXPORT symbols.
add_library(fablepub_common OBJECT ${FABLEPUB_HOST_SOURCES})
rexglue_setup_host_library(fablepub_common)
# stb_image (PNG decoding for the game's menu art, src/fable_art.cpp) from the SDK's sources.
target_include_directories(fablepub_common PRIVATE
                           "${CMAKE_CURRENT_SOURCE_DIR}/third_party/rexglue-sdk/thirdparty/stb")

if (WIN32)
  add_executable(fablepub WIN32 src/main.cpp)
  # The app icon is the game's own (FablePub.png, from the player's game files in assets\), so the
  # repository carries no game artwork; without the game files the exe keeps the default icon.
  # SDL gives the window the exe's first icon, so the title bar and taskbar show it too.
  set(FABLEPUB_ICON_PNG "${CMAKE_CURRENT_SOURCE_DIR}/assets/FablePub.png")
  if (EXISTS "${FABLEPUB_ICON_PNG}")
    set(_ico "${CMAKE_CURRENT_BINARY_DIR}/fablepub.ico")
    set(_rc "${CMAKE_CURRENT_BINARY_DIR}/fablepub_icon.rc")
    add_custom_command(
      OUTPUT "${_ico}"
      COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File
              "${CMAKE_CURRENT_SOURCE_DIR}/tools/make-icon.ps1" -Png "${FABLEPUB_ICON_PNG}"
              -Out "${_ico}"
      DEPENDS "${FABLEPUB_ICON_PNG}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/make-icon.ps1"
      COMMENT "Building fablepub.ico from the game's icon"
      VERBATIM
    )
    file(WRITE "${_rc}" "1 ICON \"${_ico}\"\n")
    set_source_files_properties("${_rc}" PROPERTIES OBJECT_DEPENDS "${_ico}")
    target_sources(fablepub PRIVATE "${_rc}")
  else ()
    message(STATUS "fablepub: no assets/FablePub.png, the exe gets the default icon")
  endif ()
else ()
  add_executable(fablepub src/main.cpp)
endif ()

rexglue_setup_target(fablepub)
target_link_libraries(fablepub PRIVATE fablepub_common)
