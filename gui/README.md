# MAGPIE Dioxus

The desktop and web app (MAGPIE_GUI_PLAN.md). The engine-side crates it uses
are in `api/`.

## Desktop

The app starts a copy of itself as the engine process. On Linux, the
toolchain image has WebKitGTK and `dx`:

```bash
./gui/docker/run.sh sh -c 'cd gui && dx build --platform desktop'
./gui/docker/ui-check.sh          # scripted run under Xvfb, with screenshots
```

The app finds data in `MAGPIE_DATA`, the user data directory, or the
repository's `data/`.

## Web

The engine runs in a Web Worker (`api/web-worker/engine-worker.js`) as
Emscripten-compiled C. `dx` serves `gui/public/` at the site root, so the
engine and its data go there:

```bash
# The engine: gui/public/engine/
docker run --rm -u $(id -u):$(id -g) -e HOME=/tmp \
  -e EM_CACHE=/src/.gui-docker-cache/emcache -v $PWD:/src -w /src \
  emscripten/emsdk:6.0.12 make -f Makefile-wasm -j magpie_gui_worker
# The lexica: gui/public/data/, every one data-manifest.json pins (about
# 180 MB), from data/ where it matches and otherwise downloaded
python3 gui/scripts/package_web_data.py
# The app
./gui/docker/run.sh sh -c 'cd gui && dx build --platform web'
```

The engine's threads need a cross-origin isolated page. Serve the build
(`gui/target-docker/dx/magpie-dioxus/debug/web/public/`) with
`Cross-Origin-Opener-Policy: same-origin` and
`Cross-Origin-Embedder-Policy: require-corp`, as `public/_headers` asks of
hosts that read it, or with `dx serve --platform web --cross-origin-policy`.
On a host that sends neither, `public/isolation.js` adds them with a service
worker, at the cost of one reload.

`--features mock` swaps the engine for a canned one, on either platform.

## Tests

```bash
./gui/docker/run.sh sh -c 'cd gui && cargo test --features desktop'   # unit tests
cd api && cargo test --release --workspace        # API and the contract suite
```

Each contract test starts its own engine process, so where memory is short,
limit how many run at once: `cargo test ... -- --test-threads 1`.

The same suite runs against the web engine in a browser, through
wasm-bindgen-test-runner (the version `api/Cargo.lock` pins for
`wasm-bindgen`) and a WebDriver. It needs the engine worker and the packaged
data in `public/`, as for the web build, and `testdata/`:

```bash
cd api && CARGO_TARGET_WASM32_UNKNOWN_UNKNOWN_RUNNER=$PWD/contract-tests/web-runner.sh \
  CHROMEDRIVER=$(command -v chromedriver) \
  cargo test --target wasm32-unknown-unknown -p contract-tests --test web
```

`GECKODRIVER` in place of `CHROMEDRIVER` runs it in Firefox.

The engine's speed through the app (D23) is checked against the command
line's by timing the same seeded sim both ways. The `sim_bench` example's
doc comment gives the command line's commands:

```bash
cd api && cargo run --release -p contract-tests --example sim_bench -- 4 5   # threads, rounds
```

`build.rs` makes the app's release link on Linux optimize the engine with
gcc's LTO, as the command line's link does. Without it, the engine was about
3% slower, and with it the two measured within 1%. The engine process the
example starts has no LTO unless it is built with
`RUSTFLAGS="-C link-arg=-fuse-ld=bfd -C link-arg=-flto=2"`.

`e2e/` runs Playwright and axe-core on a web build: every view checked
against WCAG 2.1 AA, and keyboard-only flows, in Chromium and WebKit at
desktop size and in Galaxy S21 and iPhone profiles. Build the app as above,
then:

```bash
cd gui/e2e && npm ci && npx playwright install chromium webkit
npx playwright test                       # serves the debug build itself
MAGPIE_GUI_WEB_DIR=$PWD/../target-docker/dx/magpie-dioxus/release/web/public npx playwright test
MAGPIE_GUI_BROWSERS=chromium npx playwright test   # one browser
```

`MAGPIE_GUI_CHROMIUM` runs a Chromium already installed instead of
Playwright's own. `.github/workflows/test-gui.yml` runs all of it in CI.

## Packages

`.github/workflows/release-gui.yml` builds them on the command line's
release tags, and `.github/workflows/deploy-web.yml` deploys the site by
hand. Locally:

```bash
# The data every package ships: CSW24, NWL23 and the share links' files
python3 gui/scripts/package_desktop.py stage-data /tmp/stage
# Linux: a .deb from a release build, in the toolchain image (Ubuntu 22.04)
./gui/docker/run.sh sh -c 'cd gui && dx build --platform linux --release'
./gui/docker/run.sh python3 gui/scripts/package_desktop.py deb --version 0.1.5 \
  --arch x86_64 --binary gui/target-docker/dx/magpie-dioxus/release/linux/app/magpie-dioxus \
  --data /tmp/stage --out gui/target-docker/packages
# Windows: cross-built with llvm-mingw's bin/ on PATH; prints the app folder
# (exe, assets, WebView2Loader.dll) that windows/magpie-dioxus.iss packages
gui/scripts/build_windows.sh x86_64
```

On macOS, `package_desktop.py macos` joins an arm64 and an x86_64 build into
a universal, ad-hoc signed `MAGPIE.app` in a `.dmg`, as the workflow does.
Run in the toolchain image, `/tmp/stage` is the container's, so stage the
data there in the same command, or under the repository.
