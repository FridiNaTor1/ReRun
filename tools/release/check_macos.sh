#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
build=$PWD/build/macos-release
[[ ! -d tests ]] || ctest --test-dir "$build" -R '^test_(match|formats|catalogue|controls|udp|spy)$' --no-tests=error --output-on-failure
check=$(mktemp -d "$build/check.XXXXXX")
ditto -x -k "$build/ReRun-macOS-arm64.zip" "$check"
app="$check/ReRun.app"
plutil -lint "$app/Contents/Info.plist"
codesign --verify --strict --deep --verbose "$app"
for file in "$app"/Contents/{MacOS,Frameworks}/*; do
    lipo "$file" -verify_arch arm64
    otool -L "$file"
done
grep -q 'WarriorSpy account v1' "$app/Contents/MacOS/rerun" || { echo 'Online games is missing' >&2; exit 1; }
# No disc on a hosted runner. Check command-line startup away from the build tree.
cd "$check"
unset DYLD_LIBRARY_PATH DYLD_FALLBACK_LIBRARY_PATH VK_ICD_FILENAMES VK_DRIVER_FILES
"$app/Contents/MacOS/rerun-launcher" --version
"$app/Contents/MacOS/rerun" --help >usage.txt 2>&1 || test "$?" = 2
grep -F 'rerun --data' usage.txt
