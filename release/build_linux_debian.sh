#!/bin/bash
set -ex
cd "$(dirname ${BASH_SOURCE[0]})"
. build_common
cd .. # root project dir

if [[ $# != 1 ]]
then
    echo "Syntax: $0 <arch>" >&2
    exit 1
fi

ARCH="$1"
LINUX_BUILD_DIR="$WORK_DIR/build-linux-debian-testing-$ARCH"

# Bundle the same adb as the portable builds, so that the client works without
# a system-wide adb installation
app/deps/adb_linux.sh linux native shared
ADB_INSTALL_DIR="$PWD/app/deps/work/install/adb-linux"

# Debian testing provides SDL3, ffmpeg and libusb, link against the system
# libraries instead of building them from sources (unlike build_linux.sh)
rm -rf "$LINUX_BUILD_DIR"
meson setup "$LINUX_BUILD_DIR" \
    --buildtype=release \
    --strip \
    -Db_lto=true \
    -Dcompile_server=false \
    -Dportable=true
ninja -C "$LINUX_BUILD_DIR"

# libva is loaded at runtime, so that scrcpy also runs where it is not installed
if readelf -d "$LINUX_BUILD_DIR/app/scrcpy" | grep -qE 'NEEDED.*libva'
then
    echo "The scrcpy binary must not depend on libva," \
         "functions missing from app/src/vaapi_shim.c:" >&2
    nm -D --undefined-only "$LINUX_BUILD_DIR/app/scrcpy" \
        | awk '{print $2}' | grep -E '^(va|drm)[A-Z]' >&2
    exit 1
fi

# Group intermediate outputs into a 'dist' directory
mkdir -p "$LINUX_BUILD_DIR/dist"
cp "$LINUX_BUILD_DIR"/app/scrcpy "$LINUX_BUILD_DIR/dist/"
cp app/data/scrcpy.png "$LINUX_BUILD_DIR/dist/"
cp app/data/disconnected.png "$LINUX_BUILD_DIR/dist/"
cp app/scrcpy.1 "$LINUX_BUILD_DIR/dist/"
cp LICENSE "$LINUX_BUILD_DIR/dist"
cp -r "$ADB_INSTALL_DIR"/. "$LINUX_BUILD_DIR/dist/"
