# Optional interactive multi-device launcher (Windows draft)

This directory is a standalone proof-of-concept Windows launcher. It is not
linked by the Meson build and it does not change the Android scrcpy executable.
It is part of the same draft contribution as `contrib/linux-desktop-mirror`.

When multiple ADB devices are connected, upstream scrcpy correctly asks the
user to select one with `-s`, `-d` or `-e`. This companion explores a graphical
device picker for double-click / interactive use: it enumerates online ADB
devices, shows a native Windows TaskDialog, and then either forwards the selected
serial to the official backend or opens the Linux desktop mirror companion.

## Files

- `core.c`, `core.h`: argument classification, `adb devices` parsing, positive
  Linux `/etc/os-release` identification.
- `picker.c`, `picker.h`: shared device-list and selector types.
- `picker_windows.c`: TaskDialog picker and process launch.
- `picker_linux.c`: equivalent terminal/Zenity fixture implementation used by
  the original cross-platform tests; the Linux scrcpy companion still mirrors
  Android only in this draft.
- `picker.rc`, `windows.manifest`: native common-controls manifest.

## Build check (cross-compile on Linux)

The original cross-build used the same flags as the validated prototype:

```bash
HERE="$PWD/contrib/multidevice-launcher"
mkdir -p "$HERE/build"
x86_64-w64-mingw32-windres -I "$HERE" "$HERE/picker.rc" -O coff \
    -o "$HERE/build/picker-resource.o"
x86_64-w64-mingw32-gcc -std=c11 -O2 -Wall -Wextra -Werror -Wpedantic \
    -municode -D_WIN32_WINNT=0x0601 -DUNICODE -D_UNICODE \
    "$HERE/core.c" "$HERE/picker.c" "$HERE/picker_windows.c" \
    "$HERE/build/picker-resource.o" -static-libgcc -lcomctl32 -lole32 -lshell32 \
    -o "$HERE/build/scrcpy.exe"
```

For a renamed official release tree, the launcher must be named `scrcpy.exe`
and the original executable placed beside it as `scrcpy-bin.exe`. It then:

- passes help/version and explicit device selection options directly to the
  backend;
- adds `-s <serial>` for the chosen Android device while preserving other args;
- recognizes Ubuntu/Debian/Raspbian/Armbian releases and invokes
  `ubuntu-mirror.ps1` only for those positively identified Linux desktops.

C unit tests from the prototype passed under ASan/UBSan. They are intentionally
not wired into upstream's existing test runner in this draft.

## Scope / open questions

This is not ready for merge as-is. Upstream may prefer not to carry an alternate
launcher. The purpose of the draft PR is to get maintainer guidance on:

1. whether an optional `contrib/` or separate-tool link is acceptable;
2. whether the OS-specific picker/routing should instead be proposed as a
   focused change to upstream's existing device-selection flow;
3. which subset (if any) is worth turning into a production-quality,
   Meson-integrated proposal with automated CI tests.
