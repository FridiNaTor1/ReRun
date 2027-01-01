cmake_minimum_required(VERSION 3.22)
project(ReRun VERSION 1.0.2 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

if(ANDROID)
  include(cmake/android.cmake)
else()
  find_package(SDL2 REQUIRED)
endif()

if(MINGW OR ANDROID OR APPLE OR RERUN_RELEASE_BUILD)  # else the system's, where it has one
  include(cmake/vorbis.cmake)
endif()

# The simulation has to give the same bits everywhere: signed char, and no joined multiply and add.
option(RERUN_WARNINGS_ARE_ERRORS "Off for packages, whose older compilers warn of other things" ON)
if(MSVC)
  add_compile_options(/W4 $<$<BOOL:${RERUN_WARNINGS_ARE_ERRORS}>:/WX> /utf-8)
else()
  add_compile_options(-Wall -Wextra -Wno-missing-field-initializers -Wshadow $<$<BOOL:${RERUN_WARNINGS_ARE_ERRORS}>:-Werror> -fsigned-char -ffp-contract=off)
endif()

option(RERUN_BUILD_TESTS "Build the tests" ON)
option(RERUN_BUILD_TOOLS "Build the tools that list and unpack the game's files" ON)
if(NOT EXISTS "${PROJECT_SOURCE_DIR}/tests/CMakeLists.txt")
  set(RERUN_BUILD_TESTS OFF)
endif()
if(RERUN_BUILD_TESTS)
  enable_testing()
endif()

# engine/ platform, renderer, file formats; game/ the program; tools/ what looks into the game's files and makes the packages
add_subdirectory(engine)
add_subdirectory(launcher/core)
add_subdirectory(game)
add_subdirectory(launcher)
if(RERUN_BUILD_TOOLS)
  add_subdirectory(tools)
endif()
if(RERUN_BUILD_TESTS)
  add_subdirectory(tests)
endif()

if(MINGW)
  include(cmake/windows.cmake)
endif()
