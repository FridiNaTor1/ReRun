#!/usr/bin/env bash
# What the Linux package needs and Ubuntu 22.04 has not, each checked by its SHA-256 (RELEASING.md):
#   SDL2 2.32.10, with ALSA, PulseAudio, PipeWire, udev, HIDAPI, X11 and Wayland, all of them loaded when the program runs
#   Vulkan SDK 1.4.370.0: headers, glslc, and the loader to link with (the player's own is used)
# linux_deps.sh FOLDER. Files that are in FOLDER/dl already are not loaded again.
set -euo pipefail
prefix=$(realpath -m "${1:?linux_deps.sh FOLDER}")
jobs=${JOBS:-4}
mkdir -p "$prefix/src" "$prefix/dl"
cd "$prefix/dl"

fetch() {  # address sha256 name
    if [[ ! -f $3 ]]; then
        curl -fsSL --retry 3 "$1" -o "$3.part"
        mv "$3.part" "$3"
    fi
    echo "$2  $3" | sha256sum -c - >/dev/null
}

if [[ ! -x $prefix/vulkan/bin/glslc ]]; then
    fetch https://sdk.lunarg.com/sdk/download/1.4.370.0/linux/vulkansdk-linux-x86_64-1.4.370.0.tar.xz \
        bb620dd5874ca198e07aebaff9a5824af6dc15074927dc93c43dc525bf42fdc4 vulkansdk-linux-x86_64-1.4.370.0.tar.xz
    rm -rf "$prefix/src/vulkansdk" "$prefix/vulkan"
    mkdir -p "$prefix/src/vulkansdk" "$prefix/vulkan/bin" "$prefix/vulkan/lib"
    tar -xJf vulkansdk-linux-x86_64-1.4.370.0.tar.xz -C "$prefix/src/vulkansdk"
    sdk=$prefix/src/vulkansdk/1.4.370.0/x86_64
    mv "$sdk/include" "$prefix/vulkan/include"
    mv "$sdk/bin/glslc" "$prefix/vulkan/bin/glslc"
    cp -P "$sdk"/lib/VulkanLoader/lib/libvulkan.so* "$prefix/vulkan/lib/"
    rm -rf "$prefix/src/vulkansdk"
fi

if [[ ! -f $prefix/lib/libSDL2-2.0.so.0 ]]; then
    fetch https://codeload.github.com/libsdl-org/SDL/tar.gz/refs/tags/release-2.32.10 \
        03f9d7c191a837525c9cda6406af2f2e48be02b5e7eb03d949cc9f1e9ca41c8b SDL-release-2.32.10.tar.gz
    tar -xzf SDL-release-2.32.10.tar.gz -C "$prefix/src"
    CFLAGS="${CFLAGS:-} -fmacro-prefix-map=$prefix/src/=" cmake -S "$prefix/src/SDL-release-2.32.10" -B "$prefix/src/sdl-build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_LIBDIR=lib -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST=OFF \
        -DSDL_ALSA=ON -DSDL_PULSEAUDIO=ON -DSDL_PIPEWIRE=ON -DSDL_HIDAPI=ON -DSDL_X11=ON -DSDL_WAYLAND=ON
    cmake --build "$prefix/src/sdl-build" -j"$jobs" --target install
    for part in SDL_AUDIO_DRIVER_ALSA SDL_AUDIO_DRIVER_PULSEAUDIO SDL_AUDIO_DRIVER_PIPEWIRE SDL_VIDEO_DRIVER_WAYLAND SDL_JOYSTICK_HIDAPI HAVE_LIBUDEV_H; do
        grep -Eq "^#define $part 1" "$prefix/include/SDL2/SDL_config.h" || { echo "SDL was built without $part" >&2; exit 1; }
    done
fi
echo "ready in $prefix"
