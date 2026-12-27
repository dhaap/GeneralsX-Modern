#!/usr/bin/env bash
# Run the Windows build under Wine on macOS: a smoke test only. The game data is used through symbolic links and never written; the Wine prefix, the saves and the logs
# live in RUN_DIR.
# Usage: run-wine-macos.sh [game arguments]      e.g. run-wine-macos.sh -win -noaudio -quickstart
# Environment:
#   GX_DATA   folder with the Zero Hour .big files (default ../GeneralsZHGameFiles); base Generals in GX_DATA/ZH_Generals.
#             For the base game: GX_DATA=<that folder>, EXE=build/mingw-w64-i686/Generals/GeneralsX.exe and its own RUN_DIR
#   GX_EXTRA  extra .big files to link in, separated by ":" (HD packs)
#   RUN_DIR   default build/wine-run      EXE  default build/mingw-w64-i686/GeneralsMD/GeneralsXZH.exe
#   DXVK_DIST default build/dxvk-win32-moltenvk/dist
#   OPTIONS   Options.ini to copy into the prefix (optional)
#   MVK_DIR   folder with another libMoltenVK.dylib (x86_64) than the one in Wine, e.g. ~/VulkanSDK/<version>/macOS/lib
#   LINK_GAME_DLLS=1  also link the game's own mss32.dll / binkw32.dll (audio, video)
set -euo pipefail
cd "$(dirname "$0")/../../.."

GX_DATA="$(cd "${GX_DATA:-../GeneralsZHGameFiles}" && pwd)"
RUN_DIR="${RUN_DIR:-$PWD/build/wine-run}"
EXE="${EXE:-build/mingw-w64-i686/GeneralsMD/GeneralsXZH.exe}"
DXVK_DIST="${DXVK_DIST:-build/dxvk-win32-moltenvk/dist}"
WINE="${WINE:-wine}"

mkdir -p "$RUN_DIR/game" "$RUN_DIR/home" "$RUN_DIR/logs"
RUN_DIR="$(cd "$RUN_DIR" && pwd)"
export WINEPREFIX="$RUN_DIR/prefix"
export HOME="$RUN_DIR/home"		# Wine links "My Documents" to $HOME: keep it away from the user's own
export WINEDEBUG="${WINEDEBUG:--all}"
export WINEDLLOVERRIDES="d3d8,d3d9=n;mscoree,mshtml=d"

G="$RUN_DIR/game"
find "$G" -maxdepth 1 -type l -delete
for f in "$GX_DATA"/*.big; do
    case "$(basename "$f")" in generalsx*.big) ;; *) ln -s "$f" "$G/" ;; esac
done
ln -s "$GX_DATA/Data" "$G/Data"
ln -s "$GX_DATA/ZH_Generals" "$G/ZH_Generals"
IFS=: read -ra EXTRA <<< "${GX_EXTRA:-}"
for f in ${EXTRA[@]+"${EXTRA[@]}"}; do ln -s "$f" "$G/"; done
if [ "${LINK_GAME_DLLS:-0}" = 1 ]; then
    ln -s "$GX_DATA/mss32.dll" "$G/mss32.dll"; ln -s "$GX_DATA/BINKW32.DLL" "$G/binkw32.dll"; ln -s "$GX_DATA/MSS" "$G/MSS"
fi
cp "$EXE" "$G/"
cp "$DXVK_DIST"/*.dll "$G/"
cp resources/dxvk/dxvk.conf "$G/"
[ -f build/mingw-w64-i686/generalsx.big ] && cp build/mingw-w64-i686/generalsx.big "$G/"

if [ ! -f "$RUN_DIR/registry-done" ]; then
    echo "Setting up the Wine prefix $WINEPREFIX (about 30 s)"
    [ -d "$WINEPREFIX" ] || "$WINE" wineboot -i > "$RUN_DIR/logs/wineboot.log" 2>&1
    K='HKLM\Software\Electronic Arts\EA Games'
    ZH="$K\\Command and Conquer Generals Zero Hour"
    WG="Z:${G//\//\\}"
    "$WINE" reg add "$ZH" /v InstallPath /d "$WG\\" /f /reg:32 > /dev/null
    "$WINE" reg add "$ZH" /v Language /d english /f /reg:32 > /dev/null
    "$WINE" reg add "$K\\Generals" /v InstallPath /d "$WG\\ZH_Generals\\" /f /reg:32 > /dev/null
    touch "$RUN_DIR/registry-done"
fi

if [ -n "${OPTIONS:-}" ]; then
    for D in "Command and Conquer Generals Zero Hour Data" "Command and Conquer Generals Data"; do
        D="$WINEPREFIX/drive_c/users/$(id -un)/Documents/$D"
        mkdir -p "$D"
        cp "$OPTIONS" "$D/Options.ini"
        cp "$OPTIONS" "$D/Options_Instance02.ini"		# what a -replay run reads
    done
fi

export DXVK_LOG_PATH="Z:${RUN_DIR//\//\\}\\logs"
cd "$G"
# Set here: macOS drops DYLD_* when a system binary (env, bash) starts
[ -n "${MVK_DIR:-}" ] && export DYLD_LIBRARY_PATH="$MVK_DIR${DYLD_LIBRARY_PATH:+:$DYLD_LIBRARY_PATH}"
echo "Running $(basename "$EXE") $* (log: $RUN_DIR/logs/game.log)"
exec "$WINE" "$(basename "$EXE")" "$@" > "$RUN_DIR/logs/game.log" 2>&1
