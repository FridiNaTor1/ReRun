#!/usr/bin/env python3
"""ReRun-Linux-x86_64.AppImage from a build of tools/release/build_linux.sh.

What is in it:
  AppRun, *.desktop, *.png      as every AppImage has them (dist/linux)
  usr/bin/rerun-launcher        starts first
  usr/bin/rerun                 the game, which the launcher starts
  usr/bin/rerun-package.txt     tells the launcher that it may replace the AppImage by a newer one
  usr/lib/libSDL2-2.0.so.0      found through the programs' $ORIGIN/../lib
  usr/share/doc/rerun           README, CHANGELOG, licences
Everything else comes from the player's system: glibc, libstdc++, the graphics driver, sound, zlib, and libcurl if it is there.
OpenSSL's libcrypto (Online games) is linked into the game.
"""
import argparse
import os
import pathlib
import re
import shutil
import subprocess

ROOT = pathlib.Path(__file__).resolve().parents[2]
NAME = 'ReRun-Linux-x86_64.AppImage'
ID = 'fo.fridinator.ReRun'
SYSTEM = {'linux-vdso.so.1', '/lib64/ld-linux-x86-64.so.2', 'libc.so.6', 'libm.so.6', 'libgcc_s.so.1', 'libstdc++.so.6', 'libvulkan.so.1', 'libz.so.1'}
OURS = {'libSDL2-2.0.so.0'}


def run(*args, **more):
    return subprocess.run([str(a) for a in args], check=True, **more)


def needs(program):
    out = run('patchelf', '--print-needed', program, capture_output=True, text=True).stdout.split()
    unknown = set(out) - SYSTEM - OURS
    if unknown:
        raise SystemExit(f'{program} needs {", ".join(unknown)}: package it, or name it as part of the system')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ('build', 'deps', 'output', 'tools'):
        parser.add_argument('--' + name, required=True, type=pathlib.Path)
    args = parser.parse_args()
    output = args.output.resolve()
    app = output / 'ReRun.AppDir'
    shutil.rmtree(app, ignore_errors=True)
    binaries, libraries, documents = app / 'usr/bin', app / 'usr/lib', app / 'usr/share/doc/rerun'
    for folder in (binaries, libraries, documents):
        folder.mkdir(parents=True)
    for name in ('rerun-launcher', 'rerun'):
        run('strip', '--strip-unneeded', '-o', binaries / name, args.build / 'bin' / name)
        needs(binaries / name)
        run('patchelf', '--force-rpath', '--set-rpath', '$ORIGIN/../lib', binaries / name)
    run('strip', '--strip-unneeded', '-o', libraries / 'libSDL2-2.0.so.0', (args.deps / 'lib/libSDL2-2.0.so.0').resolve())
    needs(libraries / 'libSDL2-2.0.so.0')
    version = re.search(r'^project\(ReRun VERSION (\S+)', (ROOT / 'CMakeLists.txt').read_text(), re.M).group(1)
    (binaries / 'rerun-package.txt').write_text(f'kind linux-appimage\nversion {version}\n')
    for name in ('README.md', 'CHANGELOG.md', 'LICENSE', 'THIRD_PARTY_NOTICES.md'):
        shutil.copy2(ROOT / name, documents / name)
    shutil.copytree(ROOT / 'licenses', documents / 'licenses')
    shutil.copy2(args.deps / 'src/SDL-release-2.32.10/LICENSE.txt', documents / 'licenses/SDL2.txt')

    entry = (ROOT / f'dist/linux/{ID}.desktop').read_text()
    (app / 'usr/share/applications').mkdir(parents=True)
    for place in (app, app / 'usr/share/applications'):
        (place / f'{ID}.desktop').write_text(entry)
    for size in (16, 24, 32, 48, 64, 128, 256, 512):
        place = app / f'usr/share/icons/hicolor/{size}x{size}/apps'
        place.mkdir(parents=True)
        shutil.copy2(ROOT / f'launcher/assets/icon/{size}.png', place / f'{ID}.png')
    shutil.copy2(ROOT / 'launcher/assets/icon/256.png', app / f'{ID}.png')
    start = app / 'AppRun'
    start.write_text('#!/bin/sh\nexec "$(dirname -- "$(readlink -f -- "$0")")/usr/bin/rerun-launcher" "$@"\n')
    start.chmod(0o755)

    building = output / (NAME + '.building')
    run(args.tools / 'appimagetool', '--no-appstream', '--runtime-file', args.tools / 'runtime-x86_64', app, building,
        env=dict(os.environ, ARCH='x86_64', APPIMAGE_EXTRACT_AND_RUN='1'))
    building.replace(output / NAME)
    print(output / NAME, (output / NAME).stat().st_size)


if __name__ == '__main__':
    main()
