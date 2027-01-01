# rerun-launcher: installs the game from the player's own copy, starts it, looks for newer versions

# Everything in launcher/assets, and the texts in launcher/lang, become part of the program (ui/assets.h)
file(GLOB_RECURSE assets RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}/assets CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/assets/*.ttf ${CMAKE_CURRENT_SOURCE_DIR}/assets/*.png)
file(GLOB texts RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/lang/*.txt)
list(SORT assets)
set(asset_code "")
set(asset_list "")
set(asset_files "")
set(number 0)
foreach(name IN LISTS assets texts ITEMS notices.md)
  set(file ${CMAKE_CURRENT_SOURCE_DIR}/assets/${name})
  if(name MATCHES "^lang/")
    set(file ${CMAKE_CURRENT_SOURCE_DIR}/${name})
  elseif(name STREQUAL "notices.md")
    set(file ${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md)
  endif()
  string(APPEND asset_code "ASSET(asset${number}, \"${file}\")\n")
  string(APPEND asset_list "    {\"${name}\", asset${number}, asset${number}_end},\n")
  list(APPEND asset_files ${file})
  math(EXPR number "${number} + 1")
endforeach()
configure_file(ui/assets.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/assets.cpp @ONLY)
set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/assets.cpp PROPERTIES OBJECT_DEPENDS "${asset_files}")

set(RERUN_RELEASE_BUILD OFF CACHE BOOL "A package for the public: its launcher looks for newer ones")
set(RERUN_PUBLISHED true)
set(RERUN_COMMIT "" CACHE STRING "The commit, for the page about the launcher")
set(RERUN_BUILD_DATE "" CACHE STRING "The day of the build, in UTC")
set(RERUN_RELEASE_VALUE false)
if(RERUN_RELEASE_BUILD)
  set(RERUN_RELEASE_VALUE true)
endif()
configure_file(core/version.h.in ${CMAKE_CURRENT_BINARY_DIR}/version/version.h @ONLY)

# What the launcher does, without a window
find_package(Threads REQUIRED)
add_library(rerun_launcher_core STATIC
  core/browse.cpp
  core/desktop_entry.cpp
  core/dialog.cpp
  core/game.cpp
  core/http.cpp
  core/json.cpp
  core/lines.cpp
  core/places.cpp
  core/process.cpp
  core/report.cpp
  core/settings.cpp
  core/steam.cpp
  core/update.cpp
  core/updater.cpp
  core/zip.cpp
)
target_include_directories(rerun_launcher_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR}/version)
target_link_libraries(rerun_launcher_core PUBLIC rerun_install rerun_platform Threads::Threads ${CMAKE_DL_LIBS} PRIVATE rerun_game)
if(WIN32)
  target_link_libraries(rerun_launcher_core PUBLIC winhttp ole32 shell32 advapi32 uuid)
endif()

add_library(rerun_launcher_ui STATIC
  ${CMAKE_CURRENT_BINARY_DIR}/assets.cpp
  ui/art.cpp
  ui/controls.cpp
  ui/letters.cpp
  ui/paint.cpp
  ui/scene.cpp
  ui/stage.cpp
)
target_include_directories(rerun_launcher_ui PUBLIC ui)
target_include_directories(rerun_launcher_ui SYSTEM PRIVATE ${PROJECT_SOURCE_DIR}/third_party/stb)
target_link_libraries(rerun_launcher_ui PUBLIC rerun_platform)
rerun_shaders(rerun_launcher_ui ui/shaders/paint.vert ui/shaders/paint.frag)

set(launcher_sources main.cpp app/app.cpp app/pages.cpp app/words.cpp)
if(ANDROID)
  target_sources(rerun_launcher_core PRIVATE ../engine/platform/android/activity.cpp)
  add_library(rerun_launcher SHARED ${launcher_sources})
else()
  add_executable(rerun_launcher ${launcher_sources})
endif()
set_target_properties(rerun_launcher PROPERTIES OUTPUT_NAME rerun-launcher)
target_link_libraries(rerun_launcher PRIVATE rerun_launcher_ui rerun_launcher_core)

if(RERUN_BUILD_TOOLS)
  add_executable(rerun_launcher_art art_main.cpp)
  target_link_libraries(rerun_launcher_art PRIVATE rerun_launcher_ui)
endif()
