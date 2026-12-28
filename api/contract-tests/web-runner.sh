#!/bin/sh
# The runner for `cargo test --target wasm32-unknown-unknown -p contract-tests`
# (tests/web.rs): wasm-bindgen-test-runner, started in a folder that serves
# the web build's engine/ and data/ and the repository's testdata/gcgs/
# beside the test page, which the runner sends with COOP and COEP.
#
#   CARGO_TARGET_WASM32_UNKNOWN_UNKNOWN_RUNNER=$PWD/contract-tests/web-runner.sh \
#     cargo test --target wasm32-unknown-unknown -p contract-tests --test web
#
# The engine comes from `make -f Makefile-wasm magpie_gui_worker` and the
# data from gui/scripts/package_web_data.py, both into gui/public/
# (MAGPIE_WEB_SITE to use another folder). The runner's browser is set the
# usual way: CHROMEDRIVER or GECKODRIVER, and MAGPIE_TEST_CHROME for a
# Chrome binary of chromedriver's version, started with the flags it needs
# in a container.
set -eu
repo=$(cd "$(dirname "$0")/../.." && pwd)
site=${MAGPIE_WEB_SITE:-$repo/gui/public}
for needed in "$site/engine/engine-worker.js" "$site/data/manifest.json" "$repo/testdata/gcgs/success.gcg"; do
  if [ ! -f "$needed" ]; then
    echo "web-runner.sh: missing $needed" >&2
    exit 1
  fi
done
# The runner serves only files under its folder, not links out of it, so
# the files are hard-linked in (copied where that fails): no space, and
# fresh each run.
serve="$repo/api/target/web-runner-site"
rm -rf "$serve"
mkdir -p "$serve/testdata"
cp -al "$site/engine" "$site/data" "$serve/" 2>/dev/null || cp -a "$site/engine" "$site/data" "$serve/"
cp -a "$repo/testdata/gcgs" "$serve/testdata/"
if [ -n "${MAGPIE_TEST_CHROME:-}" ]; then
  printf '{"goog:chromeOptions": {"binary": "%s", "args": ["--no-sandbox", "--disable-dev-shm-usage"]}}\n' \
    "$MAGPIE_TEST_CHROME" > "$serve/webdriver.json"
fi
wasm=$1
shift
case "$wasm" in
  /*) ;;
  *) wasm="$PWD/$wasm" ;;
esac
cd "$serve"
wasm-bindgen-test-runner "$wasm" "$@"
