#!/usr/bin/env python3
"""The version and the text of a release (RELEASING.md).

  release_info.py version              from CMakeLists.txt, the one place where it is set
  release_info.py check                CHANGELOG.md has a section for it
  release_info.py notes [--changes-only] [--version V]
                                       the text of the release: that section, then the downloads; the section alone is
                                       what the launcher shows as new
"""
import argparse
import pathlib
import re

ROOT = pathlib.Path(__file__).resolve().parents[2]
DOWNLOADS = """
## Downloads

| For | File |
|---|---|
| Linux and Steam Deck: make it executable and start it | `ReRun-Linux-x86_64.AppImage` |
| Windows: unpack it anywhere and start `rerun-launcher.exe` | `ReRun-Windows-x64-Portable.zip` |
| macOS 15 or later on Apple Silicon: unpack it and move the app to Applications | `ReRun-macOS-arm64.zip` |
| Android 9 or later, 64-bit ARM | `ReRun-Android.apk` |

**You need your own copy of Cel Damage**: there is nothing of the game in the packages, the launcher installs it from your copy. Which ones it can read, and what to do when Windows or the Mac
warns at the first start, is in the [README](https://github.com/FridiNaTor1/ReRun#readme).

The launcher keeps itself up to date. `SHA256SUMS` has the checksums. Join the conversation on the [WarriorSpy Discord](https://discord.gg/yAqEFXQV2f).
"""


def project_version():
    found = re.search(r'^project\(ReRun VERSION (\d+\.\d+\.\d+)', (ROOT / 'CMakeLists.txt').read_text(), re.M)
    if not found:
        raise SystemExit('no version in CMakeLists.txt')
    return found.group(1)


def section(version):
    text = (ROOT / 'CHANGELOG.md').read_text(encoding='utf-8')
    found = re.search(rf'^## {re.escape(version)}\b[^\n]*\n(.*?)(?=^## |\Z)', text, re.M | re.S)
    if not found or not found.group(1).strip():
        raise SystemExit(f'CHANGELOG.md has nothing about {version}')
    return found.group(1).strip() + '\n'


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('what', choices=('version', 'check', 'notes'))
    parser.add_argument('--version')
    parser.add_argument('--changes-only', action='store_true')
    args = parser.parse_args()
    version = args.version or project_version()
    if args.what == 'version':
        print(version)
    elif args.what == 'check':
        section(version)
        print(f'{version}: ready')
    else:
        text = section(version) + ('' if args.changes_only else DOWNLOADS)
        print(text, end='')


if __name__ == '__main__':
    main()
