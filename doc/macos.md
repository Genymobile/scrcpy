# On macOS

## Install

### From the official release

Download a static build of the [latest release]:

 - [`scrcpy-macos-aarch64-v5.1.tar.gz`][direct-macos-aarch64] (aarch64)  
   <sub>SHA-256: `7b7a3323ab4936bcfee60b4312c58406a8367339f528f5d3a0b871798a8eaa26`</sub>
 - [`scrcpy-macos-x86_64-v5.1.tar.gz`][direct-macos-x86_64] (x86_64)  
   <sub>SHA-256: `54a6b3184c72d6fb1a0dda7cb1f38cc6c83ea76f1d8d5ff221fe1a6870a2af93`</sub>

[latest release]: https://github.com/Genymobile/scrcpy/releases/latest
[direct-macos-aarch64]: https://github.com/Genymobile/scrcpy/releases/download/v5.1/scrcpy-macos-aarch64-v5.1.tar.gz
[direct-macos-x86_64]: https://github.com/Genymobile/scrcpy/releases/download/v5.1/scrcpy-macos-x86_64-v5.1.tar.gz

and extract it.


### From a package manager

Scrcpy is available in [Homebrew]:

```bash
brew install scrcpy
```

[Homebrew]: https://brew.sh/

You need `adb`, accessible from your `PATH`. If you don't have it yet:

```bash
brew install --cask android-platform-tools
```

Alternatively, Scrcpy is also available in [MacPorts], which sets up `adb` for you:

```bash
sudo port install scrcpy
```

[MacPorts]: https://www.macports.org/

_See [build.md](build.md) to build and install the app manually._


## Run

_Make sure that your device meets the [prerequisites](/README.md#prerequisites)._

Once installed, run from a terminal:

```bash
scrcpy
```

or with arguments (here to disable audio and record to `file.mkv`):

```bash
scrcpy --no-audio --record=file.mkv
```

Documentation for command line arguments is available:
 - `man scrcpy`
 - `scrcpy --help`
 - on [github](/README.md)


Record VR with Screen Crop for Quest/Quest2
- `scrcpy --crop 1730:974:1934:450 --max-fps 30`
