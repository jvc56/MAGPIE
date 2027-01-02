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
# The runner's web server (tiny_http 0.12) can leave a browser's connection
# unserved when several open at once: two are queued for one waiting thread,
# and the second waits until some other connection closes, which took Chrome
# a minute and Firefox two. So one is opened and closed every second here;
# the thread that served it then takes the one left waiting. (Browser
# settings against idle connections cured Firefox, but not Chrome.)
WASM_BINDGEN_TEST_ADDRESS=${WASM_BINDGEN_TEST_ADDRESS:-127.0.0.1:$(python3 -c '
import socket
with socket.create_server(("127.0.0.1", 0)) as server:
    print(server.getsockname()[1])')}
export WASM_BINDGEN_TEST_ADDRESS
while sleep 1; do
  curl -s -m 1 -o /dev/null "http://$WASM_BINDGEN_TEST_ADDRESS/webdriver.json" || true
done &
visitor=$!
trap 'kill "$visitor" 2>/dev/null || true' EXIT
wasm-bindgen-test-runner "$wasm" "$@"
