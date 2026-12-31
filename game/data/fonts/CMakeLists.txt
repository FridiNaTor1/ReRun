# Embed the sources. Only the letters and sizes that reach the screen are rasterised.
set(generated "${CMAKE_CURRENT_BINARY_DIR}/fonts.inc")
set(hand "${PROJECT_SOURCE_DIR}/game/assets/fonts")
file(GLOB outlines CONFIGURE_DEPENDS "${hand}/hand.ttf" "${hand}/hand-narrow.ttf")
set(inputs "${CMAKE_CURRENT_SOURCE_DIR}/letters.ttf" "${CMAKE_CURRENT_SOURCE_DIR}/japanese.otf" "${CMAKE_CURRENT_SOURCE_DIR}/korean.otf")
add_custom_command(OUTPUT "${generated}"
  COMMAND "${CMAKE_COMMAND}" "-Doutput=${generated}" "-Dfonts=${inputs};${outlines}" -P "${CMAKE_CURRENT_SOURCE_DIR}/embed.cmake"
  DEPENDS embed.cmake ${inputs} ${outlines} VERBATIM)
add_custom_target(rerun_letters DEPENDS "${generated}")
add_dependencies(rerun_view rerun_letters)
target_include_directories(rerun_view PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_include_directories(rerun_view SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/third_party/stb")
