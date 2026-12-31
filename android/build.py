#!/usr/bin/env python3
"""Build a debug APK or an unsigned release for local signing."""
import argparse
import os
import re
import tempfile
from zipfile import ZipFile, ZIP_DEFLATED

from native import BUILD, NDK, OUT, ROOT, SDK, SDL, native, prepare_sdl, run

APP = ROOT / "engine/platform/android"
APK = BUILD / "apk"
TOOLS = SDK / "build-tools/36.0.0"
JAR = SDK / "platforms/android-36/android.jar"
JAVA = SDL / "android-project/app/src/main/java"


def patch_sdl():
    # SDL2 needs explicit receiver flags on Android 14+. Keep the changes in the private Android source tree.
    manager = JAVA / "org/libsdl/app/HIDDeviceManager.java"
    text = manager.read_text()
    for name in ("mUsbBroadcast", "mBluetoothBroadcast"):
        call = f"mContext.registerReceiver({name}, filter"
        if call + ", " not in text:
            if call + ");" not in text:
                raise SystemExit("SDL2 receiver source has changed")
            text = text.replace(f"        {call});", f"""        if (Build.VERSION.SDK_INT >= 33)
            {call}, Context.RECEIVER_EXPORTED);
        else
            {call});""")
    manager.write_text(text)

    # The activity can release the native window while the render thread recreates its surface.
    source = SDL / "src/video/android/SDL_androidvulkan.c"
    text = source.read_text()
    if "Android_ActivityMutex_Lock" not in text:
        start = '    createInfo.window = windowData->native_window;'
        end = '    if (result != VK_SUCCESS) {'
        if text.count(start) != 1 or text.count(end) != 1:
            raise SystemExit("SDL2 surface source has changed")
        text = text.replace('#include "SDL_androidwindow.h"', '#include "SDL_androidwindow.h"\n#include "../../core/android/SDL_android.h"')
        text = text.replace(start, """    Android_ActivityMutex_Lock();
    createInfo.window = windowData->native_window;
    if (!createInfo.window) {
        Android_ActivityMutex_Unlock();
        SDL_SetError("Android window is unavailable");
        return SDL_FALSE;
    }""")
        source.write_text(text.replace(end, "    Android_ActivityMutex_Unlock();\n" + end))


def package(unsigned=False):
    resource = APK / "res/drawable-nodpi"
    resource.mkdir(parents=True, exist_ok=True)
    run("rsvg-convert", "-w", "432", "-o", resource / "rerun.png", APP.parent / "rerun.svg")
    run(TOOLS / "aapt2", "compile", "--dir", APK / "res", "-o", APK / "res.zip")
    version = re.search(r"project\(ReRun VERSION (\d+\.\d+\.\d+)", (ROOT / "CMakeLists.txt").read_text())[1]
    major, minor, patch = map(int, version.split("."))
    base = APK / "base.apk"
    run(TOOLS / "aapt2", "link", "-I", JAR, "--manifest", APP / "AndroidManifest.xml",
        *([] if unsigned else ["--debug-mode"]), "--version-name", version, "--version-code", str(major*1000000 + minor*1000 + patch),
        "-o", base, APK / "res.zip")
    classes = APK / "classes.jar"
    with tempfile.TemporaryDirectory(dir=APK) as tmp:
        run("javac", "--release", "11", "-classpath", JAR, "-d", tmp, *APP.glob("*.java"), *JAVA.rglob("*.java"))
        run("jar", "cf", classes, "-C", tmp, ".")
    run(TOOLS / "d8", "--lib", JAR, "--min-api", "28", "--output", APK, classes)
    strip = NDK / "toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip"
    with ZipFile(base, "a", ZIP_DEFLATED) as archive:
        archive.write(APK / "classes.dex", "classes.dex")
        for lib in (OUT / "sdl/libSDL2.so", OUT / "game/librerun.so", OUT / "launcher/librerun-launcher.so"):
            run(strip, "--strip-unneeded", "-o", APK / lib.name, lib)
            archive.write(APK / lib.name, "lib/arm64-v8a/" + lib.name)
        archive.write(SDL / "LICENSE.txt", "assets/licenses/SDL2.txt")
        for name in ("LICENSE", "THIRD_PARTY_NOTICES.md"):
            archive.write(ROOT / name, "assets/" + name)
        for file in sorted((ROOT / "licenses").rglob("*")):
            if file.is_file():
                archive.write(file, "assets/" + file.relative_to(ROOT).as_posix())
    aligned = APK / ("ReRun-Android-unsigned.apk" if unsigned else "aligned.apk")
    run(TOOLS / "zipalign", "-f", "4", base, aligned)
    if unsigned:
        run(TOOLS / "zipalign", "-c", "4", aligned)
        print(aligned)
        return
    key = APK / "debug.keystore"
    if not key.exists():
        run("keytool", "-genkeypair", "-keystore", key, "-alias", "androiddebugkey",
            "-storepass", "android", "-keypass", "android", "-keyalg", "RSA", "-validity", "10000",
            "-dname", "CN=Android Debug,O=Android,C=US")
    signed = APK / "ReRun-arm64-debug.apk"
    run(TOOLS / "apksigner", "sign", "--ks", key, "--ks-pass", "pass:android", "--out", signed, aligned)
    run(TOOLS / "apksigner", "verify", signed)
    print(signed)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--unsigned", action="store_true", help="release APK without a debug flag or signature")
    args = parser.parse_args()
    if args.unsigned:
        os.environ["RERUN_FRAME_TIMES"] = "OFF"
    prepare_sdl()
    patch_sdl()
    native("rerun_launcher", "rerun", release=args.unsigned)
    package(args.unsigned)
