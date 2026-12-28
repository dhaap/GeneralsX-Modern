#!/usr/bin/env bash
# Build "GeneralsX Modern.dmg" from a finished macOS build: the game bundle plus the setup / start app (Launcher.swift).
# Usage: ./scripts/installer/macos/build-dmg.sh <version> [output folder]     (default build/release)
# TERRAINMATS=<generalsx_hd_terrainmats.big> adds the terrain materials (made from CC0 textures, scripts/tooling/hdassets/terrainmats.py).
# Needs `python3 -m pip install dmgbuild` (PYTHON selects the interpreter). SIGN_ID=<Developer ID> signs with a certificate, else ad hoc.
set -euo pipefail
cd "$(dirname "$0")/../../.."
VERSION="${1:?version}"; OUT="${2:-build/release}"; I=scripts/installer; NAME="GeneralsX Modern"; PYTHON="${PYTHON:-python3}"
mkdir -p "$OUT"; W="$(mktemp -d)"; trap 'rm -r "$W"' EXIT

./scripts/build/macos/bundle-macos-zh.sh > "$W/bundle.log" 2>&1 || { tail -20 "$W/bundle.log"; exit 1; }
ditto -x -k macos-arm64-GeneralsXZH.zip "$W"; rm macos-arm64-GeneralsXZH.zip
APP="$W/$NAME.app"; mv "$W/GeneralsXZH.app" "$APP"; R="$APP/Contents/Resources"
mv "$APP/Contents/MacOS/run.sh" "$R/run.sh"; rm "$APP/Contents/MacOS/GeneralsXZH" "$R/generalsx-zh_icon.png"
cp $I/logo.png $I/background.jpg $I/modern-options.ini $I/new-player-options.ini "$R/"
if [ -n "${TERRAINMATS:-}" ]; then cp "$TERRAINMATS" "$R/generalsx_hd_terrainmats.big"; fi
cat > "$R/run-game.sh" <<'S'
#!/bin/bash
# Called by the setup app with CNC_GENERALS_ZH_PATH = the private copy of the game
R="$(cd "$(dirname "$0")" && pwd)"
T=generalsx_hd_terrainmats.big
if [ -f "$R/$T" ] && ! cmp -s "$R/$T" "$CNC_GENERALS_ZH_PATH/$T"; then cp -c "$R/$T" "$CNC_GENERALS_ZH_PATH/$T" 2>/dev/null || cp "$R/$T" "$CNC_GENERALS_ZH_PATH/$T"; fi
exec "$R/run.sh" "$@"
S
chmod +x "$R/run-game.sh"

swiftc -O -parse-as-library -swift-version 5 -target arm64-apple-macos15.0 $I/macos/Launcher.swift -o "$APP/Contents/MacOS/GeneralsXModern"
mkdir "$W/i.iconset"; for s in 16 32 128 256 512; do sips -z $s $s $I/icon.png --out "$W/i.iconset/icon_${s}x$s.png" > /dev/null; sips -z $((s*2)) $((s*2)) $I/icon.png --out "$W/i.iconset/icon_${s}x$s@2x.png" > /dev/null; done
iconutil -c icns "$W/i.iconset" -o "$R/AppIcon.icns"

# every library loads its neighbours from the bundle, never from Homebrew; no paths of the build machine stay in
rm -f "$R/fontconfig/conf.d/README"
for f in "$R"/lib/*.dylib "$R/bin/GeneralsXZH"; do
    [ -L "$f" ] && continue
    chmod u+w "$f"; P=@loader_path; [ "$f" = "$R/bin/GeneralsXZH" ] && P=@loader_path/../lib
    strip -S "$f" 2>/dev/null
    a=(); while read -r d; do a+=(-delete_rpath "$d"); done < <(otool -l "$f" | awk '/LC_RPATH/{r=1} r&&$1=="path"{print $2; r=0}' | grep '^/' || true)
    while read -r d; do [ -e "$R/lib/$(basename "$d")" ] && a+=(-change "$d" "$P/$(basename "$d")"); done < <(otool -L "$f" | awk 'NR>1{print $1}' | grep -vE '^(/usr/lib|/System)' || true)
    case "$f" in *.dylib) a+=(-id "@rpath/$(basename "$f")");; esac
    [ ${#a[@]} -gt 0 ] && install_name_tool "${a[@]}" "$f" 2>/dev/null
done
LEFT="$(for f in "$R"/lib/*.dylib "$R/bin/GeneralsXZH"; do otool -L "$f" | awk 'NR>1{print $1}' | grep -E '^(/opt|/usr/local|/Users)' || true; done | sort -u)"
[ -z "$LEFT" ] || { echo "Libraries outside the bundle:"; echo "$LEFT"; exit 1; }
LEFT="$(grep -rlaF "$HOME" "$APP" || true)"; [ -z "$LEFT" ] || { echo "Build paths left in:"; echo "$LEFT"; exit 1; }
# the newest system any part was built for
MIN="$(for f in "$R"/lib/*.dylib "$R/bin/GeneralsXZH"; do vtool -show-build "$f" 2>/dev/null | awk '/minos/{print $2}'; done | sort -V | tail -1)"

mkdir "$R/licenses"; cp LICENSE.md "$R/licenses/GeneralsX-Modern-GPL3-with-EA-terms.md"
for l in "$R"/lib/*.dylib; do   # licenses of the Homebrew libraries in the bundle
    s="$(find -L /opt/homebrew/opt/*/lib -maxdepth 1 -name "$(basename "$l")" 2>/dev/null | head -1 || true)"; [ -n "$s" ] || continue
    k="$(echo "$s" | cut -d/ -f5)"; mkdir -p "$R/licenses/$k"; find -L "/opt/homebrew/opt/$k" -maxdepth 1 -type f \( -iname 'LICEN*' -o -iname 'COPYING*' -o -iname 'NOTICE*' \) -exec cp {} "$R/licenses/$k/" \;
done
D="${DXVK_SOURCE:-build/macos-vulkan/_deps/dxvk-src-generalsx}"; [ -f "$D/LICENSE" ] || D=../generalsx-dxvk; cp "$D/LICENSE" "$R/licenses/DXVK.txt"
cp Core/Libraries/Source/GXEffekseer/LICENSE-Effekseer.txt "$R/licenses/Effekseer-MIT.txt"   # GeneralsX @feature dhaap 27/12/2026 ModernEffekseer (statically linked)
echo "Source code of this version: https://github.com/dhaap/GeneralsX-Modern, tag v$VERSION. EA has not endorsed and does not support this product." > "$R/licenses/SOURCE.txt"

plutil -replace CFBundleName -string "$NAME" -replace CFBundleDisplayName -string "$NAME" "$APP/Contents/Info.plist" 2>/dev/null || true
for kv in "CFBundleName=$NAME" "CFBundleDisplayName=$NAME" "CFBundleIdentifier=io.github.dhaap.generalsx-modern" "CFBundleVersion=$VERSION" "CFBundleShortVersionString=$VERSION" \
    "CFBundleExecutable=GeneralsXModern" "CFBundleIconFile=AppIcon" "LSMinimumSystemVersion=$MIN" "LSApplicationCategoryType=public.app-category.strategy-games"; do
    plutil -replace "${kv%%=*}" -string "${kv#*=}" "$APP/Contents/Info.plist"
done
# no original game files
BAD="$(find "$APP" -iname '*.big' ! -name generalsx.big ! -name generalsx_hd_terrainmats.big)"; [ -z "$BAD" ] || { echo "Unexpected: $BAD"; exit 1; }
find "$R/lib" "$R/bin" -type f -exec codesign --force -s "${SIGN_ID:--}" {} \; 2>/dev/null
codesign --force -s "${SIGN_ID:--}" "$APP"; codesign --verify --deep --strict "$APP"

cat > "$W/dmg.py" <<P
files = ["$APP"]; symlinks = {"Applications": "/Applications"}; icon = "$R/AppIcon.icns"; format = "ULFO"
background = "$PWD/$I/macos/dmg-background.png"; window_rect = ((200, 200), (640, 400)); icon_size = 128; text_size = 13
icon_locations = {"$NAME.app": (170, 190), "Applications": (470, 190)}
P
F="$OUT/GeneralsX-Modern-macOS.dmg"; rm -f "$F"; "$PYTHON" -m dmgbuild -s "$W/dmg.py" "$NAME" "$F" > "$W/dmg.log" 2>&1 || { tail -5 "$W/dmg.log"; exit 1; }
echo "$F  $(du -h "$F" | cut -f1)  needs macOS $MIN"
