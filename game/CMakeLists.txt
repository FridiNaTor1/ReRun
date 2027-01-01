# What the original's own files hold, without a window: used by the program, the tools and the tests
add_library(rerun_game STATIC
  pita/class_tables.cpp
  pita/match_numbers.cpp
  pita/original.cpp
  pita/overdrive.cpp
  pita/classes.cpp
  pita/gamecube.cpp
  pita/level.cpp
  pita/object_reader.cpp
  pita/pack.cpp
  data/beat_marks.cpp
  data/credits.cpp
  data/cutscene.cpp
  data/disc.cpp
  data/menu_lists.cpp
  data/program.cpp
  data/speech.cpp
  data/texts.cpp
  match/match.cpp
  match/recording.cpp
  match/replay_file.cpp
  match/tournament.cpp
)
target_include_directories(rerun_game PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/text)
target_link_libraries(rerun_game PUBLIC rerun_engine)

# What makes the GameCube's files the Xbox's (pita/gamecube.h)
file(READ pita/gamecube_changes.bin numbers HEX)
string(REGEX REPLACE "(..)" "0x\\1," numbers "${numbers}")
file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/text/gamecube_changes.inc CONTENT "${numbers}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS pita/gamecube_changes.bin)

# Keep the UTF-8, tabs and spaces of the language files. The source column is for the offline comparison.
function(rerun_words tag file)
  set(path "${CMAKE_CURRENT_SOURCE_DIR}/data/text/port-${file}.txt")
  file(READ "${path}" words)
  # Keep each literal short enough for compilers with a per-literal size limit.
  string(REPLACE "\n" "\n)rr\"\nR\"rr(" words "${words}")
  file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/text/${tag}.inc" CONTENT "{\"${tag}\", R\"rr(@words@)rr\"}," @ONLY)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
endfunction()
rerun_words(en ENG)
rerun_words(de DEU)
rerun_words(fr FRA)
rerun_words(es SPA)
rerun_words(it ITA)
rerun_words(pt POR)
rerun_words(nl NLD)
rerun_words(da DAN)
rerun_words(sv SWE)
rerun_words(nb NOB)
rerun_words(fi FIN)
rerun_words(pl POL)
rerun_words(ru RUS)
rerun_words(ja JPN)
rerun_words(ko KOR)

# The simulation of bodies, contacts and cars: no window, no sound, no files
add_library(rerun_physics STATIC
  physics/body_data.cpp
  physics/car.cpp
  physics/car_ground.cpp
  physics/constraints.cpp
  physics/contact.cpp
  physics/cut.cpp
  physics/ground.cpp
  physics/integrator.cpp
  physics/joints.cpp
  physics/nearest.cpp
  physics/ray.cpp
  physics/around.cpp
  physics/stunt.cpp
  physics/number.cpp
  physics/simulation.cpp
  physics/soft_body.cpp
  physics/solid.cpp
  physics/space.cpp
)
target_include_directories(rerun_physics PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(rerun_physics PUBLIC rerun_game rerun_engine)

# GCC 12.3 at -O2 can omit the float rounding of a cross product when
# vectorizing quaternion products in Integrator::placeNode.
# Keep the same rounding wherever the inline simulation maths are used.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 12
   AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 13)
  target_compile_options(rerun_physics PUBLIC -fno-tree-slp-vectorize)
endif()

# One file for each class of functions; the list of them is made here (world/behaviours.h)
file(GLOB func_files RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}/funcs CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/funcs/*.cpp)
list(SORT func_files)
set(func_names)
set(func_entries)
set(func_sources)
foreach(file IN LISTS func_files)
  get_filename_component(name ${file} NAME_WE)
  string(APPEND func_names "extern const FuncClass ${name};\n")
  string(APPEND func_entries "    &funcs::${name},\n")
  list(APPEND func_sources funcs/${file})
endforeach()
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/func_list.cpp @ONLY CONTENT [[
// Made by game/CMakeLists.txt from the files in game/funcs
#include "world/behaviours.h"

namespace rerun::world {
namespace funcs {
@func_names@}
extern const FuncClass* const kFuncClasses[] = {
@func_entries@    nullptr};
}  // namespace rerun::world
]])

# What several classes share: game/funcs/<name>.h with the code in parts/<name>.cpp
file(GLOB func_parts CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/funcs/parts/*.cpp)

# The game itself: things, messages, the step. No window, no sound
add_library(rerun_world STATIC
  ${CMAKE_CURRENT_BINARY_DIR}/func_list.cpp
  ${func_sources}
  ${func_parts}
  world/beat.cpp
  world/behaviours.cpp
  world/camera.cpp
  world/damage.cpp
  world/events.cpp
  world/fields.cpp
  world/func.cpp
  world/load.cpp
  world/match_body.cpp
  world/match_bridge.cpp
  world/match_grid.cpp
  world/match_time.cpp
  world/start_places.cpp
  world/match_layout.cpp
  world/actor_numbers.cpp
  world/match_routes.cpp
  world/match_shelves.cpp
  world/match_surfaces.cpp
  world/match_temple.cpp
  world/match_junkyard.cpp
  world/match_spaceport.cpp
  world/match_rocket.cpp
  world/match_launch.cpp
  world/match_flock.cpp
  world/match_ground.cpp
  world/match_mansion.cpp
  world/match_pack.cpp
  world/match_graveyard.cpp
  world/match_castle.cpp
  world/object.cpp
  world/demonstration.cpp
  world/opening.cpp
  world/roads.cpp
  world/pack.cpp
  world/noise.cpp world/bursts.cpp world/picture.cpp
  world/spawn.cpp
  world/start.cpp
  world/teams.cpp
  world/way.cpp
  world/ending.cpp
  world/winners_camera.cpp
  world/world.cpp
)
target_link_libraries(rerun_world PUBLIC rerun_physics rerun_game)

# Only matches that need to go back link the replacement allocation functions.
add_library(rerun_memory STATIC world/memory.cpp)
target_link_libraries(rerun_memory PUBLIC rerun_world)
if(MINGW AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
  # The shared libc++ uses its own allocation functions inside the DLL.
  # World allocations and their deletes must both use memory.cpp.
  target_link_options(rerun_memory INTERFACE -static)
endif()

# A match on this machine: who plays it, and what is kept of it
add_library(rerun_match STATIC play/running_match.cpp)
target_link_libraries(rerun_match PUBLIC rerun_world)

add_library(rerun_play STATIC
  play/chaser.cpp
  play/pace.cpp
  play/controls.cpp
  play/measure.cpp
  play/rumble.cpp
)
target_link_libraries(rerun_play PUBLIC rerun_match rerun_platform rerun_profile)

# What of it is heard, up to the samples. It opens no device
add_library(rerun_sound STATIC
  sound/hearing.cpp
  sound/music.cpp
  sound/output.cpp
)
target_link_libraries(rerun_sound PUBLIC rerun_world)
# The HD edition alone needs Vorbis playback. Timing comes from the Ogg pages.
find_package(PkgConfig QUIET)
# In a cross build the default pkg-config database describes the build machine.
# Only search a database explicitly set up for the target.
if(TARGET rerun_vorbisfile)
  target_link_libraries(rerun_sound PRIVATE rerun_vorbisfile)
  target_compile_definitions(rerun_sound PRIVATE RERUN_VORBISFILE)
elseif(PkgConfig_FOUND AND (NOT CMAKE_CROSSCOMPILING OR DEFINED ENV{PKG_CONFIG_LIBDIR}))
  pkg_check_modules(VORBISFILE QUIET IMPORTED_TARGET vorbisfile)
  if(TARGET PkgConfig::VORBISFILE)
    target_link_libraries(rerun_sound PRIVATE PkgConfig::VORBISFILE)
    target_compile_definitions(rerun_sound PRIVATE RERUN_VORBISFILE)
  endif()
endif()
get_target_property(sound_has rerun_sound COMPILE_DEFINITIONS)
if(NOT "RERUN_VORBISFILE" IN_LIST sound_has)
  if(RERUN_RELEASE_BUILD OR RERUN_REQUIRE_ONLINE)
    message(FATAL_ERROR "Vorbis unavailable, the PS3 version would have no music (cmake -P cmake/vorbis.cmake)")
  endif()
  message(STATUS "Vorbis unavailable, no music with the files of the PS3 version")
endif()

add_library(rerun_view STATIC
  view/air.cpp
  view/bend.cpp
  view/display.cpp
  view/event_texts.cpp
  view/drawing.cpp
  view/effects.cpp
  view/film.cpp
  view/flat.cpp
  view/inside.cpp
  view/letters.cpp
  view/match_view.cpp
  view/scene.cpp
  view/sprites.cpp
  view/television.cpp
  view/text.cpp
  view/things.cpp
  view/viewer.cpp
)
target_link_libraries(rerun_view PUBLIC rerun_play PRIVATE rerun_art)
add_subdirectory(assets/art)
add_subdirectory(assets/room)
add_subdirectory(data/fonts)
rerun_shaders(rerun_view
  shaders/mesh.vert shaders/mesh_bent.vert shaders/mesh.frag shaders/outline.vert shaders/outline_bent.vert shaders/outline.frag
  shaders/shadow.vert shaders/shadow_bent.vert shaders/shadow.frag shaders/darken.vert
  shaders/mesh_solid.frag shaders/outline_solid.frag shaders/shadow_solid.frag
  shaders/air.vert shaders/air.frag shaders/air_pencil.frag
  shaders/flat.vert shaders/flat.frag shaders/badge.frag
  shaders/room.vert shaders/room.frag shaders/glass.frag)

# What the menus know, without a picture
add_library(rerun_profile STATIC
  shell/achievement_list.cpp
  shell/achievements.cpp
  shell/bindings.cpp
  shell/keeper.cpp
  shell/lineup.cpp
  shell/lists.cpp
  shell/machine.cpp
  shell/profile.cpp
)
target_link_libraries(rerun_profile PUBLIC rerun_game rerun_platform)

add_library(rerun_shell STATIC
  shell/arena.cpp
  shell/awards.cpp
  shell/canvas.cpp
  shell/controls.cpp
  shell/credits.cpp
  shell/devices.cpp
  shell/event.cpp
  shell/teams.cpp
  shell/film_play.cpp
  shell/films.cpp
  shell/items.cpp
  shell/keyboard.cpp
  shell/page.cpp
  shell/pause.cpp
  shell/presses.cpp
  shell/progress.cpp
  shell/run.cpp
  shell/saving.cpp
  shell/settings.cpp
  shell/shell.cpp
  shell/signin.cpp
  shell/title.cpp
  shell/touch.cpp
  shell/weapons.cpp
  shell/winner.cpp
)
target_link_libraries(rerun_shell PUBLIC rerun_profile rerun_view rerun_play rerun_sound)

option(RERUN_FRAME_TIMES "Write frame timings to frame-times.csv in the profiles directory" OFF)
if(RERUN_FRAME_TIMES)
  set_property(SOURCE shell/run.cpp APPEND PROPERTY COMPILE_DEFINITIONS RERUN_FRAME_TIMES)
endif()

if(ANDROID)
  add_library(rerun SHARED main.cpp)
else()
  add_executable(rerun main.cpp)
endif()
target_link_libraries(rerun PRIVATE rerun_shell rerun_view)
target_compile_definitions(rerun PRIVATE RERUN_VERSION="${PROJECT_VERSION}" RERUN_COMMIT="${RERUN_COMMIT}")

add_subdirectory(online)

if(TARGET rerun_session AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/online/service.h")
  target_sources(rerun_shell PRIVATE shell/linked.cpp shell/news.cpp shell/rooms.cpp shell/room_setup.cpp shell/games_page.cpp shell/account_page.cpp shell/discord_page.cpp shell/seating.cpp shell/talk.cpp shell/party_page.cpp
    shell/editions.cpp shell/replays.cpp shell/theatre.cpp)
  target_link_libraries(rerun_shell PUBLIC rerun_session PRIVATE rerun_art)
  target_compile_definitions(rerun_shell PUBLIC RERUN_SESSION_PAGES)
endif()

# The achievements' pictures become part of the program: whatever .png is in the folder, by its name
file(GLOB pictures CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shell/achievements/*.png)
set(entries "")
foreach(picture IN LISTS pictures)
  get_filename_component(name ${picture} NAME_WE)
  file(READ ${picture} numbers HEX)
  string(REGEX REPLACE "(..)" "0x\\1," numbers "${numbers}")
  file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/pictures/${name}.png.inc CONTENT "${numbers}")
  string(APPEND entries "constexpr uint8_t k_${name}[] = {\n#include \"${name}.png.inc\"\n};\n")
  string(APPEND names "    {\"${name}\", k_${name}},\n")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${picture})
endforeach()
file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/pictures/achievements.inc CONTENT "${entries}constexpr std::pair<std::string_view, std::span<const uint8_t>> kPictures[] = {\n${names}};\n")
target_include_directories(rerun_shell PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/pictures)

# The logo of the title page, the same file as the launcher's
set(logo ${PROJECT_SOURCE_DIR}/launcher/assets/logo.png)
file(READ ${logo} numbers HEX)
string(REGEX REPLACE "(..)" "0x\\1," numbers "${numbers}")
file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/pictures/logo.png.inc CONTENT "${numbers}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${logo})
