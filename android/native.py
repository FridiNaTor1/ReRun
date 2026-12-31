#!/usr/bin/env python3
"""Build the ARM64 command-line replay tool or the Android native game."""
from datetime import datetime, timezone
import hashlib
import os
from pathlib import Path
import subprocess
import tarfile

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
SDK = Path(os.environ.get("ANDROID_HOME", Path.home() / "Android/Sdk"))
NDK = SDK / "ndk/29.0.14206865"
OUT = BUILD / "android-arm64"
CRYPTO = BUILD / "android-openssl"
SDL = BUILD / "android-src/SDL-release-2.32.10"


def run(*command):
    subprocess.run(command, cwd=ROOT, check=True)


def prepare_sdl():
    archive = BUILD / "android-src/release-2.32.10"
    if not archive.exists():
        archive = BUILD / "windows-src/release-2.32.10"
    if hashlib.sha256(archive.read_bytes()).hexdigest() != "03f9d7c191a837525c9cda6406af2f2e48be02b5e7eb03d949cc9f1e9ca41c8b":
        raise SystemExit("Unexpected SDL2 source archive")
    if not SDL.exists():
        with tarfile.open(archive) as source:
            source.extractall(SDL.parent, filter="data")


def about(release):
    """What the launcher's page about itself says. Only a release looks for newer ones."""
    if not release:
        return ["-DRERUN_RELEASE_BUILD=OFF", "-DRERUN_COMMIT=", "-DRERUN_BUILD_DATE="]
    commit = subprocess.check_output(["git", "rev-parse", "--short=8", "HEAD"], cwd=ROOT, text=True).strip()
    return ["-DRERUN_RELEASE_BUILD=ON", f"-DRERUN_COMMIT={commit}", f"-DRERUN_BUILD_DATE={datetime.now(timezone.utc):%F}"]


def native(*targets, release=False):
    prepare_sdl()
    os.environ["ANDROID_NDK_ROOT"] = str(NDK)
    run(ROOT / "tools/release/openssl.sh", "android", CRYPTO)
    run("cmake", "-S", ROOT, "-B", OUT, "-G", "Ninja",
        f"-DCMAKE_TOOLCHAIN_FILE={NDK}/build/cmake/android.toolchain.cmake",
        "-DANDROID_ABI=arm64-v8a", "-DANDROID_PLATFORM=android-28", "-DANDROID_STL=c++_static",
        "-DCMAKE_BUILD_TYPE=RelWithDebInfo", "-DCMAKE_CXX_COMPILER_LAUNCHER=ccache",
        "-DRERUN_REQUIRE_ONLINE=ON", *(["-DRERUN_WARNINGS_ARE_ERRORS=OFF"] if release else []), "-DOPENSSL_USE_STATIC_LIBS=ON",
        f"-DOPENSSL_CRYPTO_LIBRARY={CRYPTO}/lib/libcrypto.a", f"-DOPENSSL_INCLUDE_DIR={CRYPTO}/include",
        "-DRERUN_BUILD_TESTS=OFF", f"-DRERUN_SDL={SDL}",
        *about(release),
        "-DRERUN_FRAME_TIMES=" + os.environ.get("RERUN_FRAME_TIMES", "OFF"))
    run("cmake", "--build", OUT, "-j3", "--target", *targets)


if __name__ == "__main__":
    native("run_arena")
