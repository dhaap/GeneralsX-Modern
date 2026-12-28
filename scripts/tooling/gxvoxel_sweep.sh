#!/usr/bin/env bash
# GeneralsX @build dhaap 28/12/2026 ModernVoxelDestruction regression sweep: one placed heavy hit on a visible wall of
# each building of a fixed list, one shot each, all in one labelled contact sheet. Run it after every change to the
# voxel / cut / building damage code and look at the sheet: every tile must show a hole where the hit was placed (the
# camera-facing wall), no dark plate on the ground, no sheet left in the air, team-colour parts still there.
#
#   GX_WORKER=<N> scripts/tooling/gxvoxel_sweep.sh [out.jpg]      (default: <dev dir>/shots/voxel_sweep.jpg)
#
# Starts and stops the slot's own game (800x600, fps limit on: fine in quiet mode). Needs a Python with PIL
# (GXDEV_PYTHON, default python3). GXVOXEL_ONLY="Thing Thing" runs only those. Also prints, per building, how many cells the hit carved (0 = FAIL).
set -euo pipefail

: "${GX_WORKER:?set GX_WORKER=<slot>}"
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
GXDEV="${ROOT}/scripts/tooling/gxdev.sh"
SLOT="${GX_WORKERS_HOME:-${HOME}/GeneralsX/workers}/w${GX_WORKER}"
SHOTS="${SLOT}/dev/shots"
LOG="${SLOT}/game.log"
OUT="${1:-${SHOTS}/voxel_sweep.jpg}"
PY="${GXDEV_PYTHON:-python3}"

# thing, camera zoom, hit spot: a point in the building (fx across, as a share of its radius; fz up, as a share of its
# height). The hit comes down the camera's line of sight to that point, so it strikes a surface the shot shows.
LIST=(
	"AmericaBarracks 0.30 -0.30 0.20"
	"AmericaWarFactory 0.36 0.00 0.25"
	"AmericaCommandCenter 0.36 -0.20 0.20"
	"ChinaBarracks 0.30 -0.20 0.25"
	"ChinaWarFactory 0.36 0.00 0.25"
	"ChinaBunker 0.16 0.00 0.40"
	"GLABarracks 0.28 -0.45 0.20"
	"GLAArmsDealer 0.30 0.00 0.30"
	"GLAStingerSite 0.18 0.00 0.30"
	"GermanTownHouse1 0.22 0.00 0.40"
	"CivilianHighrise01 0.35 0.00 0.40"
	"CivilianHangar 0.40 0.00 0.30"
)

cmd() {
	local r
	r="$("${GXDEV}" cmd "$1" 2>&1 | tail -1)"
	case "${r}" in ok*) ;; *) echo "  $1 -> ${r}" >&2 ;; esac
}

"${GXDEV}" stop > /dev/null 2>&1 || true
GX_VOXEL_LOG=1 GX_TIMEOFDAY=afternoon "${GXDEV}" start --fast --map "Tournament Desert" | tail -1
cmd "option ModernWeather off"
cmd "mouse move 400 300"	# a cursor on a screen edge scrolls the view away

files=()
for row in "${LIST[@]}"; do
	read -r thing zoom fx fz <<< "${row}"
	if [[ -n "${GXVOXEL_ONLY:-}" && " ${GXVOXEL_ONLY} " != *" ${thing} "* ]]; then continue; fi
	cmd "despawn"
	cmd "camera 0.5 0.5 ${zoom} 37 0"
	cmd "wait 200"
	cmd "spawn ${thing}"
	cmd "wait 30"
	cmd "hit 2 1 ${fx} 0.0 ${fz}"
	cmd "wait 300"
	cmd "shot sweep_${thing}"
	gone="$(grep "\[VOXEL\] carve ${thing} " "${LOG}" | tail -1 | sed -E 's/.*: ([0-9]+) cells gone, ([0-9]+) fell.*/\1 gone, \2 fell/')"
	echo "${thing}: ${gone:-no carve (no grid or hit missed)}"
	files+=("${SHOTS}/sweep_${thing}.png")
done
"${GXDEV}" stop > /dev/null 2>&1 || true

"${PY}" - "${OUT}" "${files[@]}" <<'PY'
import os, sys
from PIL import Image, ImageDraw
out, files = sys.argv[1], sys.argv[2:]
tiles = []
for f in files:
    im = Image.open(f).convert("RGB")
    im = im.crop((int(im.width * 0.15), int(im.height * 0.04), int(im.width * 0.85), int(im.height * 0.72)))	# the building, without the command bar
    d = ImageDraw.Draw(im)
    name = os.path.basename(f)[len("sweep_"):-4]
    d.rectangle((0, im.height - 16, 8 + 7 * len(name), im.height), fill=(0, 0, 0))
    d.text((4, im.height - 14), name, fill=(255, 255, 255))
    tiles.append(im)
w, h = tiles[0].size
cols = 3
rows = (len(tiles) + cols - 1) // cols
sheet = Image.new("RGB", (w * cols, h * rows))
for k, im in enumerate(tiles):
    sheet.paste(im, ((k % cols) * w, (k // cols) * h))
sheet.save(out, quality=90)
for f in files:
    os.remove(f)
print("sheet:", out)
PY
