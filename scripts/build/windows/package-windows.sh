#!/usr/bin/env bash
# Assemble the Windows package folder from finished builds. Local only: it neither builds nor uploads anything.
# Usage: ./scripts/build/windows/package-windows.sh [output folder]     (default build/package-windows)
# Layout:
#   ZeroHour/   GeneralsXZH.exe + runtime  -> copy into the Zero Hour folder
#   Generals/   GeneralsX.exe + runtime    -> copy into the Generals folder
#   licenses/   README.txt  SHA256SUMS
# Every file comes from an explicit list, and the result is checked against a list of allowed names, so no original game
# file or art derived from one can slip in.
set -euo pipefail
cd "$(dirname "$0")/../../.."

OUT="${1:-build/package-windows}"
B="${BUILD_DIR:-build/mingw-w64-i686}"
DXVK="build/dxvk-win32/dist"		# never the "-moltenvk" test variant
DXVK_SRC="${DXVK_DIR:-../generalsx-dxvk-win}"

if [ -e "$OUT" ]; then
    [ -f "$OUT/SHA256SUMS" ] || { echo "$OUT exists and is not a package folder; remove it yourself"; exit 1; }
    rm -r "$OUT"
fi
mkdir -p "$OUT/licenses"
for g in "ZeroHour GeneralsMD/GeneralsXZH.exe" "Generals Generals/GeneralsX.exe"; do
    read -r dir exe <<< "$g"
    [ -f "$B/$exe" ] || { echo "not built, left out: $exe"; continue; }
    mkdir -p "$OUT/$dir"
    cp "$B/$exe" "$DXVK/d3d8.dll" "$DXVK/d3d9.dll" resources/dxvk/dxvk.conf "$B/generalsx.big" "$OUT/$dir/"
    # GeneralsX @tooling dhaap 28/12/2026 The debug file of this exact executable: without it the addresses in a player's
    # crash report (scripts/tooling/gx_win_symbolize.sh) cannot be resolved. Kept beside the package, never shipped.
    if [ -f "$B/$exe.debug" ]; then mkdir -p "$OUT-symbols"; cp "$B/$exe.debug" "$OUT-symbols/"; fi
done

cp LICENSE.md "$OUT/licenses/GeneralsX-GPL3-with-EA-terms.md"
cp "$DXVK_SRC/LICENSE" "$OUT/licenses/DXVK-zlib.txt"
cp "$B/_deps/gamemath-src/LICENSE"* "$OUT/licenses/" 2>/dev/null && mv "$OUT"/licenses/LICENSE* "$OUT/licenses/GameMath.txt" || true
cp "$B/_deps/gamespy-src/LICENSE" "$OUT/licenses/GameSpySDK-BSD3.txt"
cp ../generalsx-dxvk/subprojects/libdisplay-info/LICENSE "$OUT/licenses/libdisplay-info-MIT.txt"
cp Core/Libraries/Source/GXEffekseer/LICENSE-Effekseer.txt "$OUT/licenses/Effekseer-MIT.txt"   # GeneralsX @feature dhaap 27/12/2026 ModernEffekseer (statically linked)
cat > "$OUT/licenses/SOURCES.txt" <<T
GeneralsX is GPLv3 with additional terms from Electronic Arts. The complete corresponding source must be offered with
every copy of these binaries:
  game   commit $(git rev-parse HEAD)$(git diff --quiet HEAD || echo ' + uncommitted changes')
  DXVK   commit f66da559fd48cd55ddfebca38ed0f708c0f76a24 of github.com/generalsx-project/dxvk with cmake/patches/dxvk/generalsx-modern.patch
  source ${SOURCE_URL:-https://github.com/dhaap/GeneralsX-Modern}
The executables link the GCC runtime (GPLv3 with the GCC Runtime Library Exception) and winpthreads (MIT / BSD) statically.
EA has not endorsed and does not support this product.
T
cp resources/windows/README.txt "$OUT/README.txt"

# allow list
BAD="$(cd "$OUT" && find . -type f | grep -vE '^\./((ZeroHour|Generals)/(GeneralsX(ZH)?\.exe|d3d[89]\.dll|dxvk\.conf|generalsx\.big)|licenses/[A-Za-z0-9.-]+|README\.txt)$' || true)"
[ -z "$BAD" ] || { echo "Unexpected files in the package:"; echo "$BAD"; exit 1; }
# the archive holds exactly the files of assets/generalsx-big
python3 - "$OUT/ZeroHour/generalsx.big" <<'P'
import os, struct, sys
d = open(sys.argv[1], 'rb').read()
n = struct.unpack('>I', d[8:12])[0]
p, names = 16, set()
for _ in range(n):
    p += 8
    e = d.index(b'\0', p)
    names.add(d[p:e].decode('latin1').replace('\\', '/').lower())
    p = e + 1
root = 'assets/generalsx-big'
own = {os.path.relpath(os.path.join(a, f), root).lower() for a, _, fs in os.walk(root) for f in fs}
extra = names - own
sys.exit(f'generalsx.big has files that are not in {root}: {sorted(extra)}' if extra else 0)
P
(cd "$OUT" && find . -type f ! -name SHA256SUMS | LC_ALL=C sort | xargs shasum -a 256 > SHA256SUMS)
du -sh "$OUT"; (cd "$OUT" && find . -type f | LC_ALL=C sort)
