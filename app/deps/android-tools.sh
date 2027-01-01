#!/usr/bin/env bash
set -ex
. $(dirname ${BASH_SOURCE[0]})/_init
process_args "$@"

# Google only provides x86_64 Linux platform-tools, so on other architectures
# adb is built from source, using the standalone build system of android-tools
# <https://github.com/nmeum/android-tools>.

VERSION=37.0.0p1
URL="https://github.com/nmeum/android-tools/releases/download/$VERSION/android-tools-$VERSION.tar.xz"
SHA256SUM=2c6de1abe16b211c7d9f59276217e14fd9e0e18b20e331d3c84358f5dffd576e

PROJECT_DIR="android-tools-$VERSION"
FILENAME="$PROJECT_DIR.tar.xz"

# The Rust dependencies of the mDNS backend of adb
VENDOR_URL="https://github.com/nmeum/android-tools/releases/download/$VERSION/android-tools-$VERSION-vendor.tar.xz"
VENDOR_SHA256SUM=0ab5d7b24cb20365f9dfeddace6720095b2f4a86e4eb69ee2cfc3465115c4f9a
VENDOR_FILENAME="$PROJECT_DIR-vendor.tar.xz"

cd "$SOURCES_DIR"

if [[ -d "$PROJECT_DIR" ]]
then
    echo "$PWD/$PROJECT_DIR" found
else
    get_file "$URL" "$FILENAME" "$SHA256SUM"
    tar xf "$FILENAME"  # First level directory is "$PROJECT_DIR"
    get_file "$VENDOR_URL" "$VENDOR_FILENAME" "$VENDOR_SHA256SUM"
    tar xf "$VENDOR_FILENAME" -C "$PROJECT_DIR"
fi

mkdir -p "$BUILD_DIR/$PROJECT_DIR"
cd "$BUILD_DIR/$PROJECT_DIR"

if [[ -d "$DIRNAME" ]]
then
    echo "'$PWD/$DIRNAME' already exists, not reconfigured"
    cd "$DIRNAME"
else
    mkdir "$DIRNAME"
    cd "$DIRNAME"

    # Only use the dependencies built by the other scripts, never the system
    # libraries, so that adb is as portable as the Google binary
    export PKG_CONFIG_LIBDIR="$INSTALL_DIR/$DIRNAME/lib/pkgconfig"

    conf=(
        -DCMAKE_PREFIX_PATH="$INSTALL_DIR/$DIRNAME"
        # The dependencies are static libraries
        -DPKG_CONFIG_ARGN=--static
        -DCMAKE_BUILD_TYPE=Release
        -DCMAKE_EXE_LINKER_FLAGS="-static-libstdc++ -static-libgcc -s"
        # Like the Google binary, use the libusb bundled with adb (without udev)
        -DANDROID_TOOLS_USE_BUNDLED_LIBUSB=ON
        -DANDROID_TOOLS_USE_BUNDLED_FMT=ON
        -DANDROID_TOOLS_USE_BUNDLED_CORROSION=ON
        -DANDROID_TOOLS_ADB_ENABLE_MDNS=ON
    )

    cmake "$SOURCES_DIR/$PROJECT_DIR" "${conf[@]}"
fi

cmake --build . -j"$NPROC" --target adb

mkdir -p "$INSTALL_DIR/adb-linux"
cp vendor/adb "$INSTALL_DIR/adb-linux/"
