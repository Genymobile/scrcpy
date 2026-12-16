#!/bin/bash
set -ex
cd "$(dirname ${BASH_SOURCE[0]})"
. build_common

cd "$OUTPUT_DIR"
files=(
    "scrcpy-server-$VERSION"
    "scrcpy-linux-x86_64-$VERSION.tar.gz"
    "scrcpy-win32-$VERSION.zip"
    "scrcpy-win64-$VERSION.zip"
)

# release.sh only builds the server, Linux x86_64, win32 and win64.
if [[ "$1" != --local ]]
then
    files+=(
        "scrcpy-winarm64-$VERSION.zip"
        "scrcpy-macos-aarch64-$VERSION.tar.gz"
        "scrcpy-macos-x86_64-$VERSION.tar.gz"
    )
fi

checksums=$(sha256sum "${files[@]}")
printf '%s\n' "$checksums" | tee SHA256SUMS.txt
echo "Release checksums generated in $PWD/SHA256SUMS.txt"
