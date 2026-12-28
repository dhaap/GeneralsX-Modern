#!/usr/bin/env bash
# Build GeneralsX-Modern-Linux-x86_64.tar.gz from a finished linux64-deploy build: the game with its libraries, the setup
# script (install.sh) and the licenses. Runs the packaging inside the builder image (it reads the image's libraries).
# Usage: ./scripts/installer/linux/build-tarball.sh <version> [output folder]     (default build/release)
# TERRAINMATS=<generalsx_hd_terrainmats.big> adds the terrain materials (made from CC0 textures, scripts/tooling/hdassets/terrainmats.py).
set -euo pipefail
cd "$(dirname "$0")/../../.."
VERSION="${1:?version}"; OUT="${2:-build/release}"; I=scripts/installer; NAME="GeneralsX-Modern"
mkdir -p "$OUT"; W="$(mktemp -d)"; trap 'rm -rf "$W"' EXIT

docker run --rm --platform linux/amd64 --user "$(id -u):$(id -g)" -e HOME=/tmp -v "$PWD:/work" -w /work generalsx/linux-builder:latest \
    bash -c './scripts/build/linux/bundle-linux-zh.sh > /tmp/bundle.log 2>&1 || { tail -20 /tmp/bundle.log; exit 1; }
             cd /work && rm -rf build/linux-stage && mkdir -p build/linux-stage && tar -xzf GeneralsXZH-linux-x86_64.tar.gz -C build/linux-stage && rm GeneralsXZH-linux-x86_64.tar.gz
             cd build/linux-stage/GeneralsXZH-linux
             # the fork of DXVK must be the one in the package
             strings libdxvk_d3d9.so* | grep -q modernShaders || { echo "libdxvk_d3d9 is not the GeneralsX fork"; exit 1; }
             for f in GeneralsXZH *.so*; do [ -L "$f" ] || strip --strip-unneeded "$f" 2>/dev/null || true; done'
P="$W/$NAME"; mkdir -p "$P"; mv build/linux-stage/GeneralsXZH-linux "$P/game"; rmdir build/linux-stage
[ -z "${TERRAINMATS:-}" ] || cp "$TERRAINMATS" "$P/game/generalsx_hd_terrainmats.big"
cp $I/linux/install.sh $I/modern-options.ini $I/new-player-options.ini $I/icon.png "$P/"
mkdir "$P/licenses"; cp LICENSE.md "$P/licenses/GeneralsX-Modern-GPL3-with-EA-terms.md"
D=build/linux64-deploy/_deps
cp "$D/dxvk-src-generalsx/LICENSE" "$P/licenses/DXVK.txt" 2>/dev/null || cp ../generalsx-dxvk/LICENSE "$P/licenses/DXVK.txt"
cp "$D/sdl3-src/LICENSE.txt" "$P/licenses/SDL3.txt"; cp "$D/sdl3_image-src/LICENSE.txt" "$P/licenses/SDL3_image.txt"
cp "$D/gamespy-src/LICENSE" "$P/licenses/GameSpySDK.txt" 2>/dev/null || true
cp Core/Libraries/Source/GXEffekseer/LICENSE-Effekseer.txt "$P/licenses/Effekseer-MIT.txt"   # GeneralsX @feature dhaap 27/12/2026 ModernEffekseer (statically linked)
cat > "$P/licenses/SOURCE.txt" <<T
Source code of this version: https://github.com/dhaap/GeneralsX-Modern, tag v$VERSION.
The package also holds FFmpeg (LGPL) and the libraries it needs from Ubuntu 24.04; their sources are in the Ubuntu archive.
EA has not endorsed and does not support this product.
T
cat > "$P/README.txt" <<T
GeneralsX Modern $VERSION for Linux (x86_64)

You need your own copy of Command & Conquer Generals: Zero Hour (for example from Steam) and a graphics card with
Vulkan 1.3 and a current driver.

  1. Extract this archive.
  2. Run ./install.sh in a terminal. It finds Zero Hour, copies its data into a private folder and adds
     "GeneralsX Modern" to your application menu. Your original game is only read.
  3. Start GeneralsX Modern from the menu.

  ./install.sh --game <folder>   when the game is not found by itself
  ./install.sh --uninstall       remove it again

Unofficial fan project. EA has not endorsed and does not support this product.
T
# no original game files, no paths of the build machine
BAD="$(find "$P" -iname '*.big' ! -name generalsx.big ! -name generalsx_hd_terrainmats.big)"; [ -z "$BAD" ] || { echo "Unexpected: $BAD"; exit 1; }
LEFT="$(grep -rlaF "$HOME" "$P" || true)"; [ -z "$LEFT" ] || { echo "Build paths left in:"; echo "$LEFT"; exit 1; }
tar -C "$W" --owner=0 --group=0 --numeric-owner -czf "$OUT/$NAME-Linux-x86_64.tar.gz" "$NAME" 2>/dev/null || COPYFILE_DISABLE=1 tar -C "$W" --uid 0 --gid 0 -czf "$OUT/$NAME-Linux-x86_64.tar.gz" "$NAME"
ls -lh "$OUT/$NAME-Linux-x86_64.tar.gz"; shasum -a 256 "$OUT/$NAME-Linux-x86_64.tar.gz"
