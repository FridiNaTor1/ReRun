# Building ReRun

ReRun is C++20 with CMake. Everything else is in the repository or named here. No file of the game is needed for building.

## Linux

Needed: a C++20 compiler (GCC 12 or later, Clang 17 or later), CMake 3.22, Ninja, SDL2 (2.24 or later), zlib, OpenSSL's libcrypto (3.0 or later, for Online games), the Vulkan headers and loader, `glslc` (shaderc),
and libvorbisfile if the HD version's music shall be heard.

    cmake --preset linux-release
    cmake --build --preset linux-release
    build/linux-release/bin/rerun-launcher

`linux-debug` is the same with AddressSanitizer and UndefinedBehaviorSanitizer.

The AppImage of a release is made in a container with Ubuntu 22.04, see [RELEASING.md](RELEASING.md).

## Windows x64

Built on Linux with [LLVM-MinGW](https://github.com/mstorsjo/llvm-mingw) (UCRT, 20260616), ccache and Python 3. `cmake -P cmake/vorbis.cmake` loads the sources of Ogg and Vorbis, `tools/release/openssl.sh` those of OpenSSL.
Put three more into `build/windows-src` under these names; `deps.sh` checks their SHA-256:

| Name | Source |
|---|---|
| release-2.32.10 | https://codeload.github.com/libsdl-org/SDL/tar.gz/refs/tags/release-2.32.10 |
| v1.3.1 | https://codeload.github.com/madler/zlib/tar.gz/refs/tags/v1.3.1 |
| vulkan-1.def | https://raw.githubusercontent.com/KhronosGroup/Vulkan-Loader/v1.4.321/loader/vulkan-1.def |

    export RERUN_MINGW_ROOT=/path/to/llvm-mingw
    cmake -P cmake/vorbis.cmake
    tools/windows/deps.sh
    cmake --preset windows-cross -DCMAKE_CXX_COMPILER_LAUNCHER=ccache
    cmake --build --preset windows-cross
    python3 tools/windows/package.py

The ZIP is in `build/windows-cross`.
`rerun-portable.txt` beside the programs makes them keep everything in their own folder.

## Android (ARM64)

Built on Linux with the Android SDK (platform 36, build-tools 36.0.0, NDK 29.0.14206865), a JDK, Python 3.12, Ninja, ccache, glslc and `rsvg-convert` (librsvg). SDL's archive from the table above goes to `build/android-src`.

    export ANDROID_HOME=/path/to/the/sdk
    cmake -P cmake/vorbis.cmake
    python3 android/build.py                 # build/apk/ReRun-arm64-debug.apk, signed with a key for tests
    python3 android/build.py --unsigned      # build/apk/ReRun-Android-unsigned.apk, for tools/release/sign_android.sh

## Mac (Apple Silicon)

With Xcode 26 and [Homebrew](https://brew.sh) on macOS 15 or later. SDL's archive goes to `build/macos-src`.

    brew install cmake ninja ccache librsvg shaderc vulkan-headers vulkan-loader molten-vk
    cmake -P cmake/vorbis.cmake
    bash tools/release/build_macos.sh
    bash tools/release/check_macos.sh

`build/macos-release/ReRun-macOS-arm64.zip` has the app with SDL, the Vulkan loader and MoltenVK inside. It is signed ad hoc and not notarized.

## One simulation for all

The simulation has to give the same bits on every system, or players would part from each other: 30 steps a second, no clock, no order of pointers, our own sines.

## The programs

`rerun-launcher` installs the game and starts it. Without a window: `--install SOURCE`, `--list`, `--verify`, `--check-update`, `--version`.
`rerun_install install SOURCE FOLDER` and `rerun_install verify FOLDER` do the same without the launcher, for any folder.

`rerun --data FOLDER` is the game itself; `--later FOLDER` adds a later version to the Xbox version. Profiles and settings are in `~/.local/share/ReRun/profiles` (`--saves FOLDER` for another place).
`rerun --help` lists all options. The most useful ones:

| | |
|---|---|
| `--replay FILE` | shows a recording again, and tells the second in which it goes another way |
| `--level dw_TR1_Arena --mode smacks --player Skully` | goes past the menus into a match. `--player` once for each player, `--mode` `smacks`, `race`, `flags`, `team-smacks`, `team-race` or `pickup` |
| `--demo`, `--no-computers`, `--rules xbox`, `--seed HEX` | nobody plays; no computer drivers; the original's rules; the same match again |
| `--record FILE`, `--keep FILE` | keeps the first match; the last match that was played from the menus |
| `--size 1920x1080`, `--samples 4`, `--rate 60`, `--no-vsync` | the picture |
| `--hidden --screenshot FILE N`, `--press 10:a,20:down` | no window, and picture N goes to a file; presses keys at some pictures |
| `--warriorspy FILE` | another server for Online games |

Without `--view` such a match starts with a free camera: W A S D, Q and E move it, the mouse with a button held turns it, V goes to the players' cameras, N, M and C to the next arena, event and car, H shows the help.

`rerun_files DISC list|unpack|picture|sound|speech|cutscene|beats ...` looks into the game's files. What it writes belongs to the game: never into git.

## Where is what

| Folder | |
|---|---|
| engine | window, input, sound, Vulkan, file formats: nothing of the game |
| game/pita, game/data, game/world, game/funcs, game/physics | the game's objects, the arenas, what each thing does, and the physics |
| game/match, game/online | a match and its recording; the session, the lobby and WarriorSpy |
| game/view, game/shell, game/sound | the picture, the menus, the sound |
| launcher | the installer, updates and its pages |
| tools | looking into the game's files, and making the packages |
| images | ReRun's logo |

Comments often name an address, such as 0x12a880 in the Xbox program (USA), or one of the PS2 or HD program. There the original does what the line beside it does.

A new language is a file like `launcher/lang/ENG.txt` and one like `game/data/text/port-ENG.txt`; nothing else has to change.
