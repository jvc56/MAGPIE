#!/bin/sh
# Run inside the toolchain image by ui-check.sh. The coordinates are those of
# the 1440x960 Quackle-style layout.
set -u
out=/src/gui/target-docker/ui
mkdir -p "$out"
export DISPLAY=:99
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
kill "$app" 2>/dev/null || true
