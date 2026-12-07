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
