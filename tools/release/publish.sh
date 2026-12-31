#!/usr/bin/env bash
# publish.sh [--with-macos]: the last step of the workflow Release. Takes the packages from work/, checks them once more, writes
# ReRun-update.json and SHA256SUMS and publishes the release v$VERSION. With --with-macos it adds the Mac's package to that release.
# Environment: VERSION GH_TOKEN GITHUB_REPOSITORY GITHUB_SHA; with DRY_RUN=1 nothing is published
set -euo pipefail
cd "$(dirname "$0")/../.."
tag=v$VERSION
files=(ReRun-Linux-x86_64.AppImage ReRun-Windows-x64-Portable.zip ReRun-Android.apk)
require=(--require linux-appimage --require windows-portable --require android-apk)
python3 tools/release/release_info.py notes --version "$VERSION" > NOTES.md
if [[ ${1:-} == --with-macos ]]; then
    files+=(ReRun-macOS-arm64.zip)
    require+=(--require macos-arm64)
else
    sed -i '/ReRun-macOS-arm64.zip/s/.*/| macOS 15 or later on Apple Silicon | follows here as soon as it is built |/' NOTES.md
fi
mkdir release
for file in "${files[@]}"; do cp "work/$file" release/; done
chmod +x release/*.AppImage  # an artifact keeps no permissions
(cd release && python3 ../tools/release/check_package.py "${files[@]}")
python3 tools/release/release_info.py notes --changes-only --version "$VERSION" > CHANGES.md
python3 tools/release/release_manifest.py release --version "$VERSION" --commit "${GITHUB_SHA:0:8}" --notes-file CHANGES.md "${require[@]}"
[[ -z ${DRY_RUN:-} ]] || { echo 'nothing is published'; exit 0; }
if gh release view "$tag" --repo "$GITHUB_REPOSITORY" > /dev/null 2>&1; then
    # The others are out already
    gh release upload "$tag" release/ReRun-macOS-arm64.zip release/ReRun-update.json release/SHA256SUMS --clobber --repo "$GITHUB_REPOSITORY"
    gh release edit "$tag" --notes-file NOTES.md --repo "$GITHUB_REPOSITORY"
else
    gh release create "$tag" release/* --target "$GITHUB_SHA" --title "ReRun $VERSION" --notes-file NOTES.md --latest --repo "$GITHUB_REPOSITORY"
fi
