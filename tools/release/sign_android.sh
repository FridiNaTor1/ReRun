#!/usr/bin/env bash
# Signs with the release key (RELEASING.md). The signing tool asks for the password if RERUN_ANDROID_PASSWORD is not set.
set -euo pipefail
input=${1:?Usage: sign_android.sh ReRun-Android-unsigned.apk}
output=$(dirname "$input")/ReRun-Android.apk
tools=${ANDROID_HOME:-"$HOME/Android/Sdk"}/build-tools/36.0.0
[[ -f "$input" && ! -e "$output" ]] || { echo 'Missing unsigned APK or output already exists' >&2; exit 1; }
"$tools/zipalign" -c 4 "$input"
pass=()
[[ -z ${RERUN_ANDROID_PASSWORD:-} ]] || pass=(--ks-pass env:RERUN_ANDROID_PASSWORD)
"$tools/apksigner" sign --ks "${RERUN_ANDROID_KEYSTORE:?Set the local release keystore path}" \
    --ks-key-alias "${RERUN_ANDROID_ALIAS:?Set the signing alias}" "${pass[@]}" --out "$output" "$input"
"$tools/apksigner" verify "$output"
