#!/usr/bin/env bash
# See BUILDING.md for the three source files. Build from a verified local cache.
set -euo pipefail
cd "$(dirname "$0")/../.."
export PATH="${RERUN_MINGW_ROOT:?Set RERUN_MINGW_ROOT to LLVM/MinGW}/bin:$PATH"
prefix=$PWD/build/windows-deps
plain="-ffile-prefix-map=$PWD/="  # no folder of this computer in the libraries
tool=$PWD/cmake/mingw.cmake
mkdir -p "$prefix"/{include,lib} build/windows-src
cd build/windows-src
sha256sum -c <<'SUMS'
03f9d7c191a837525c9cda6406af2f2e48be02b5e7eb03d949cc9f1e9ca41c8b  release-2.32.10
17e88863f3600672ab49182f217281b6fc4d3c762bde361935e436a95214d05c  v1.3.1
9ba339b7f5ee2df28487698a6840ecf095fac58b415c2c89ad9f161e9d316378  vulkan-1.def
SUMS
headers=${VULKAN_SDK:-/usr}/include
cp -r "$headers/vulkan" "$headers/vk_video" "$prefix/include/"
x86_64-w64-mingw32-dlltool -d vulkan-1.def -D vulkan-1.dll -l "$prefix/lib/libvulkan-1.a"

build_library() {
    local archive=$1 source=$2
    shift 2
    tar xf "$archive"
    CFLAGS=$plain CXXFLAGS=$plain cmake -S "$source" -B "../windows-$source" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$tool" \
        -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
        -DCMAKE_INSTALL_PREFIX="$prefix" "$@"
    cmake --build "../windows-$source" -j3 --target install
}
build_library v1.3.1 zlib-1.3.1 -DZLIB_BUILD_EXAMPLES=OFF
../../tools/release/openssl.sh windows ../windows-openssl
build_library release-2.32.10 SDL-release-2.32.10 -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST=OFF
