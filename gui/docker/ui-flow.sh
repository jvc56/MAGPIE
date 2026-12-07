#!/bin/sh
# Run inside the toolchain image by ui-check.sh. The coordinates are those of
# the 1440x960 Quackle-style layout.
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
click 971 811            # Set rack
click 775 811            # the rack field
xdotool type --delay 50 AEINRST
xdotool key Return
sleep 3
shot 1-generated
click 120 205            # the first choice
shot 2-selected
click 328 66 5           # Simulate
shot 3-simulated
click 1055 150 3         # Commit the selected choice
shot 4-committed
click 971 811            # Set rack
click 775 811
xdotool type --delay 50 EIOU
xdotool key Return
sleep 2
# Drag the first rack tile to 9H, under the A of the word just played.
xdotool mousemove 522 817 mousedown 1
sleep 0.2
xdotool mousemove 540 790
sleep 0.2
xdotool mousemove 819 539
sleep 0.2
xdotool mouseup 1
sleep 1
shot 5-dragged
kill "$app" 2>/dev/null || true
