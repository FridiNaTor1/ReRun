#!/usr/bin/env python3
"""ReRun-update.json and SHA256SUMS for a folder of packages (RELEASING.md).

  release_manifest.py FOLDER --version 0.2.0 [--commit HASH] [--date 2026-12-27T12:00:00Z] [--notes-file FILE] [--require KEY]...

ReRun-update.json is what launchers read when they look for a newer version (launcher/core/update.h).
"""
import argparse
import datetime
import hashlib
import json
import pathlib
import re

# The names stay the same in every release
PACKAGES = {
    'linux-appimage': 'ReRun-Linux-x86_64.AppImage',
    'windows-portable': 'ReRun-Windows-x64-Portable.zip',
    'macos-arm64': 'ReRun-macOS-arm64.zip',
    'android-apk': 'ReRun-Android.apk',
}
UPDATER = {'linux-appimage': 'linux-appimage', 'windows-portable': 'windows-portable', 'macos-arm64': 'macos-arm64'}


def sha256(path):
    with open(path, 'rb') as file:
        return hashlib.file_digest(file, 'sha256').hexdigest() if hasattr(hashlib, 'file_digest') else hashlib.sha256(file.read()).hexdigest()


def build(folder, version, commit='', date='', notes='', require=()):
    if not re.fullmatch(r'\d+\.\d+\.\d+', version):
        raise SystemExit(f'the version has to be x.y.z, not {version}')
    folder = pathlib.Path(folder)
    packages = {key: {'file': name, 'size': (folder / name).stat().st_size, 'sha256': sha256(folder / name)}
                for key, name in PACKAGES.items() if (folder / name).is_file()}
    missing = [key for key in require if key not in packages]
    if missing or not packages:
        raise SystemExit('packages are missing: ' + (', '.join(missing) or 'all of them'))
    manifest = {'format': 1, 'version': version, 'tag': 'v' + version, 'commit': commit, 'date': date, 'notes': notes, 'packages': packages,
                'updater': {kind: key for kind, key in UPDATER.items() if key in packages}}
    (folder / 'ReRun-update.json').write_text(json.dumps(manifest, indent=2) + '\n')
    names = sorted(p.name for p in folder.iterdir() if p.is_file() and p.name != 'SHA256SUMS')
    (folder / 'SHA256SUMS').write_text(''.join(f'{sha256(folder / name)}  {name}\n' for name in names))
    return manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('folder', type=pathlib.Path)
    parser.add_argument('--version', required=True)
    parser.add_argument('--commit', default='')
    parser.add_argument('--date', default=datetime.datetime.now(datetime.timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ'))
    parser.add_argument('--notes-file', type=pathlib.Path)
    parser.add_argument('--require', action='append', default=[])
    args = parser.parse_args()
    build(args.folder, args.version, args.commit, args.date, args.notes_file.read_text(encoding='utf-8').strip() if args.notes_file else '', args.require)
    print((args.folder / 'SHA256SUMS').read_text(), end='')


if __name__ == '__main__':
    main()
