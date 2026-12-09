#!/bin/bash
# Research only. Pre-endgame labels with solved endgames (README section F):
# starts one eqnetdata label process per seed, each on one core, and stops
# them at a deadline.
#
# From the repository root, after make magpie_test BUILD=no_pgo_release:
#
#   nohup bash lab/bingo_window/solved_labels.sh OUT_DIR FIRST_SEED PROCESSES \
#     "2026-12-09 07:00" > /dev/null 2>&1 &
#
# The seeds are FIRST_SEED to FIRST_SEED + PROCESSES - 1. The deadline is in
# this machine's local time; without one the processes run until stopped.
# Stop earlier: touch OUT_DIR/STOP (the processes are killed within 5 s), or
# kill $(cat OUT_DIR/pids). Progress: grep -c "eqnetdata: position"
# OUT_DIR/low_s*.log. A stopped process leaves a file that ends mid-position;
# solved_features.sh trims it. EQNET_BIN names another binary.
OUT=$1
FIRST=$2
PROCESSES=$3
DEADLINE_TEXT=${4:-}
BIN=${EQNET_BIN:-./bin/magpie_test}
if [ -z "$OUT" ] || [ -z "$FIRST" ] || [ -z "$PROCESSES" ]; then
  echo "usage: solved_labels.sh OUT_DIR FIRST_SEED PROCESSES [\"YYYY-MM-DD HH:MM\"]" >&2
  exit 1
fi
if [ "$FIRST" -le 0 ]; then
  echo "seeds start above 0: at seed 0 the first endgame is seeded by the clock" >&2
  exit 1
fi
if [ ! -x "$BIN" ] || [ ! -e ./data ]; then
  echo "run from the repository root: no $BIN or no ./data here" >&2
  exit 1
fi
DEADLINE=0
if [ -n "$DEADLINE_TEXT" ]; then
  DEADLINE=$(python3 -c 'import sys, time
print(int(time.mktime(time.strptime(sys.argv[1], "%Y-%m-%d %H:%M"))))' "$DEADLINE_TEXT") || exit 1
fi
mkdir -p "$OUT" || exit 1
rm -f "$OUT/STOP"
start=$(date +%s)
echo "start $(date) deadline=${DEADLINE_TEXT:-none} binary=$BIN" > "$OUT/solved_labels.status"
pids=""
seed=$FIRST
while [ "$seed" -lt $((FIRST + PROCESSES)) ]; do
  if [ -e "$OUT/low_s$seed.txt" ]; then
    echo "$OUT/low_s$seed.txt exists: not overwriting it" >> "$OUT/solved_labels.status"
  else
    EQNET_OUT=$OUT/low_s$seed.txt EQNET_POSITIONS=100000 EQNET_SAMPLES=32 \
    EQNET_NUMPLAYS=12 EQNET_SEED=$seed EQNET_MIN_BAG=1 EQNET_MAX_BAG=7 \
    EQNET_STRIDE=1 EQNET_LABEL_SOLVED=1 \
    EQNET_SET="-poolshift exact -pegadjust CSW24_pegadjust -threads 1 -path ./data" \
    nice -n 3 "$BIN" eqnetdata > "$OUT/low_s$seed.log" 2>&1 &
    pids="$pids $!"
  fi
  seed=$((seed + 1))
done
echo $pids > "$OUT/pids"
echo "pids $pids" >> "$OUT/solved_labels.status"
# macOS: no idle sleep while this script lives.
if command -v caffeinate > /dev/null; then
  caffeinate -i -w $$ &
fi
while true; do
  alive=0
  for pid in $pids; do
    if kill -0 "$pid" 2> /dev/null; then
      alive=$((alive + 1))
    fi
  done
  now=$(date +%s)
  if [ $alive -eq 0 ]; then
    echo "all processes gone after $((now - start)) s" >> "$OUT/solved_labels.status"
    break
  fi
  reason=""
  if [ -e "$OUT/STOP" ]; then
    reason="STOP file"
  elif [ "$DEADLINE" -gt 0 ] && [ "$now" -ge "$DEADLINE" ]; then
    reason="deadline"
  fi
  if [ -n "$reason" ]; then
    echo "$reason: killing $alive processes after $((now - start)) s" >> "$OUT/solved_labels.status"
    for pid in $pids; do
      kill "$pid" 2> /dev/null
    done
    sleep 2
    break
  fi
  sleep 5
done
echo "end $(date)" >> "$OUT/solved_labels.status"
