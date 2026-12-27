#!/usr/bin/env bash
# Cross-build the GeneralsX DXVK fork for Windows (d3d8.dll + d3d9.dll) with MinGW-w64 in Docker.
# GeneralsX @build dhaap 26/12/2026 The modern graphics need this fork on Windows too: stock DXVK and Microsoft's d3d8
# refuse SM3 shaders on a D3D8 device and do not expose the wrapped D3D9 device (see d3d9bridge.h).
# Usage: ./scripts/build/linux/docker-build-mingw-dxvk.sh [32|64] [moltenvk]
# Environment: DXVK_DIR (default ../generalsx-dxvk-win, else ../generalsx-dxvk; branch generalsx-sm3-win),
#              DXVK_SUBMODULES (default ../generalsx-dxvk: a checkout with the submodules, for a DXVK_DIR without), JOBS

set -euo pipefail

BITS="${1:-32}"
# "moltenvk" as the second argument: the variant for Wine on macOS. Test only, never ship it: it turns off features that
# real Windows drivers have.
VARIANT="${2:-}"
if [ -z "${DXVK_DIR:-}" ]; then
    DXVK_DIR=../generalsx-dxvk-win
    [ -d "$DXVK_DIR" ] || DXVK_DIR=../generalsx-dxvk
fi
DXVK_DIR="$(cd "$DXVK_DIR" && pwd)"
MOUNTS=(-v "$DXVK_DIR:/src:ro")
if [ ! -f "$DXVK_DIR/include/vulkan/include/vulkan/vulkan.h" ]; then
    SUB="$(cd "${DXVK_SUBMODULES:-../generalsx-dxvk}" && pwd)"
    for m in include/native/directx include/vulkan include/spirv subprojects/libdisplay-info; do
        MOUNTS+=(-v "$SUB/$m:/src/$m:ro")
    done
fi
JOBS="${JOBS:-2}"
OUT="build/dxvk-win${BITS}${VARIANT:+-$VARIANT}"
LOG_FILE="logs/build_dxvk_win${BITS}${VARIANT:+-$VARIANT}.log"
CPP_ARGS=""
[ "$VARIANT" = moltenvk ] && CPP_ARGS="-Dcpp_args=-DGENERALSX_MOLTENVK"

mkdir -p "$OUT" logs
echo "Building DXVK $(git -C "$DXVK_DIR" rev-parse --short HEAD) for Windows ${BITS}-bit, log: $LOG_FILE"
# The source is mounted read-only: the checkout is shared with the macOS build.
docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp \
    "${MOUNTS[@]}" -v "$PWD/$OUT:/out" -w /tmp \
    generalsx/mingw-builder:latest \
    bash -c "
        set -e
        git config --global --add safe.directory '*'
        [ -f /out/build.ninja ] || meson setup /out /src --cross-file /src/build-win${BITS}.txt --buildtype=release \
            -Denable_d3d10=false -Denable_d3d11=false -Denable_dxgi=false ${CPP_ARGS}
        ninja -C /out -j ${JOBS} src/d3d9/d3d9.dll src/d3d8/d3d8.dll
        case ${BITS} in 32) T=i686 ;; *) T=x86_64 ;; esac
        mkdir -p /out/dist
        for d in d3d8 d3d9; do \$T-w64-mingw32-strip -o /out/dist/\$d.dll /out/src/\$d/\$d.dll; done
    " > "$LOG_FILE" 2>&1 || { grep -nE 'error|ERROR' "$LOG_FILE" | head -20; echo "Build FAILED, log: $LOG_FILE"; exit 1; }
ls -lh "$OUT/dist"
