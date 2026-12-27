#!/usr/bin/env bash
# GeneralsX Modern for Linux: setup. Finds Zero Hour, copies its data files into a private folder (the original is only
# read), turns the modern graphics on and adds a menu entry.
#   ./install.sh                  set up (asks for the game folder when it is not found)
#   ./install.sh --game <folder>  use this Zero Hour folder (or a folder above it)
#   ./install.sh --uninstall      remove everything this script installed (settings and saved games stay)
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DATA="${XDG_DATA_HOME:-$HOME/.local/share}"
# no space in the path: LD_PRELOAD (run.sh) is a space-separated list
ROOT="$DATA/generalsx-modern"; APP="$ROOT/app"; GAME="$ROOT/Game"
BIN="$HOME/.local/bin/generalsx-modern"
DESKTOP="$DATA/applications/generalsx-modern.desktop"
ICON="$DATA/icons/hicolor/256x256/apps/generalsx-modern.png"
USERDIR="$DATA/GeneralsX/GeneralsZH"

say() { printf '%s\n' "$*"; }
die() { printf 'Error: %s\n' "$*" >&2; exit 1; }
# file names differ in case between releases
has() { local d="$1" n; shift; for n in "$@"; do [ -n "$(find "$d" -maxdepth 1 -iname "$n" -print -quit 2>/dev/null)" ] || return 1; done; }
is_zh() { has "$1" INIZH.big W3DZH.big TexturesZH.big; }
is_base() { has "$1" INI.big W3D.big Textures.big; }
child() { find "$1" -maxdepth 1 -iname "$2" -print -quit 2>/dev/null; }
# the folder itself or one up to two levels below it (people pick the parent folder)
check() { local d; while IFS= read -r d; do if is_zh "$d"; then printf '%s\n' "$d"; return 0; fi; done < <(find "$1" -maxdepth 2 -type d 2>/dev/null | head -400); return 1; }
base_for() {
	local zh="$1" d
	d="$(child "$zh" ZH_Generals)"; if [ -n "$d" ] && is_base "$d"; then printf '%s\n' "$d"; return 0; fi
	if is_base "$zh"; then printf '%s\n' "$zh"; return 0; fi
	while IFS= read -r d; do if [ "$d" != "$zh" ] && is_base "$d"; then printf '%s\n' "$d"; return 0; fi; done < <(find "$(dirname "$zh")" -mindepth 1 -maxdepth 1 -type d 2>/dev/null)
	return 1
}
search() {
	local libs=() l d f first=""
	for l in "$HOME/.steam/steam" "$HOME/.steam/root" "$DATA/Steam" "$HOME/.var/app/com.valvesoftware.Steam/.local/share/Steam" "$HOME/snap/steam/common/.local/share/Steam"; do
		[ -d "$l/steamapps" ] || continue
		libs+=("$l")
		if [ -f "$l/steamapps/libraryfolders.vdf" ]; then
			while IFS= read -r d; do libs+=("$d"); done < <(sed -n 's/^[[:space:]]*"path"[[:space:]]*"\(.*\)"[[:space:]]*$/\1/p' "$l/steamapps/libraryfolders.vdf")
		fi
	done
	{
		for l in ${libs[@]+"${libs[@]}"}; do find "$l/steamapps/common" -maxdepth 3 -iname INIZH.big 2>/dev/null || true; done
		for d in "$HOME/GeneralsX/GeneralsZH" "$HOME/GeneralsX/GeneralsMD"; do find "$d" -maxdepth 1 -iname INIZH.big 2>/dev/null || true; done
		# anywhere else in the home folder (Wine and Lutris prefixes, copies from a PC), for at most 20 seconds
		timeout 20 find "$HOME" -maxdepth 9 -iname INIZH.big -not -path "$ROOT/*" -not -path '*/Trash/*' 2>/dev/null || true
	} | while IFS= read -r f; do
		d="$(dirname "$f")"; case "$d" in "$ROOT"/*) continue;; esac
		is_zh "$d" || continue
		if base_for "$d" > /dev/null; then printf '%s\n' "$d"; return 0; fi
		[ -n "$first" ] || { first="$d"; printf '%s\n' "$d" > "$TMPF"; }
	done | head -1
}

uninstall() {
	# only what this script made; the folder must carry its mark
	if [ -f "$ROOT/.generalsx-modern" ]; then rm -rf "$APP" "$GAME"; rm -f "$ROOT/.generalsx-modern" "$ROOT/ready"; rmdir "$ROOT" 2>/dev/null || true; fi
	rm -f "$BIN" "$DESKTOP" "$ICON"
	command -v update-desktop-database > /dev/null 2>&1 && update-desktop-database "$DATA/applications" > /dev/null 2>&1 || true
	say "GeneralsX Modern is removed. Settings and saved games stay in $USERDIR."
	[ -f "$USERDIR/Options.before-modern.ini" ] && say "Your options from before the setup: $USERDIR/Options.before-modern.ini"
	exit 0
}

# Turns the modern graphics on once. Lines the player already has are kept.
write_options() {
	local file="$USERDIR/Options.ini" add; add="$(mktemp)"
	mkdir -p "$USERDIR"
	if [ ! -s "$file" ]; then
		cat "$HERE/new-player-options.ini" "$HERE/modern-options.ini" > "$add"
		local res=""
		command -v xrandr > /dev/null 2>&1 && res="$(xrandr --current 2>/dev/null | awk '/\*/{split($1,a,"x"); print a[1], a[2]; exit}')" || true
		[ -n "$res" ] && printf 'Resolution = %s\n' "$res" >> "$add"
		: > "$file"
	else
		[ -f "$USERDIR/Options.before-modern.ini" ] || cp "$file" "$USERDIR/Options.before-modern.ini"
		cp "$HERE/modern-options.ini" "$add"
		[ -z "$(tail -c1 "$file")" ] || printf '\n' >> "$file"
	fi
	awk -F= 'function key(s){gsub(/^[ \t]+|[ \t\r]+$/,"",s); return s} FILENAME==ARGV[1]{have[key($1)]=1; next} NF&&!(key($1) in have){sub(/\r$/,""); print}' "$file" "$add" >> "$file"
	rm -f "$add"
}

SRC="${GXM_SOURCE:-}"
while [ $# -gt 0 ]; do
	case "$1" in
		--uninstall) uninstall;;
		--game) SRC="${2:?--game needs a folder}"; shift;;
		-h|--help) sed -n '2,6p' "$0" | sed 's/^# \{0,1\}//'; exit 0;;
		*) die "unknown option $1 (see --help)";;
	esac
	shift
done
[ "$(uname -s)" = Linux ] || die "this package is for Linux"
[ "$(uname -m)" = x86_64 ] || die "this package is for 64-bit Intel / AMD processors (x86_64)"
[ -x "$HERE/game/GeneralsXZH" ] || die "the package is incomplete: game/GeneralsXZH is missing"

say "GeneralsX Modern setup"
ZH=""
if [ -n "$SRC" ]; then
	ZH="$(check "$SRC")" || die "no Zero Hour found in $SRC (INIZH.big, W3DZH.big and TexturesZH.big must be there)"
else
	say "Looking for Zero Hour..."
	TMPF="$(mktemp)"; ZH="$(search)"; [ -n "$ZH" ] || ZH="$(cat "$TMPF")"; rm -f "$TMPF"
	while [ -z "$ZH" ]; do
		[ -t 0 ] || die "Zero Hour was not found. Run: ./install.sh --game <folder of your Zero Hour>"
		say "Zero Hour was not found. Install it first (Steam: Command & Conquer The Ultimate Collection, or a copy from a PC)."
		read -r -e -p "Folder of your Zero Hour (empty to quit): " SRC || exit 1
		[ -n "$SRC" ] || exit 1
		SRC="${SRC/#\~/$HOME}"; ZH="$(check "$SRC")" || { say "No Zero Hour in $SRC."; ZH=""; }
	done
fi
say "Zero Hour: $ZH"
BASE="$(base_for "$ZH")" || { BASE=""; say "Note: the original Generals was not found next to it. Zero Hour needs its files; some content may be missing."; }
[ -z "$BASE" ] || [ "$BASE" = "$ZH" ] || say "Generals:  $BASE"

# game data only: no Windows programs, logs or other mods' files of ours
NEED="$( { find "$ZH" -maxdepth 1 -type f -iname '*.big' -print0; [ -z "$BASE" ] || [ "$BASE" = "$ZH" ] || find "$BASE" -maxdepth 1 -type f -iname '*.big' -print0; } | du -ck --files0-from=- 2>/dev/null | tail -1 | cut -f1)"
mkdir -p "$ROOT"
FREE="$(df -Pk "$ROOT" | awk 'NR==2{print $4}')"
if [ "$(stat -c %d "$ZH")" != "$(stat -c %d "$ROOT")" ] && [ "$FREE" -lt $((NEED + 1000000)) ]; then
	die "not enough free space: the copy needs about $(( (NEED + 1000000) / 1000000 )) GB in $ROOT"
fi
[ ! -e "$ROOT/.generalsx-modern" ] && [ -n "$(ls -A "$ROOT")" ] && die "$ROOT exists and was not made by this setup"
: > "$ROOT/.generalsx-modern"; rm -f "$ROOT/ready"

say "Copying the game data (about $((NEED / 1000)) MB)..."
copy_data() {	# <from> <to>
	local from="$1" to="$2" f d
	mkdir -p "$to"
	while IFS= read -r -d '' f; do
		case "$(basename "$f" | tr '[:upper:]' '[:lower:]')" in generalsx.big|generalsx_hd_*.big) continue;; esac
		cp --reflink=auto -f "$f" "$to/"
	done < <(find "$from" -maxdepth 1 -type f -iname '*.big' -print0)
	d="$(child "$from" Data)"
	if [ -n "$d" ]; then mkdir -p "$to/Data"; cp -R --reflink=auto -f "$d/." "$to/Data/"; fi
}
copy_data "$ZH" "$GAME"
if [ -n "$BASE" ] && [ "$BASE" != "$ZH" ]; then copy_data "$BASE" "$GAME/ZH_Generals"; fi

say "Installing the program..."
rm -rf "$APP"; mkdir -p "$APP"
cp -R "$HERE/game/." "$APP/"
cp -R "$HERE/licenses" "$APP/" 2>/dev/null || true
cp "$HERE/install.sh" "$HERE/modern-options.ini" "$HERE/new-player-options.ini" "$APP/"
for t in "$APP"/generalsx_hd_*.big; do [ -f "$t" ] && cp --reflink=auto -f "$t" "$GAME/"; done
write_options

mkdir -p "$(dirname "$BIN")" "$(dirname "$DESKTOP")" "$(dirname "$ICON")"
cat > "$BIN" <<S
#!/bin/sh
# GeneralsX Modern: starts the game in its private copy of Zero Hour
cd "$GAME" || exit 1
export CNC_GENERALS_ZH_PATH="$GAME"
[ -d "$GAME/ZH_Generals" ] && export CNC_GENERALS_INSTALLPATH="$GAME/ZH_Generals/"
exec "$APP/run.sh" "\$@"
S
chmod +x "$BIN"
cp "$HERE/icon.png" "$ICON"
cat > "$DESKTOP" <<S
[Desktop Entry]
Type=Application
Name=GeneralsX Modern
Comment=Modern graphics for Command & Conquer Generals: Zero Hour
Exec="$BIN"
Icon=generalsx-modern
Categories=Game;StrategyGame;
Terminal=false
StartupWMClass=GeneralsXZH
S
command -v update-desktop-database > /dev/null 2>&1 && update-desktop-database "$DATA/applications" > /dev/null 2>&1 || true
printf 'source %s\n' "$ZH" > "$ROOT/ready"

say ""
say "Done. Start GeneralsX Modern from your application menu, or run: $BIN"
command -v vulkaninfo > /dev/null 2>&1 && ! vulkaninfo --summary > /dev/null 2>&1 && say "Note: no working Vulkan driver was found. The game needs a graphics card with Vulkan 1.3 and its current driver."
say "To remove it later: \"$APP/install.sh\" --uninstall"
