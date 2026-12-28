#!/usr/bin/env bash
# GeneralsX @tooling dhaap 28/12/2026 Turn the "GeneralsXZH.exe+0x1234" lines of a Windows crash report
# (GeneralsX-crash-report.txt, written by WWLib/GXWinDiag.cpp) into functions and source lines.
# Usage: gx_win_symbolize.sh <report.txt> [debug file]
#   debug file: the GeneralsXZH.exe.debug (or GeneralsX.exe.debug) of exactly the build that crashed; default
#   build/mingw-w64-i686/GeneralsMD/GeneralsXZH.exe.debug. Keep the .debug file of every release: package-windows.sh
#   copies it to <package folder>-symbols.
# addr2line runs in the MinGW build image (docker), so nothing has to be installed on the host.
set -euo pipefail
cd "$(dirname "$0")/../.."
REPORT="${1:?crash report}"
DEBUG="${2:-build/mingw-w64-i686/GeneralsMD/GeneralsXZH.exe.debug}"
[ -f "$DEBUG" ] || { echo "no debug file: $DEBUG"; exit 1; }
EXE="$(basename "$DEBUG" .debug)"
OFFSETS="$(grep -ao "${EXE}+0x[0-9A-Fa-f]*" "$REPORT" | awk '!seen[$0]++' | sed 's/.*+0x//' | tr '\n' ' ')"
[ -n "$OFFSETS" ] || { echo "no ${EXE}+0x... addresses in $REPORT"; exit 1; }
grep -a -m3 -E '^(Version|Problem|Where):' "$REPORT" || true
docker run --rm -v "$(cd "$(dirname "$DEBUG")" && pwd):/sym:ro" generalsx/mingw-builder:latest bash -c '
    case "'"$EXE"'" in *64*) A=x86_64 ;; *) A=i686 ;; esac
    BASE=$($A-w64-mingw32-objdump -p "/sym/'"$(basename "$DEBUG")"'" | awk "/^ImageBase/ {print \$2}")
    for o in '"$OFFSETS"'; do
        printf "%s+0x%s  " "'"$EXE"'" "$o"
        $A-w64-mingw32-addr2line -C -f -i -e "/sym/'"$(basename "$DEBUG")"'" $(printf "0x%X" $((0x$BASE + 0x$o))) | sed "s|/work/||" | paste -sd" " - | cut -c1-240
    done'
