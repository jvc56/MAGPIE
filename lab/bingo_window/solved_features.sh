#!/bin/bash
# Research only. Pre-endgame labels with solved endgames (README section F):
# after the label processes have stopped, trims each label file to its
# complete positions and writes the feature file of the same positions
# (low_s<seed>_f2.txt), then checks that the two files' rows match.
#
# From the repository root, on the machine and with the binary that wrote
# the labels:
#
#   bash lab/bingo_window/solved_features.sh OUT_DIR [SEED ...]
#
# Without seeds it takes every low_s<seed>.txt in OUT_DIR. One process a
# seed, all at once: about 20 s to start and 2 s per 100 positions each.
# EQNET_BIN names another binary.
OUT=$1
shift
BIN=${EQNET_BIN:-./bin/magpie_test}
HERE=$(dirname "$0")
if [ -z "$OUT" ] || [ ! -d "$OUT" ]; then
  echo "usage: solved_features.sh OUT_DIR [SEED ...]" >&2
  exit 1
fi
if [ ! -x "$BIN" ] || [ ! -e ./data ]; then
  echo "run from the repository root: no $BIN or no ./data here" >&2
  exit 1
fi
if [ -f "$OUT/pids" ]; then
  for pid in $(cat "$OUT/pids"); do
    if ps -p "$pid" -o command= 2> /dev/null | grep -q eqnetdata; then
      echo "label process $pid is still running: stop it first (touch $OUT/STOP)" >&2
      exit 1
    fi
  done
fi
SEEDS="$*"
if [ -z "$SEEDS" ]; then
  for file in "$OUT"/low_s*.txt; do
    name=$(basename "$file" .txt)
    case "$name" in
      *_f2) ;;
      *) SEEDS="$SEEDS ${name#low_s}" ;;
    esac
  done
fi
start=$(date +%s)
DONE=""
for seed in $SEEDS; do
  line=$(python3 "$HERE/solved_trim.py" "$OUT" "$seed") || exit 1
  count=${line#* }
  if [ "$count" -le 0 ]; then
    echo "seed $seed: no complete position, skipped" >&2
    continue
  fi
  EQNET_OUT=$OUT/low_s${seed}_f2.txt EQNET_POSITIONS=$count EQNET_SAMPLES=32 \
  EQNET_NUMPLAYS=12 EQNET_SEED=$seed EQNET_MIN_BAG=1 EQNET_MAX_BAG=7 \
  EQNET_STRIDE=1 EQNET_LABEL_SOLVED=1 EQNET_FEATURES_ONLY=1 \
  EQNET_SET="-poolshift exact -pegadjust CSW24_pegadjust -threads 1 -path ./data" \
  nice -n 3 "$BIN" eqnetdata > "$OUT/low_s${seed}_f2.log" 2>&1 &
  DONE="$DONE $seed"
done
wait
echo "features: $(($(date +%s) - start)) s"
python3 "$HERE/solved_check.py" "$OUT" $DONE
