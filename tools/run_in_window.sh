#!/bin/bash
# Runs tree-md in a private X server, away from the desktop of the user, plays a script of user input and takes
# pictures: for checking by eye what tests cannot see. Its configuration and its vault are in <directory>, so the
# notes of the user are not touched.
#
# usage: tools/run_in_window.sh <directory> [program] < script
#
# The script has one command a line: `shot` takes a picture (<directory>/shot-0.png and so on), `sleep 0.5` waits,
# everything else goes to xdotool (`mousemove 100 50`, `click 1`, `type abc`, `key ctrl+n`). Lines with # are comments.
# With ASK=1 the program gets no vault, so that it asks for one. The vault <directory>/vault stays for the next run. The output of the program is in <directory>/log.
# Needs xvfb-run, xdotool and import (ImageMagick).
set -u
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
[ $# -ge 1 ] || { sed -n '2,14p' "$0"; exit 2; }
mkdir -p "$1" && OUT=$(cd "$1" && pwd)
[ -n "${ASK:-}" ] && VAULT="" || VAULT=$OUT/vault
export VAULT OUT PROGRAM=${2:-$root/build/tree-md} SCRIPT
SCRIPT=$(cat)
export XDG_CONFIG_HOME=$OUT/config XDG_DATA_HOME=$OUT/data SDL_VIDEO_DRIVER=x11 SDL_AUDIODRIVER=dummy
export CNA_GRAPHICS_RENDERER=${CNA_GRAPHICS_RENDERER:-OPENGLES3}
unset WAYLAND_DISPLAY
rm -f "$OUT"/shot-*.png
xvfb-run -a -s "-screen 0 ${SCREEN:-1280x800}x24" bash -c '
"$PROGRAM" ${VAULT:+"$VAULT"} > "$OUT/log" 2>&1 & program=$!
for i in $(seq 100); do window=$(xdotool search --onlyvisible --class tree-md 2>/dev/null | head -1); [ -n "$window" ] && break; sleep 0.1; done
sleep 1.2
for i in 1 2 3 4 5; do xdotool windowmove "$window" 0 0; sleep 0.2; xdotool getwindowgeometry "$window" | grep -q "Position: 0,0" && break; done
xdotool windowfocus "$window"; sleep 0.4; n=0
while IFS= read -r line; do
    case "$line" in
        ""|"#"*) ;;
        shot) import -window root "$OUT/shot-$n.png"; n=$((n + 1)) ;;
        sleep*) $line ;;
        type*) xdotool type --delay 25 -- "${line#type }"; sleep 0.15 ;;
        *) xdotool $line; sleep 0.15 ;;
    esac
done <<< "$SCRIPT"
if kill -0 $program 2>/dev/null; then echo running; kill $program; wait $program 2>/dev/null; else wait $program; echo "ended with $?"; fi'
grep -v INFO "$OUT/log" | tail -${LOG_LINES:-15}
