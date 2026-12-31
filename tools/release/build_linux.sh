#!/usr/bin/env bash
# The Linux package (RELEASING.md): built on Ubuntu 22.04, so that it runs with every glibc from 2.35 on.
#   podman run --rm -v "$PWD:/src" -w /src ubuntu:22.04 tools/release/build_linux.sh --apt
#
#   --apt       installs what is needed from Ubuntu first
#   --deps, --build, --output FOLDER    (build/linux-deps, build/linux-package, dist/out)
#   --commit, --date    shown on the page about ReRun (the commit here, today)
#   --no-tests
set -euo pipefail
cd "$(dirname "$0")/../.."
apt=0 tests=1 deps=build/linux-deps build=build/linux-package output=dist/out commit='' date=''
while (($#)); do
    case $1 in
        --apt) apt=1 ;;
        --no-tests) tests=0 ;;
        --deps) deps=$2; shift ;;
        --build) build=$2; shift ;;
        --output) output=$2; shift ;;
        --commit) commit=$2; shift ;;
        --date) date=$2; shift ;;
        *) echo "unknown: $1" >&2; exit 2 ;;
    esac
    shift
done
export JOBS=${JOBS:-4}

if ((apt)); then
    sudo=''
    [[ $(id -u) == 0 ]] || sudo=sudo
    export DEBIAN_FRONTEND=noninteractive
    $sudo apt-get update -q
    $sudo apt-get install -yq --no-install-recommends g++-12 cmake ninja-build pkg-config python3 curl ca-certificates file desktop-file-utils patchelf git xz-utils zlib1g-dev libssl-dev \
        libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev libdecor-0-dev libdrm-dev libgbm-dev libgl-dev libegl-dev libx11-dev libxext-dev libxfixes-dev \
        libxss-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libwayland-dev libwayland-bin wayland-protocols libxkbcommon-dev
fi
[[ -d tests ]] || tests=0
[[ -n $commit ]] || commit=$(git -c safe.directory="$PWD" rev-parse --short=8 HEAD 2>/dev/null || true)
[[ -n $date ]] || date=$(date -u +%Y-%m-%d)

export CC=gcc-12 CXX=g++-12
tools/release/linux_deps.sh "$deps"
cmake -P cmake/vorbis.cmake
deps=$(realpath "$deps")
export VULKAN_SDK=$deps/vulkan PATH=$deps/vulkan/bin:$PATH
# Neither the program nor its log name a folder of the computer that built it
cmake -S . -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_PREFIX_PATH="$deps" -DCMAKE_CXX_FLAGS="-ffile-prefix-map=$PWD/=" \
    -DRERUN_RELEASE_BUILD=ON -DRERUN_REQUIRE_ONLINE=ON -DOPENSSL_USE_STATIC_LIBS=ON -DRERUN_COMMIT="$commit" -DRERUN_BUILD_DATE="$date" -DRERUN_BUILD_TOOLS=$tests -DRERUN_BUILD_TESTS=$tests -DRERUN_WARNINGS_ARE_ERRORS=OFF
((tests)) && what=() || what=(--target rerun rerun_launcher)
cmake --build "$build" -j"$JOBS" "${what[@]}"
if ((tests)); then  # those that read the disc leave themselves out
    LD_LIBRARY_PATH=$deps/lib:$deps/vulkan/lib SDL_AUDIODRIVER=dummy ctest --test-dir "$build" --output-on-failure -j"$JOBS"
fi

tools=$build/appimage-tools
mkdir -p "$tools"
fetch() {  # address sha256 file
    if ! echo "$2  $3" | sha256sum -c - >/dev/null 2>&1; then
        curl -fsSL --retry 3 "$1" -o "$3.part"
        mv "$3.part" "$3"
    fi
    echo "$2  $3" | sha256sum -c - >/dev/null
}
fetch https://github.com/AppImage/appimagetool/releases/download/1.9.0/appimagetool-x86_64.AppImage \
    46fdd785094c7f6e545b61afcfb0f3d98d8eab243f644b4b17698c01d06083d1 "$tools/appimagetool"
fetch https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64 \
    2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d "$tools/runtime-x86_64"
chmod +x "$tools/appimagetool"
python3 tools/release/package_linux.py --build "$build" --deps "$deps" --output "$output" --tools "$tools"
LD_LIBRARY_PATH=$deps/vulkan/lib APPIMAGE_EXTRACT_AND_RUN=1 "$output/ReRun-Linux-x86_64.AppImage" --version
