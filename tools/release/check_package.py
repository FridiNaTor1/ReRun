#!/usr/bin/env python3
"""What is in a package: everything that belongs there, and nothing else (RELEASING.md).

  check_package.py PACKAGE...      the files of a release (RELEASING.md), the Android one also unsigned or for tests
"""
import pathlib
import re
import struct
import subprocess
import sys
import tempfile
import zipfile

ID = 'fo.fridinator.ReRun'
DOCUMENTS = ['README.md', 'CHANGELOG.md', 'LICENSE', 'THIRD_PARTY_NOTICES.md', 'licenses/SDL2.txt', 'licenses/OpenSSL.txt', 'licenses/fonts/.+', 'licenses/stb/License.txt', 'licenses/zstd/License.txt', 'licenses/kenney-input-prompts/License.txt']
APPIMAGE = ['AppRun', ID + r'\.desktop', ID + r'\.png', r'\.DirIcon', 'usr/bin/rerun', 'usr/bin/rerun-launcher', r'usr/bin/rerun-package\.txt', r'usr/lib/libSDL2-2\.0\.so\.0',
            rf'usr/share/applications/{ID}\.desktop', rf'usr/share/icons/hicolor/(\d+)x\1/apps/{ID}\.png'] + ['usr/share/doc/rerun/' + d for d in DOCUMENTS]
WINDOWS = [r'ReRun\.exe', r'bin/rerun\.exe', r'bin/rerun-launcher\.exe', r'bin/rerun_install\.exe', r'bin/rerun-package\.txt', r'bin/rerun-portable\.txt',
           r'licenses/zlib\.txt', r'licenses/LLVM-MinGW\.txt',
           r'bin/SDL2\.dll', r'bin/libc\+\+\.dll', r'bin/libunwind\.dll'] + DOCUMENTS
ANDROID = [r'AndroidManifest\.xml', r'resources\.arsc', r'classes\.dex', r'res/.+\.png', r'lib/arm64-v8a/librerun\.so', r'lib/arm64-v8a/librerun-launcher\.so', r'lib/arm64-v8a/libSDL2\.so'
           ] + ['assets/' + d for d in DOCUMENTS if d not in ('README.md', 'CHANGELOG.md')]
SIGNATURE = r'META-INF/.+'  # of an APK, where there is one
MACOS = [r'Contents/Info\.plist', r'Contents/_CodeSignature/CodeResources', r'Contents/MacOS/rerun', r'Contents/MacOS/rerun-launcher', r'Contents/MacOS/rerun_install',
         r'Contents/Frameworks/libSDL2.*\.dylib', r'Contents/Frameworks/libvulkan.*\.dylib', r'Contents/Frameworks/libMoltenVK\.dylib', r'Contents/Resources/rerun\.icns',
         r'Contents/Resources/rerun-package\.txt', r'Contents/Resources/vulkan/icd\.d/MoltenVK_icd\.json', r'Contents/Resources/licenses/molten-vk-.+',
         r'Contents/Resources/licenses/vulkan-loader-.+'] + ['Contents/Resources/' + d for d in DOCUMENTS]
GAMES = ('usr/bin/rerun', 'bin/rerun.exe', 'lib/arm64-v8a/librerun.so', 'Contents/MacOS/rerun')
# Parts that a build leaves out without a word when a library is not there: what stands in the program with them, and what is missing without
PARTS = [(name, *part) for name in GAMES for part in (
    (b'WarriorSpy account v1', 'Online games (OpenSSL)'),  # game/online/spy/account.cpp
    (b'Xiph.Org libVorbis', 'music with the files of the PS3 version (Vorbis)'))]
PARTS += [('usr/lib/libSDL2-2.0.so.0', part, f'{part.decode()} in SDL') for part in (
    b'libwayland-client.so', b'libdecor-0.so', b'libX11.so', b'libpulse', b'libpipewire-0.3.so', b'libasound.so', b'libudev.so', b'libdbus-1.so', b'hidraw')]
PARTS += [('bin/SDL2.dll', part, f'{part.decode(code)} in SDL') for part, code in (
    (b'wasapi', 'ascii'), (b'directsound', 'ascii'), ('XInput1_4.dll'.encode('utf-16-le'), 'utf-16-le'), ('hid.dll'.encode('utf-16-le'), 'utf-16-le'), (b'vulkan-1.dll', 'ascii'))]
# Folders of a computer that built it, and keys
FORBIDDEN = re.compile(rb'/home/[a-z]\w+/|/Users/\w+/|C:\\Users\\|-----BEGIN [A-Z ]*PRIVATE KEY')

# What the C++ library of LLVM/MinGW says about itself, also where it is linked into the game: the folder of those who published it
LLVM_MINGW = b'/home/runner/work/llvm-mingw/llvm-mingw/llvm-project/libcxxabi/src/'


def check(files, belongs):
    wrong = [f'does not belong there: {name}' for name in files if not any(re.fullmatch(one, name) for one in belongs)]
    wrong += [f'is missing: {one}' for one in belongs if not any(re.fullmatch(one, name) for name in files)]
    wrong += [f'{name} was built without {what}' for name, part, what in PARTS if part not in files.get(name, part)]
    # The libraries are in bin, where Windows does not look for the program above
    wrong += [f'ReRun.exe needs {name[4:]}' for name in files if name.endswith('.dll') and name[4:].encode() in files.get('ReRun.exe', b'')]
    for name, data in files.items():
        if name.endswith(('.exe', '.dll')): data = data.replace(LLVM_MINGW, b'')
        for found in {m.group(0) for m in FORBIDDEN.finditer(data)}:
            wrong.append(f'{name} has {found.decode("latin-1")!r} in it')
    return wrong


def contents(package):
    if package.suffix in ('.zip', '.apk'):
        with zipfile.ZipFile(package) as z:
            files = {i.filename: z.read(i) for i in z.infolist() if not i.is_dir()}
        if package.suffix == '.apk':
            return {name: data for name, data in files.items() if not re.fullmatch(SIGNATURE, name)}, ANDROID
        folders = {name.split('/')[0] for name in files}
        if len(folders) != 1:
            raise SystemExit(f'{package}: everything has to be in one folder')
        return {name.split('/', 1)[1]: data for name, data in files.items()}, MACOS if folders == {'ReRun.app'} else WINDOWS
    if struct.unpack('<4s4x3s', package.read_bytes()[:11]) != (b'\x7fELF', b'AI\x02'):
        raise SystemExit(f'{package} is not an AppImage')
    with tempfile.TemporaryDirectory() as folder:
        subprocess.run([str(package.resolve()), '--appimage-extract'], cwd=folder, check=True, capture_output=True)
        root = pathlib.Path(folder) / 'squashfs-root'
        return {str(p.relative_to(root)): p.read_bytes() for p in root.rglob('*') if p.is_file()}, APPIMAGE


def main():
    if not sys.argv[1:] or sys.argv[1].startswith('-'):
        raise SystemExit(__doc__)
    bad = False
    for package in map(pathlib.Path, sys.argv[1:]):
        files, belongs = contents(package)
        wrong = check(files, belongs)
        bad |= bool(wrong)
        print(f'{package.name}: {package.stat().st_size / 1e6:.1f} MB, {len(files)} files, {"in order" if not wrong else "not in order"}')
        for line in wrong:
            print('  ' + line)
    sys.exit(bad)


if __name__ == '__main__':
    main()
