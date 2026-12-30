# GeneralsX Modern

A graphics mod for **Command & Conquer: Generals – Zero Hour**. It adds a modern renderer to the original game and leaves the rules, the units and the maps alone. The classic look stays one key press away (F9), also in the middle of a match.

**Website and downloads: [gxremaster.com](https://gxremaster.com/?from=github)**

<a href="https://www.moddb.com/mods/generalsx-modern" title="View GeneralsX Modern on ModDB" target="_blank"><img src="https://button.moddb.com/popularity/medium/mods/75622.png" alt="GeneralsX Modern" /></a>

This repository holds the source code of the game and the renderer. There are no game files in it: **you need your own original copy of Zero Hour.**

*Unofficial fan project. EA has not endorsed and does not support this product. Command & Conquer is a trademark of Electronic Arts Inc.*

## Install

- **Mac:** download [GeneralsX-Modern-macOS.dmg](https://github.com/dhaap/GeneralsX-Modern/releases/latest/download/GeneralsX-Modern-macOS.dmg), drag the app to Applications and open it. Needs an Apple silicon Mac with macOS 26.
- **Windows:** download and run [GeneralsX-Modern-Windows-setup.exe](https://github.com/dhaap/GeneralsX-Modern/releases/latest/download/GeneralsX-Modern-Windows-setup.exe). Setup asks where to install: it copies your game, about 3 GB, into that folder, which can be on any drive. Needs a driver with Vulkan 1.3.
- **Linux:** download [GeneralsX-Modern-Linux-x86_64.tar.gz](https://github.com/dhaap/GeneralsX-Modern/releases/latest/download/GeneralsX-Modern-Linux-x86_64.tar.gz), extract it and run `./install.sh`. Needs x86_64, glibc 2.39 or newer (Ubuntu 24.04, Fedora 40, SteamOS 3.6) and a driver with Vulkan 1.3.

All three find your Zero Hour, or ask for its folder, and copy it to a folder of their own. The original is only read. The Mac and Windows files are not signed, so the first start needs a confirmation: System Settings, Privacy & Security, Open Anyway on a Mac; More info, Run anyway on Windows.

## What is new

- HDR lighting, sun shadow maps, ambient occlusion, screen-space and environment reflections, temporal anti-aliasing
- Per-pixel materials for units, buildings and terrain
- Explosions, smoke and dust that react to light and to shockwaves
- Buildings that take damage where they are hit, open real holes and collapse
- Walls that break open where shells land, with solid debris, and camera motion blur
- Ambient occlusion for every original model, computed when the model loads
- Rain, snow, sandstorms, lightning, moving clouds and height fog
- Refracting water with caustics, foam and wakes
- Every effect is its own `Modern... = yes/no` line in `Options.ini`

The simulation is untouched: in our tests, replays produced the same game-logic checksums with both looks.

## Status

| Platform | State |
|---|---|
| macOS, Apple Silicon | Developed and tested on an M3 Pro |
| Windows, 32-bit build | Experimental. Tested under Wine only, not yet on a real Windows PC |
| Linux, x86_64 | Experimental. Built and checked in a container, not yet tested on a Linux PC |

## Build on macOS

Needs Xcode command line tools, the [Vulkan SDK](https://vulkan.lunarg.com/sdk/home#mac), [vcpkg](https://github.com/microsoft/vcpkg) and `brew install cmake ninja meson ffmpeg`.

```bash
export VCPKG_ROOT=~/vcpkg
cmake --preset macos-vulkan
cmake --build build/macos-vulkan --target z_generals
./scripts/build/macos/deploy-macos-zh.sh
```

The last command copies the build to `~/GeneralsX/GeneralsZH`, which must hold your own Zero Hour files.

The build downloads DXVK 2.6 (GeneralsX fork) and applies `cmake/patches/dxvk/generalsx-modern.patch`, which lets the game use Shader Model 3 and the wrapped Direct3D 9 device.

## Build for Windows

Cross-compiled with MinGW-w64 in Docker:

```bash
./scripts/build/linux/docker-build-mingw-zh.sh mingw-w64-i686 z_generals

git clone --recursive https://github.com/generalsx-project/dxvk.git ../generalsx-dxvk
git -C ../generalsx-dxvk checkout f66da559fd48cd55ddfebca38ed0f708c0f76a24
git -C ../generalsx-dxvk apply "$PWD/cmake/patches/dxvk/generalsx-modern.patch"
DXVK_DIR=../generalsx-dxvk ./scripts/build/linux/docker-build-mingw-dxvk.sh 32
```

Copy `GeneralsXZH.exe`, `generalsx.big`, both DXVK files (`d3d8.dll`, `d3d9.dll`) and `resources/dxvk/dxvk.conf` into a **copy** of your Zero Hour folder. The modern look needs this DXVK and a driver with Vulkan 1.3.

## Build for Linux

Built in Docker on Ubuntu 24.04, together with the DXVK fork the modern look needs:

```bash
./scripts/build/linux/docker-build-linux-zh.sh linux64-deploy
```

## Build the installers

```bash
python3 -m pip install dmgbuild
./scripts/installer/macos/build-dmg.sh 1.2.1

./scripts/build/windows/package-windows.sh
./scripts/installer/windows/build-setup.sh 1.2.1

./scripts/installer/linux/build-tarball.sh 1.2.1
```

The first makes the disk image from the macOS build. The other two make the Windows setup program from the Windows build, with NSIS in Docker. The last packs the Linux build, its libraries and `install.sh` into one archive.

## Shaders

The HLSL sources are in `Core/GameEngineDevice/Shaders/hlsl`. The compiled bytecode is checked in; `scripts/tooling/compile_shaders.sh` rebuilds it.

## Community

Questions, bug reports and ideas: [Discord](https://discord.gg/xdCjwvZ64t), or the [issues](https://github.com/dhaap/GeneralsX-Modern/issues) of this repository.

## Author

GeneralsX Modern is made by [dhaap](https://github.com/dhaap).

## Credits

- Based on [GeneralsX](https://github.com/fbraz3/GeneralsX) by fbraz3 and contributors, commit `a7d9c553`. GeneralsX Modern is a separate project; please do not send its bugs to them.
- [TheSuperHackers/GeneralsGameCode](https://github.com/TheSuperHackers/GeneralsGameCode), on which GeneralsX builds, and [Fighter19](https://github.com/Fighter19) and [feliwir](https://github.com/feliwir) for earlier porting work
- [DXVK](https://github.com/doitsujin/dxvk) and [MoltenVK](https://github.com/KhronosGroup/MoltenVK)
- [Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN) for the HUD upscaler model
- Westwood Studios and Electronic Arts for the game and for releasing its source code

## License

GPL v3 with additional terms from Electronic Arts, see [LICENSE.md](LICENSE.md). Changed files carry dated `GeneralsX @...` comments. Other licenses lie next to the parts they cover.
