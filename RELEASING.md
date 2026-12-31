# Releasing

The version is set in one place, `project(ReRun VERSION x.y.z)` in `CMakeLists.txt`. The launcher, the packages and the update file take it from there. What is new goes to the top of
`CHANGELOG.md` under `## x.y.z`, in words for players: it is the text of the release, and the launcher shows it as new. `tools/release/release_info.py check` says whether both fit.

`RERUN_PUBLISHED` in `launcher/CMakeLists.txt` is `true` in the public repository. While it is `false` the launcher asks nothing on the net, not even when "Look for new versions" is on.

## Linux

    podman run --rm -v "$PWD:/src" -w /src ubuntu:22.04 tools/release/build_linux.sh --apt

makes `dist/out/ReRun-Linux-x86_64.AppImage`: launcher, game and licences in one file, for x86-64 with glibc 2.35 or newer. SDL and OpenSSL's libcrypto are inside; the graphics driver, sound and libcurl are the player's own.
SDL, the Vulkan SDK, the decoder for the music of the PlayStation 3 version and the AppImage tools are loaded once, checked by their SHA-256 and kept in `build/`. Then:

    tools/release/check_package.py dist/out/ReRun-Linux-x86_64.AppImage

This says what is in the package that does not belong there, and what is missing. Files of the game are never in a package.
Without `libssl-dev` the build stops (`RERUN_REQUIRE_ONLINE`): elsewhere a build without OpenSSL only leaves Online games out. The same goes for that decoder.
It also refuses a package whose game or SDL was built without one of its parts, on every system.

The Windows, Android and macOS packages get their libcrypto from `tools/release/openssl.sh`, which their builds call by themselves: OpenSSL 3.5.5, loaded once, checked by its SHA-256 and built
static with only what Online games use, in about two minutes. It is kept in `build/*-openssl` and made again when the script or the compiler changes. For a newer OpenSSL change the version and the hash there.

## The files of a release

| For | File |
|---|---|
| Linux, Steam Deck | `ReRun-Linux-x86_64.AppImage` |
| Windows | `ReRun-Windows-x64-Portable.zip` |
| macOS on Apple Silicon | `ReRun-macOS-arm64.zip` |
| Android | `ReRun-Android.apk` |

    tools/release/release_info.py notes --changes-only > changes.md
    tools/release/release_manifest.py dist/out --version x.y.z --commit HASH --notes-file changes.md --require linux-appimage

adds `ReRun-update.json` and `SHA256SUMS`. The tag of the release is `vx.y.z`. The names have to stay: the launchers that are out there look for them.

## How the launcher finds a new version

It asks for the newest release at its start, if the player lets it, and reads `ReRun-update.json`. A package that may replace itself has `rerun-package.txt` beside its programs with `kind linux-appimage`,
`windows-portable` or `macos-arm64`; every other build only opens the web page. The new file is loaded beside the old one, checked by size and SHA-256 and then put in its place in one step. If anything
goes wrong the old one stays. Saved games, settings and the installed game are in other folders and are not touched.

## On GitHub

The workflow **Release** builds and checks all four packages, for every pull request and every push to `main`, or by hand. They are kept as artifacts of the run.

A push to `main` whose version has no tag yet is also published: the workflow makes the tag `vx.y.z` and the release with the packages, `ReRun-update.json`, `SHA256SUMS` and the text from `CHANGELOG.md`. So a new release
is a new version in `CMakeLists.txt`, its section in `CHANGELOG.md`, and a merge. A push with a version that is already out only builds.
GitHub's Mac machines can take long to come. The release goes out without waiting, and the Mac's package is added when it is built. If none came, run the failed jobs again.

The Mac app has an ad-hoc signature and is not notarized. The Android package needs the release key, always the same one, or phones refuse the next version. It is in the repository's secrets:

| Secret | |
|---|---|
| `RERUN_ANDROID_KEYSTORE_BASE64` | the keystore file, as base64 |
| `RERUN_ANDROID_ALIAS` | the name of the key in it |
| `RERUN_ANDROID_PASSWORD` | the password of the keystore and the key |

Without them a release stops. Pull requests build the package unsigned. To sign one by hand set `ANDROID_HOME`, `RERUN_ANDROID_KEYSTORE` (the file) and `RERUN_ANDROID_ALIAS`; the tool asks for the password:

    tools/release/sign_android.sh path/to/ReRun-Android-unsigned.apk
