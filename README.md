<p align="center"><img src="packaging/icon.png" width="112" alt=""></p>
<h1 align="center">OpenStage</h1>
<p align="center">Free, open-source live performance host for keyboards, guitar and voice.<br>
Patches, sets, screen controls and VST3 plug-ins. Linux first; Windows and macOS from the same code.</p>

![Edit mode: patches, stage and channel strips](docs/images/edit.png)

OpenStage works in a similar way to MainStage and opens its `.concert` files, with [limits](docs/PARITY.md).
Its look, icons, sounds, templates and texts are its own.

> **Early version.** Try your show with it before you depend on it, and keep copies of your concerts.
> OpenStage is an independent project, not made, approved or supported by Apple.

## Build from source

CMake 3.24+, a C++20 compiler, Ninja, Qt 6 (Widgets and Qml) and zlib. On Fedora:

```sh
sudo dnf install cmake ninja-build gcc-c++ qt6-qtbase-devel qt6-qtdeclarative-devel zlib-devel alsa-lib-devel pulseaudio-libs-devel libxcb-devel
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/openstage
```

For Windows and macOS, [the build workflow](.github/workflows/build.yml) is the exact recipe.
Tests need no screen: `ctest --test-dir build --output-on-failure`

Most of the code was written with an AI assistant (Claude), directed by the author.

## Licence

[GPL-3.0-or-later](LICENSE). Third-party parts are in [THIRD-PARTY.md](THIRD-PARTY.md).
MainStage and Logic are trademarks of Apple Inc., used here only to describe compatibility.
