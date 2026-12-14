# Virtual display

## New display

To mirror a new virtual display instead of the device screen:

```bash
scrcpy --new-display=1920x1080
scrcpy --new-display=1920x1080/420  # force 420 dpi
scrcpy --new-display         # use the main display size and density
scrcpy --new-display=/240    # use the main display size and 240 dpi
```

The new virtual display is destroyed on exit.


## Flex display

To continuously resize the virtual display to match the window size, enable
"flex display" using `--flex-display` (or `-x`):

```bash
# Start Android Settings in a window
scrcpy --new-display=1024x768 --start-app=com.android.settings --flex-display

# -x is equivalent to --flex-display
scrcpy --new-display=1024x768 --start-app=com.android.settings -x

# By default, the display size/dpi is 1280x960/160
scrcpy --new-display --start-app=com.android.settings --flex-display
```

Use [`--keep-active`][keep-active] to prevent the screen from turning off:


```bash
scrcpy --new-display --flex-display --keep-active
```

[keep-active]: device.md#keep-active

Increase the [bit rate] (and/or change the [codec]) to maintain good quality
even with large windows:

```bash
scrcpy --new-display -x --video-codec=h265 -b16M
```

[bit rate]: video.md#bit-rate
[codec]: video.md#codec


## Start app

On some devices, a launcher is available in the virtual display.

When no launcher is available (or if is explicitly disabled by
[`--no-vd-system-decorations`](#system-decorations)), the virtual display is
empty. In that case, you must [start an Android
app](device.md#start-android-app).

For example:

```bash
scrcpy --new-display=1920x1080 --start-app=org.videolan.vlc
```

The app may itself be a launcher. For example, to run the open source [Fossify
Launcher]:

```bash
scrcpy --new-display=1920x1080 --no-vd-system-decorations --start-app=org.fossify.home
```

[Fossify Launcher]: https://f-droid.org/en/packages/org.fossify.home/


## System decorations

By default, virtual display system decorations are enabled. To disable them, use
`--no-vd-system-decorations`:

```bash
scrcpy --new-display --no-vd-system-decorations
```

This is useful for some devices which might display a broken UI, or to disable
any default launcher UI available in virtual displays.

Note that if no app is started, no content will be rendered, so no video frame
will be produced at all.


## Desktop mode

On Android 17, on some devices (for example Pixel 11), the launcher of the
virtual display fails to start apps unless the display is eligible for desktop
mode. To make it eligible, use `--vd-desktop-mode`:

```bash
scrcpy --new-display --vd-desktop-mode
```

As a consequence, apps may be opened in floating windows.

This option is incompatible with `--no-vd-system-decorations`.


## Destroy on close

By default, when the virtual display is closed, the running apps are destroyed.

To move them to the main display instead, use:

```bash
scrcpy --new-display --no-vd-destroy-content
```


## Display IME policy

By default, the virtual display IME appears on the default display.

To make it appear on the local display, use `--display-ime-policy=local`:

```bash
scrcpy --display-id=1 --display-ime-policy=local
scrcpy --new-display --display-ime-policy=local
```


## Display name

By default, the virtual display created by scrcpy is named "scrcpy". To give it
a custom name, use `--vd-name`:

```bash
scrcpy --new-display --vd-name=mydisplay
```

This also applies to the virtual display created to mirror an existing display.
