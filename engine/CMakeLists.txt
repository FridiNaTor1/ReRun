find_package(ZLIB REQUIRED)
find_package(Vulkan REQUIRED)
find_program(RERUN_GLSLC glslc REQUIRED)

# Shaders become lists of numbers that the sources include: NAME.inc
function(rerun_shaders target)
  set(dir ${CMAKE_BINARY_DIR}/generated/shaders)
  file(MAKE_DIRECTORY ${dir})
  foreach(source ${ARGN})
    get_filename_component(name ${source} NAME)
    set(out ${dir}/${name}.inc)
    set(define)
    if(source MATCHES "_solid\\.frag$")  # the shader without the ending, for things without holes (game/shaders/fade.glsl)
      string(REPLACE "_solid.frag" ".frag" source ${source})
      set(define -DSOLID)
    endif()
    add_custom_command(OUTPUT ${out}
      COMMAND ${RERUN_GLSLC} -O -mfmt=num ${define} -MD -MF ${out}.d -o ${out} ${CMAKE_CURRENT_SOURCE_DIR}/${source}
      DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/${source} DEPFILE ${out}.d VERBATIM)
    target_sources(${target} PRIVATE ${out})
  endforeach()
  target_include_directories(${target} PRIVATE ${dir})
endfunction()

# Files, formats, the mixer and the frame recorder: nothing of a window, a sound device or a graphics chip
add_library(rerun_engine STATIC
  audio/ears.cpp
  audio/mixer.cpp
  audio/room.cpp
  audio/samples.cpp
  formats/dpk.cpp
  formats/image.cpp
  formats/pix.cpp
  formats/small_files.cpp
  formats/wave.cpp
  formats/font.cpp
  io/catalogue.cpp
  io/file.cpp
  io/inflate.cpp
  platform/crash.cpp
  platform/log.cpp
  platform/pages.cpp
  platform/paths.cpp
  platform/png.cpp
  render/gpu.cpp
  render/gpu_blend.cpp
  platform/this_thread.cpp
)
target_include_directories(rerun_engine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(rerun_engine PUBLIC ZLIB::ZLIB ${CMAKE_DL_LIBS})
if(ANDROID)
  target_link_libraries(rerun_engine PRIVATE log)
endif()

# Our own drawings, made into pictures of any size
add_library(rerun_art STATIC art/drawing.cpp)
target_link_libraries(rerun_art PUBLIC rerun_engine)

# Keyboard, mouse and pads, and the pictures of their buttons: for the game and the launcher. It needs SDL and nothing of a graphics chip
add_library(rerun_input STATIC
  platform/input.cpp
  platform/real_pads.cpp
  prompts/family.cpp
  prompts/prompts.cpp
  prompts/source.cpp
)
target_link_libraries(rerun_input PUBLIC rerun_engine SDL2::SDL2)
foreach(sheet xbox playstation nintendo steamdeck steamcontroller steamcontroller2026 keyboard
              pad-xbox pad-ps4 pad-ps5 pad-nintendo pad-steamdeck pad-steamcontroller pad-steamcontroller2026)
  set(from ${CMAKE_CURRENT_SOURCE_DIR}/prompts/sheets/${sheet}.png)
  file(READ ${from} numbers HEX)
  string(REGEX REPLACE "(..)" "0x\\1," numbers "${numbers}")
  file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/prompts/${sheet}.png.inc CONTENT "${numbers}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${from})
endforeach()
target_include_directories(rerun_input PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/prompts)

# Window, sound output and Vulkan
add_library(rerun_platform STATIC
  platform/audio.cpp
  platform/folders.cpp
  platform/language.cpp
  platform/program.cpp
  platform/vk_display.cpp
  platform/vk_functions.cpp
  platform/vk_gpu.cpp
  platform/window.cpp
)
if(APPLE)
  enable_language(OBJCXX)
  target_sources(rerun_platform PRIVATE platform/mac_folder.mm)
  set_property(TARGET rerun_platform PROPERTY OBJCXX_STANDARD 20)
  target_link_libraries(rerun_platform PRIVATE "-framework AppKit")
endif()
target_link_libraries(rerun_platform PUBLIC rerun_input SDL2::SDL2)
if(ANDROID OR APPLE)
  target_link_libraries(rerun_platform PUBLIC Vulkan::Vulkan)
else()  # platform/vk_functions.h
  target_link_libraries(rerun_platform PUBLIC Vulkan::Headers)
endif()
rerun_shaders(rerun_platform platform/shaders/whole.vert platform/shaders/depth_resolve.frag platform/shaders/depth_scale.frag platform/shaders/to_window.frag)
