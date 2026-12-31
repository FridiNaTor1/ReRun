# The NDK supplies Vulkan and zlib. SDL's Java classes in the APK must match this source.
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_TEST OFF CACHE BOOL "" FORCE)
set(SDL_SENSOR OFF CACHE BOOL "" FORCE)
add_subdirectory("${RERUN_SDL}" sdl EXCLUDE_FROM_ALL)
