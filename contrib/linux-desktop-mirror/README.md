# Experimental Linux desktop mirror over ADB

This is an optional Windows-side companion for boards that expose an X11 desktop
over ADB. It is not used by the Android scrcpy client and is not built by the
normal Meson/Android build. It is submitted as a draft contribution to discuss
whether an optional `contrib/` integration is in scope for upstream.

Normally an ADB-connected Linux board is probed as an Android device, so the
Android scrcpy server fails with `app_process: command not found`. The prototype
instead uses the same broad architecture as scrcpy's Android path:

1. Capture the real X11 output on the board.
2. Encode H.264 with the board's video hardware.
3. Send the byte stream over an ADB-forwarded TCP connection.
4. Decode and paint it in a native full-screen Windows window.
5. Return mouse/keyboard events over a separate low-latency link.

Tested hardware: Firefly RK3588, Ubuntu 20.04.6 LTS GNOME/X11, 1440x900 HDMI
mode, GStreamer `mpph264enc` at 60 fps / 8 Mbit/s. Measured with the companion
launcher: 59.5 decoded fps, 58.4 painted fps, and real Windows pointer/keyboard
events accepted by a GTK test window. The display is edge-to-edge full-screen
at the tested host's 200% DPI.

## Files

- `ubuntu-mirror.ps1`: Windows session coordinator. Finds the X11 user and
  authority, enables the real display mode, launches the board agent, creates
  temporary loopback ADB forwards and runs the client. Only this session enables
  temporary big-core performance tuning and it is restored on exit.
- `ubuntu-stream-agent.py`: board-side, session-only supervisor. It starts one
  hardware encoder child, exposes the stream on loopback, injects input through
  libXtst XTest, and terminates the encoder when the input connection closes.
- `ubuntu-stream-client.py`: Windows client using PyAV (FFmpeg) for decode,
  PySide6 for full-screen rendering and scanning input events back to the agent.

No compiled binaries or vendored dependencies are included in this directory.
The Windows test environment already had Python 3 with `av`, `numpy` and
`PySide6`. The board needs GStreamer's `ximagesrc`, `h264parse` and a suitable
hardware encoder plugin, plus `python3`, `libX11` and `libXtst`.

## Invocation

The files are designed to accompany a Windows scrcpy release and are invoked by
the optional multi-device launcher's `ubuntu-mirror.ps1 -Serial <serial>` path.
They expect `adb.exe` beside the PowerShell script. `-Encoder auto` probes, in
order, `mpph264enc`, `v4l2h264enc`, `omxh264enc`, then software `x264enc`.

## Known limits / questions for maintainers

- This is an experimental companion, not a complete replacement for the
  Android client and not a request to weaken Android-only guarantees.
- The Firefly RK3588 MPP path is hardware-validated. Debian/Raspbian detection
  and V4L2/OMX candidates exist, but other ARM boards (including Raspberry Pi)
  were not available for hardware validation and may need device-specific
  capture/encoding tuning.
- The target display is currently selected for a 1440x900 Windows logical
  desktop. Other host resolutions need a corresponding mode selection.
- Headless recovery via DRM HDMI force is Firefly-specific. A physically
  connected X11 output is required on other boards.
- This first draft deliberately contains no binaries, packaging integration or
  changes to the Android `app/src` or `server/` code.
