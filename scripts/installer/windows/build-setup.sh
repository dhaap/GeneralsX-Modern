#!/usr/bin/env bash
# Build the Windows installer from the package folder of scripts/build/windows/package-windows.sh. NSIS runs in Docker.
# Usage: ./scripts/installer/windows/build-setup.sh <version> [package folder] [output folder]
# TERRAINMATS=<generalsx_hd_terrainmats.big> adds the terrain materials.
set -euo pipefail
cd "$(dirname "$0")/../../.."
VERSION="${1:?version}"; PKG="$(cd "${2:-build/package-windows}" && pwd)"; OUT="${3:-build/release}"; mkdir -p "$OUT"; OUT="$(cd "$OUT" && pwd)"
IMG=generalsx/nsis:latest; F="GeneralsX-Modern-Windows-setup.exe"
docker image inspect $IMG > /dev/null 2>&1 || printf 'FROM ubuntu:24.04\nRUN apt-get update && apt-get install -y --no-install-recommends nsis && rm -rf /var/lib/apt/lists/*\n' | docker build -q -t $IMG - > /dev/null
M=(); D=(); [ -z "${TERRAINMATS:-}" ] || { M=(-v "$(cd "$(dirname "$TERRAINMATS")" && pwd):/tm:ro"); D=(-DTERRAINMATS="/tm/$(basename "$TERRAINMATS")"); }
docker run --rm --user "$(id -u):$(id -g)" -v "$PWD/scripts/installer:/i:ro" -v "$PKG:/pkg:ro" -v "$OUT:/out" ${M[@]+"${M[@]}"} -w /i/windows $IMG \
    makensis -V2 -DVERSION="$VERSION" -DPKG=/pkg -DOUT="/out/$F" ${D[@]+"${D[@]}"} setup.nsi
ls -lh "$OUT/$F"
