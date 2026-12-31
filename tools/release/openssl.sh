#!/usr/bin/env bash
# OpenSSL's libcrypto for a package, static and with only what game/online uses: X25519, HKDF, SHA-256, HMAC, ChaCha20-Poly1305 and
# random numbers (which take AES along). The local builds and the workflows all come here.
#   openssl.sh windows|android|macos|linux FOLDER    makes FOLDER/lib/libcrypto.a and FOLDER/include/openssl
#   openssl.sh fetch                                 only loads the source
#   windows needs RERUN_MINGW_ROOT, android ANDROID_NDK_ROOT. The source stays in build/openssl-src; what is built already is not built again.
set -euo pipefail
here=$PWD
cd "$(dirname "$0")/../.."
version=3.5.5
hash=4ca7d770686ae621c88c78ee20a49c11aaa984c354ed038137ba87850e5386b8  # of the tag's archive
target=${1:?openssl.sh windows|android|macos|linux FOLDER}
if [[ $target != fetch ]]; then
    folder=${2:?openssl.sh $target FOLDER}
    [[ $folder == /* ]] || folder=$here/$folder  # as the caller means it
    mkdir -p "$folder"
fi
script=$PWD/tools/release/openssl.sh
sources=$PWD/build/openssl-src
archive=$sources/openssl-$version.tar.gz
sum() { if command -v sha256sum >/dev/null; then sha256sum "$@"; else shasum -a 256 "$@"; fi; }

mkdir -p "$sources"
if [[ ! -f $archive ]]; then
    curl -fsSL --retry 3 "https://codeload.github.com/openssl/openssl/tar.gz/refs/tags/openssl-$version" -o "$archive.part"
    mv "$archive.part" "$archive"
fi
echo "$hash  $archive" | sum -c - >/dev/null || { echo "Wrong SHA-256 for $archive" >&2; exit 1; }
[[ $target != fetch ]] || exit 0

prefix=$(cd "$folder" && pwd)
case $target in
    windows)
        export PATH="${RERUN_MINGW_ROOT:?Set RERUN_MINGW_ROOT to LLVM/MinGW}/bin:$PATH" CC=clang AR=ar RANLIB=ranlib
        compiler=x86_64-w64-mingw32-clang
        what=(mingw64 --cross-compile-prefix=x86_64-w64-mingw32-) ;;
    android)
        : "${ANDROID_NDK_ROOT:?Set ANDROID_NDK_ROOT}"
        export ANDROID_NDK_ROOT PATH="$ANDROID_NDK_ROOT/toolchains/llvm/prebuilt/linux-x86_64/bin:$PATH"
        compiler=clang
        what=(android-arm64 -D__ANDROID_API__=28) ;;
    macos)
        compiler=${CC:-clang}
        what=(darwin64-arm64 "-mmacosx-version-min=${MACOSX_DEPLOYMENT_TARGET:-15.0}") ;;
    linux)
        compiler=${CC:-cc}
        what=(linux-x86_64) ;;
    *) echo "unknown: $target" >&2; exit 2 ;;
esac
made=$({ cat "$script"; "$compiler" --version; echo "${what[*]}"; } | sum | cut -d' ' -f1)
if [[ -f $prefix/lib/libcrypto.a && $(cat "$prefix/openssl-made.txt" 2>/dev/null) == "$made" ]]; then
    echo "libcrypto $version is ready in $prefix"
    exit 0
fi

work=$PWD/build/openssl-$target
rm -rf "$work"
mkdir -p "$work"
tar -xzf "$archive" -C "$work" --strip-components=1
cd "$work"
# No openssl.cnf is read by itself: its folder would be compiled in, and anybody could make one of that name.
# The library names no folder and no time of the computer that built it.
without=(shared module dso engine apps tests docs asm ssl tls dtls quic autoload-config filenames err ui-console async sock deprecated legacy comp
    argon2 aria bf blake2 camellia cast cmp cms ct des dh dsa ec2m ecdh ecdsa gost idea integrity-only-ciphers md4 mdc2 ml-dsa ml-kem multiblock ocb ocsp
    psk rc2 rc4 rfc3779 rmd160 scrypt seed siphash siv slh-dsa sm2 sm3 sm4 srp srtp ts whirlpool http thread-pool)
export SOURCE_DATE_EPOCH=0
perl Configure "${what[@]}" "${without[@]/#/no-}" --release --prefix=/usr/local --openssldir=/usr/local/ssl --libdir=lib -Os -ffunction-sections -fdata-sections >configure.log 2>&1 ||
    { cat configure.log >&2; exit 1; }
make -j"${JOBS:-3}" build_generated >build.log 2>&1 && make -j"${JOBS:-3}" libcrypto.a >>build.log 2>&1 || { tail -40 build.log >&2; exit 1; }
rm -rf "$prefix/include/openssl"
mkdir -p "$prefix/lib" "$prefix/include"
cp libcrypto.a "$prefix/lib/"
cp -r include/openssl "$prefix/include/"
echo "$made" >"$prefix/openssl-made.txt"
cd ..
rm -rf "$work"
echo "libcrypto $version is ready in $prefix"
