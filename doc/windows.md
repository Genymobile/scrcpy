# On Windows

## Prerequisites

Install the Android USB drivers so `adb` will detect your device:

- [Google USB driver][usb-google],
- [Samsung USB driver][usb-samsung], or
- Your manufacturer-specific USB drivers.

[usb-google]: https://developer.android.com/studio/run/win-usb
[usb-samsung]: https://developer.samsung.com/android-usb-driver

## Install

### From the official release

Download the [latest release]:

 - [`scrcpy-win64-v5.2.zip`][direct-win64] (64-bit)  
   <sub>SHA-256: `f5f70ed1f7fa09577f1b6d79743623bfd52f325c5e4d3c37eec6771d8234e0fa`</sub>
 - [`scrcpy-win32-v5.2.zip`][direct-win32] (32-bit)  
   <sub>SHA-256: `4b2b02cf94ff2d8357bd68def2316c613c68ec0229612bbce76253c246129a56`</sub>
 - [`scrcpy-winarm64-v5.2.zip`][direct-winarm64] (ARM 64-bit)  
   <sub>SHA-256: `c29af4472dc33d1258188de00f576f8237b654a14e32593b04552bfa3b6c97d4`</sub>

[latest release]: https://github.com/Genymobile/scrcpy/releases/latest
[direct-win64]: https://github.com/Genymobile/scrcpy/releases/download/v5.2/scrcpy-win64-v5.2.zip
[direct-win32]: https://github.com/Genymobile/scrcpy/releases/download/v5.2/scrcpy-win32-v5.2.zip
[direct-winarm64]: https://github.com/Genymobile/scrcpy/releases/download/v5.2/scrcpy-winarm64-v5.2.zip

and extract it.


### From a package manager

From [WinGet] (ADB and other dependencies will be installed alongside scrcpy):

```bash
winget install --exact Genymobile.scrcpy
```

From [Chocolatey]:

```bash
choco install scrcpy
choco install adb    # if you don't have it yet
```

From [Scoop]:

```bash
scoop install scrcpy
scoop install adb    # if you don't have it yet
```

[WinGet]: https://github.com/microsoft/winget-cli
[Chocolatey]: https://chocolatey.org/
[Scoop]: https://scoop.sh

_See [build.md](build.md) to build and install the app manually._


## Run

_Make sure that your device meets the [prerequisites](/README.md#prerequisites)._

Scrcpy is a command line application: it is mainly intended to be executed from
a terminal with command line arguments.

To open a terminal at the expected location, double-click on
`open_a_terminal_here.bat` in your scrcpy directory, then type your command. For
example, without arguments:

```bash
scrcpy
```

or with arguments (here to disable audio and record to `file.mkv`):

```bash
scrcpy --no-audio --record=file.mkv
```

Documentation for command line arguments is available:
 - `scrcpy --help`
 - on [github](/README.md)

If you plan to always use the same arguments, create a file `myscrcpy.bat`
(enable [show file extensions] to avoid confusion) containing your command, For
example:

```bash
scrcpy --prefer-text --turn-screen-off --stay-awake
```

Add `--pause-on-exit=if-error` if you want the console to remain open when
scrcpy fails:

```bash
scrcpy --prefer-text --turn-screen-off --stay-awake --pause-on-exit=if-error
```

[show file extensions]: https://www.howtogeek.com/205086/beginner-how-to-make-windows-show-file-extensions/

Then just double-click on that file to run it.

To start scrcpy without opening a terminal, double-click `scrcpy-noconsole.vbs`
(note that errors won't be shown). To pass arguments, edit (a copy of)
`scrcpy-noconsole.vbs` and add the desired arguments.
