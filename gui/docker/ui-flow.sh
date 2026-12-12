#!/bin/sh
# Run inside the toolchain image by ui-check.sh. The coordinates are those of
# the 1440x960 default panel layout (src/layout.rs).
set -u
out=/src/gui/target-docker/ui
mkdir -p "$out"
export DISPLAY=:99
# A fresh settings and autosave folder each run.
XDG_DATA_HOME=$(mktemp -d)
export XDG_DATA_HOME
Xvfb :99 -screen 0 1440x960x24 >/dev/null 2>&1 &
sleep 1
./target-docker/dx/magpie-dioxus/debug/linux/app/magpie-dioxus >"$out/app.log" 2>&1 &
app=$!
sleep 12
click() { xdotool mousemove "$1" "$2" click 1; sleep "${3:-1}"; }
shot() { import -window root "$out/$1.png"; }
shot 0-start
click 760 893            # the rack, typed in the tiles' place
xdotool type --delay 50 AEINRST
xdotool key Return
sleep 3
shot 1-generated
click 162 203 6          # the Sim tab, which starts a sim
click 100 420            # the first choice
shot 2-simulated
xdotool key ctrl+Return; sleep 3   # Commit the selected choice (the Move box is under Moves)
shot 3-committed
click 760 893            # the rack, typed in the tiles' place
xdotool type --delay 50 EIOU
xdotool key Return
sleep 2
# Drag the first rack tile to 9H, under the A of the word just played.
xdotool mousemove 684 893 mousedown 1
sleep 0.2
xdotool mousemove 680 860
sleep 0.2
xdotool mousemove 796 530
sleep 0.2
xdotool mouseup 1
sleep 1
shot 4-dragged
kill "$app" 2>/dev/null || true
