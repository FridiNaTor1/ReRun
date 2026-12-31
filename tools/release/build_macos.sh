#!/usr/bin/env bash
# Run on an Apple Silicon Mac with Xcode and Homebrew.
set -euo pipefail
cd "$(dirname "$0")/../.."
[[ $(uname -sm) == 'Darwin arm64' ]]
export MACOSX_DEPLOYMENT_TARGET=15.0 CC=clang CXX=clang++
src=$PWD/build/macos-src
deps=$PWD/build/macos-deps
build=$PWD/build/macos-release
common=(-G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
(
    cd "$src"
    echo '03f9d7c191a837525c9cda6406af2f2e48be02b5e7eb03d949cc9f1e9ca41c8b  release-2.32.10' | shasum -a 256 -c -
    tar xf release-2.32.10
)
# No folder of this computer in the programs
plain="-ffile-prefix-map=$PWD/="
export CFLAGS=$plain CXXFLAGS=$plain OBJCFLAGS=$plain
cmake -S "$src/SDL-release-2.32.10" -B build/macos-sdl "${common[@]}" -DCMAKE_INSTALL_PREFIX="$deps" \
    -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST=OFF
cmake --build build/macos-sdl --target install -j3
unset CFLAGS CXXFLAGS OBJCFLAGS  # OpenSSL has its own
"$PWD/tools/release/openssl.sh" macos "$PWD/build/macos-openssl"
CFLAGS=$plain CXXFLAGS=$plain OBJCFLAGS=$plain cmake -S . -B "$build" "${common[@]}" -DCMAKE_PREFIX_PATH="$deps;$(brew --prefix)" \
    -DRERUN_RELEASE_BUILD="${RERUN_RELEASE_BUILD:-OFF}" -DRERUN_COMMIT="$(git rev-parse --short=8 HEAD)" -DRERUN_BUILD_DATE="$(date -u +%F)" \
    -DRERUN_REQUIRE_ONLINE=ON -DRERUN_WARNINGS_ARE_ERRORS=OFF -DOPENSSL_USE_STATIC_LIBS=ON \
    -DOPENSSL_CRYPTO_LIBRARY="$PWD/build/macos-openssl/lib/libcrypto.a" -DOPENSSL_INCLUDE_DIR="$PWD/build/macos-openssl/include" \
    -DVulkan_INCLUDE_DIR="$(brew --prefix vulkan-headers)/include" \
    -DVulkan_LIBRARY="$(brew --prefix vulkan-loader)/lib/libvulkan.dylib" \
    -DCMAKE_EXE_LINKER_FLAGS=-Wl,-headerpad_max_install_names
targets=(rerun_launcher rerun rerun_install_cli)
[[ ! -d tests ]] || targets+=(run_arena test_formats test_match test_catalogue test_controls test_udp test_spy)
cmake --build "$build" -j3 --target "${targets[@]}"
python3 tools/release/package_macos.py
