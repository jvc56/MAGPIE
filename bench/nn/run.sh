#!/bin/bash
# Builds and runs the belief-inference network benchmark: the kernel unit tests
# with timings, then both networks against values captured from PyTorch, on
# every kernel path this CPU supports, one thread.
#
# usage: bench/nn/run.sh <weights dir holding belief.bin and observer.bin>
#   CC      compiler (default cc)
#   MARCH   target flag (default: -march=nehalem on x86-64, none elsewhere)
#   BLAS=1  also build the networks on Apple's Accelerate (macOS only)
set -u
cd "$(dirname "$0")"
W=${1:?weights directory}
CC=${CC:-cc}
case "$(uname -m)" in
  x86_64 | amd64) MARCH=${MARCH:--march=nehalem} ;;
  *) MARCH=${MARCH:-} ;;
esac
EXE=""
case "$(uname -s)" in MINGW* | MSYS* | CYGWIN*) EXE=.exe ;; esac
CFLAGS="-O3 -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra $MARCH"
SRC=../../src
K=$SRC/compat/nn_kernels.c
OUT=out
mkdir -p $OUT
fail=0
build() { echo "+ $*"; "$@" || { echo "BUILD FAILED"; fail=1; }; }

echo "== machine"
uname -a
$CC --version | head -1
case "$(uname -s)" in
  Linux) grep -m1 "model name" /proc/cpuinfo; nproc ;;
  Darwin) sysctl -n machdep.cpu.brand_string; sysctl -n hw.ncpu ;;
  *) echo "${PROCESSOR_IDENTIFIER:-unknown}"; echo "${NUMBER_OF_PROCESSORS:-?} processors" ;;
esac

echo "== build"
build $CC $CFLAGS -I$SRC/compat nn_kernels_test.c $K -o $OUT/nn_kernels_test$EXE -lm
build $CC $CFLAGS belief_net_test.c $SRC/ent/belief_net.c $K -o $OUT/belief_test$EXE -lm
build $CC $CFLAGS observer_net_test.c $SRC/ent/observer_net.c $K -o $OUT/observer_test$EXE -lm
if [ "${BLAS:-0}" = 1 ]; then
  build $CC $CFLAGS -DBELIEF_USE_BLAS belief_net_test.c $SRC/ent/belief_net.c $K -o $OUT/belief_test_blas -framework Accelerate -lm
  build $CC $CFLAGS -DBELIEF_USE_BLAS observer_net_test.c $SRC/ent/observer_net.c $K -o $OUT/observer_test_blas -framework Accelerate -lm
fi
[ $fail = 0 ] || exit 1

echo "== kernel tests and timings"
$OUT/nn_kernels_test$EXE --bench || fail=1

for path in portable neon sse2 avx2; do
  NNK_PATH=$path $OUT/belief_test$EXE "$W/belief.bin" belief_fixtures.bin > $OUT/belief_$path.txt 2>&1
  code=$?
  if [ $code = 3 ]; then continue; fi   # path not available on this CPU
  echo "== belief network, $path"
  cat $OUT/belief_$path.txt
  [ $code = 0 ] || fail=1
  echo "== observer network, $path"
  NNK_PATH=$path $OUT/observer_test$EXE "$W/observer.bin" observer_fixtures.bin || fail=1
done
case "$(uname -m)" in
  x86_64 | amd64)
    for path in portable sse2 avx2; do
      NNK_FTZ=1 NNK_PATH=$path $OUT/belief_test$EXE "$W/belief.bin" belief_fixtures.bin > $OUT/belief_ftz_$path.txt 2>&1
      [ $? = 3 ] && continue
      echo "== belief network, $path, denormals flushed"; cat $OUT/belief_ftz_$path.txt
      echo "== observer network, $path, denormals flushed"
      NNK_FTZ=1 NNK_PATH=$path $OUT/observer_test$EXE "$W/observer.bin" observer_fixtures.bin || fail=1
    done ;;
esac
if [ "${BLAS:-0}" = 1 ]; then
  echo "== belief network, Accelerate"
  $OUT/belief_test_blas "$W/belief.bin" belief_fixtures.bin || fail=1
  echo "== observer network, Accelerate"
  $OUT/observer_test_blas "$W/observer.bin" observer_fixtures.bin || fail=1
fi
echo "== result: $([ $fail = 0 ] && echo PASS || echo FAIL)"
exit $fail
