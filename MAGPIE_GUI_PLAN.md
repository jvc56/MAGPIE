# MAGPIE GUI Plan: Dioxus, native desktop + web (desktop and phone browsers)

Status: draft · decisions D1–D58 made (section 12) · third review loop finished; answers recorded 2026-12-07; no open questions · Last updated: 2026-12-07

## 1. Goals

- **One GUI codebase** that runs as a desktop app (Windows, macOS, Linux) and as a website, in desktop and phone browsers, built with [Dioxus](https://dioxuslabs.com) (pinned to an exact 0.7 release; D10).
- **Phones are supported only through the web build** (D1): the website in phone and tablet browsers. There are no native iOS or Android apps, and none are planned. Android Chrome is tested on a real phone (D30); iOS Safari is supported on a best-effort basis (D49).
- **A new GUI, not a replacement** (D16, D17): it lives on its own site. The current browser UI in `wasmentry/` stays deployed and maintained for now, to be deprecated later (D55), and the GUI's engine changes are additive so they can't break it (D40).
- **The UI code doesn't know which platform it's on.** Platform differences sit behind two seams: the engine client (section 5) and a small platform-services module (section 6.3).
- **All GUI code lives in `gui/`.** Anything outside `gui/` is engine-side API work that the GUI depends on.
- **The C → Rust engine migration needs no changes inside `gui/`.** The GUI depends on a stable Rust API (`magpie-client`) and never on C, FFI, Emscripten, or MAGPIE's command-string formats.
- **The desktop app runs the C engine natively**, in a child process of the same executable (D24), built at the same portable instruction-set level as the released CLI (D23), with no wasm in the desktop app.
- **Phones are a first-class layout**, not a shrunken desktop: touch input, a portrait layout, and phone memory and thread limits are designed in from Phase 1.
- **English only** (D19), **dark mode by default** (D39), and **every lexicon in the latest MAGPIE-DATA tarball** (D36).
- **v1 is Phases 0–5** (section 10), with the feature scope in D18.

### Non-goals for v1

- Native iOS and Android apps.
- Replacing, retiring, or changing `wasmentry/`.
- Reusing the `wasmentry/` UI code (its page, CSS, and app modules). What is reused is listed in §7.2: the worker plumbing and its helpers, ported into the web engine bundle, and a few UI modules ported with their tests.
- Translations (D19).
- Clocks, timed thinking, and Watch Magpie selfplay (D16).
- Fullstack/server features. The web build is a static site, and all engine work runs client-side.
- The rack info table (RIT) on the web (D13).
- 21×21 boards (D26).
- TUI changes. `tui/` is left alone.

## 2. The two rules

1. **`gui/` source depends only on the `api/` crates.** It never depends on `magpie-sys`, never calls C, never builds strings for or parses strings from MAGPIE commands, and never references Emscripten artifacts by filename. (The desktop executable does link the engine, through `magpie-client`, because the engine child process is the same executable; D24.)
2. **`gui/src` has no `cfg` outside `gui/src/platform/`.** Components, state, and styling compile the same way for every target. `main.rs` calls `magpie_client::run_engine_if_requested()` and then `platform::launch(App)`, which holds the desktop window configuration and the web launch. Platform-specific dependencies are declared only in `[target.'cfg(…)'.dependencies]`. Layout differences between phone and desktop are CSS (media and container queries), not `cfg`s.

If a GUI feature needs something the API doesn't offer, the fix goes into `api/` (and, if needed, the C `cmd_api`), not around it in `gui/`.

## 3. Architecture

```
┌──────────────────────────────── gui/ ─────────────────────────────────┐
│  Dioxus components · app state (signals) · CSS (responsive, dark)    │
│  index.html (theme + isolation bootstrap) · public/ (SW, manifest)   │
│  assets/js/tile-drag.mjs (pointer capture, hit-testing)              │
│  platform/ (launch, files, settings, clipboard, visibility; cfgs)    │
└───────────────┬──────────────────────────────────────────────────────┘
                │ depends only on
┌───────────────▼───────────────────── api/ ───────────────────────────┐
│  magpie-types   pure data + serde: Position, Move, GameRecord,       │
│                 AnalysisRequest/Event, LexiconInfo, errors,          │
│                 engine protocol messages, PROTOCOL_VERSION           │
│                                                                       │
│  magpie-client  Engine handle with typed async methods; serializes   │
│                 protocol messages, never parses engine text          │
│    ├─ native backend (cfg not wasm32)                                │
│    │    engine child process (same executable) over stdin/stdout     │
│    └─ web backend (cfg wasm32)                                       │
│         Web Worker running the engine bundle                         │
│         declares the worker bundle as its own asset (dist/web)       │
│                                                                       │
│  magpie-sys     raw FFI to cmd_api.h (bindgen) + build.rs            │
│  web-worker/    worker entry + glue; builds magpie-client/dist/web   │
│                 today: Emscripten C build · later: Rust wasm         │
└───────────────┬──────────────────────────────────────────────────────┘
                │ both engines relay JSON to one C dispatcher
        src/ (C engine + JSON protocol dispatcher, later Rust), Makefile, Makefile-wasm
```

The `magpie-client` public API is **the contract**. Its internals (backends, sys crate, worker bundle) can change completely during the engine migration without the GUI noticing.

**One protocol, implemented once.** Both backends speak the same versioned JSON protocol to an isolated engine: a Web Worker on the web, a child process on desktop (D24). The protocol is implemented in C, in one dispatcher behind a new `cmd_api` entry point that takes a JSON request and emits JSON events (§9 item 2). It builds the engine commands and turns their results into protocol events. The Rust engine-mode loop and the JS worker are thin relays, so command construction and output parsing exist once, and the contract tests exercise that one implementation. The Rust port later replaces the dispatcher, not the relays' callers.

Inside, each engine has two contexts (§5.3): one **analysis handle** (a `Magpie` handle from `cmd_api`) and one **game context** (a per-engine version of the session code in `src/impl/browser_game.c`, which works on GCG text with the WMP off). Phones add no backend. A phone browser runs the same web build and web backend as a desktop browser, with smaller default budgets (D6, D29) and the narrow layout (D4).

## 4. Repository layout

```
MAGPIE/
├── api/                          # engine-side; the contract the GUI uses
│   ├── Cargo.toml                # workspace for the api crates
│   ├── magpie-types/
│   ├── magpie-client/
│   │   ├── src/lib.rs            # public API (the contract)
│   │   ├── src/native/           # child-process backend; engine-mode relay loop
│   │   ├── src/web/              # Web Worker backend; asset!() for dist/web (wasm32 only)
│   │   ├── src/budget.rs         # default threads, TT, WMP per target and device
│   │   ├── src/pool.rs           # pools continued sim runs (as combineSim does today)
│   │   ├── src/mock.rs           # feature "mock": canned engine for UI work
│   │   └── dist/web/             # worker bundle build output (gitignored), stable names
│   ├── magpie-sys/               # bindgen over src/impl/cmd_api.h; build.rs
│   ├── web-worker/               # worker JS relay + Emscripten link config
│   └── contract-tests/           # same test suite run against every backend
├── gui/                          # all GUI code
│   ├── Cargo.toml
│   ├── Dioxus.toml
│   ├── index.html                # inline theme script, manifest link, isolation bootstrap
│   ├── public/                   # served unhashed at the site root: isolation-worker.js, manifest.webmanifest, icons
│   ├── assets/                   # CSS, fonts, tile/board art, js/tile-drag.mjs
│   └── src/
│       ├── main.rs               # engine-mode check, then platform::launch(App); no cfgs
│       ├── app.rs                # root component, routing
│       ├── state/                # signals/stores: game, analysis, settings
│       ├── components/           # board, rack, move list, panels, dialogs, tile picker
│       ├── views/                # Analyze, Play, Review, Lexicons, Settings
│       └── platform/             # launch, files, settings, clipboard, visibility
├── src/  test/  tui/  wasmentry/ …   # unchanged except additive API work (§9)
```

`gui/Cargo.toml` depends on `magpie-client = { path = "../api/magpie-client" }` and `magpie-types`. It doesn't depend on `magpie-sys`.

Use separate Cargo workspaces (`api/`, `gui/`) rather than one root workspace, so the GUI's dependency tree and `dx` tooling don't leak into engine builds. Revisit this when the engine becomes a Rust crate. At that point a root workspace containing `engine/`, `api/`, and `gui/` is reasonable, and it only touches files outside `gui/` (plus possibly `gui/Cargo.lock`).

## 5. The contract: `magpie-types` and `magpie-client`

### 5.1 Design principles

- **Typed, not stringly.** The GUI never sees a MAGPIE command string or raw output. Commands and their parsing live in the C protocol dispatcher (§3), which `magpie-client` reaches through typed messages; they disappear when the Rust engine can return structs directly.
- **Runtime-agnostic async.** Methods return plain `Future`s and `Stream`s, using `futures` and `async-channel`, with no tokio or wasm-bindgen-futures in the public API. That way the same signatures work in Dioxus desktop (tokio underneath) and on the web (browser event loop). Don't require `Send` on public futures, because wasm types aren't `Send`.
- **The GUI owns game state; the engine is a service.** The canonical game is a `GameRecord` in GUI state: events, racks, notes, rules, and the position after each event. It round-trips through GCG text, which is what the game context works on, and the game context already returns the position after each event (`browser_game.c` returns `positions: [{cgp, onTurn, owners, note}]`). History navigation therefore needs no engine call, and autosave covers everything an engine crash or a discarded browser tab would lose.
- **Analysis is of a game at a turn, not of a bare position.** Loading a CGP into the engine resets its game history (`impl_load_cgp` → `config_invalidate_everything`, `config.c:4207`), and a sim uses inference only when the history has events (`config.c:5095`). So `analyze` takes the `GameRecord` and an event index, and the engine loads the game up to that event. Sims at a game turn use inference by default on every platform, as the CLI does (D34); the computer's move doesn't infer in v1 (D47). A position pasted as a CGP is a `GameRecord` with no events, and its sims run without inference.
- **The same tables everywhere.** The CLI's `magpie_create` turns on the leave-specific tables automatically: the inference temperature table (`<lexicon>_inftemp.csv`) and the pre-endgame adjustments (`<lexicon>_pegadjust.csv`). The wasm handle and `browser_game` are created with them off, because one `use_wmp` flag switches them together with the WMP and RIT. Every engine context the GUI creates turns those two tables on, independently of the WMP and RIT. That needs no new engine option: the dispatcher creates its contexts with `use_wmp=false` and then sets each table with the existing settings (`-wmp`, `-rit`, `-ritmmap`, `-pegadjust`, `-inftemps`, `-scensus`, most of which accept `auto`; `cmd_api.h:76-79`, `config.c:18261-18340`), so static move generation and inference use the same tables on desktop, on the web, and in the CLI. The census rollout, another `auto_tables` effect, only speeds rollouts up and finds the same moves (`census_rollout.h:23`); it is on automatically on desktop and off on the web (D41). Four lexica (DISC2, DSW25, OSPS49, RD29) have no inftemp table; inference there falls back to the engine's hard margin, which works. PAT weights (`strategy/<lexicon>.pat`, which every tarball lexicon has) are on by default and affect static play too (`config.c:1472-1514`, `:4664`), so they are part of "the same tables": the desktop data and the web packaging both carry them.

  On the web, `auto` finds nothing today. Auto picks a table only when `config_table_file_bytes` gets its size, through `stat` (`config.c:9453-9466`, `:11120-11125`, `:9477` for PAT), but the worker puts lexicon files only into `fileproxy`'s memory cache (`wasm-worker.js:238-244`), not onto the Emscripten filesystem. Named tables load, because their loaders read through `fileproxy`. The test build hides this, since it sees real files (`-sNODERAWFS=1`, `Makefile-wasm:41`). The fix is internal (§9 item 6): `config_table_file_bytes` falls back to a new `fileproxy` helper that returns a cached file's size. `wasmentry/` precaches no table files, so its output doesn't change.
- **Streaming analysis.** Long operations (sim, endgame, PEG, inference) return a handle that yields progress and partial results, with `stop()` and `set_paused()`. Neither blocks: the engine answers on another thread or process, so their effects arrive as events (`Stopped`, `Paused`, `Resumed`). All four pause in place (D15, D25).
- **Budgets are engine config, not GUI logic.** Threads, transposition-table size, and the WMP policy come from `EngineConfig`. `magpie-client` picks the defaults: one set for desktop, and on the web a phone or desktop tier chosen from the device, as `wasmentry/device-budget.mjs` does today. The GUI only shows them as settings.
- **Versioned.** `magpie-types` exports `PROTOCOL_VERSION`. The engine (worker or child process) reports its version at handshake, and a mismatch is a hard error with a clear message.

### 5.2 Sketch

```rust
// magpie-types (pure data, serde, no I/O)
pub struct Position { /* board, racks, scores, bag, to-move; CGP-convertible */ }
pub struct Move { pub tiles: MoveTiles, pub score: i32, pub equity: f64, pub leave: Rack, /* … */ }
pub struct GameRecord { pub rules: GameRules, pub players: [Player; 2], pub initial: Option<Position>, pub events: Vec<GameEvent> }
pub struct GameEvent { pub action: GameAction, pub after: Position, /* rack, score, note, owners, … */ }
pub struct LexiconInfo { pub name: String, pub distribution: LetterDistribution, pub has_wordmap: bool, /* inference table, … */ }

pub enum AnalysisRequest {
    Sim(SimParams),          // plies, iterations / time, threads, plus:
                             //   candidates, protected moves (the played move in review),
                             //   known opponent tiles, prior results to continue (pooled)
    Endgame(EndgameParams),
    Peg(PegParams),          // includes "resume", whose state the engine holds (§5.3)
    Infer(InferParams),
}
pub enum AnalysisEvent {
    Progress(Progress),             // iterations, elapsed, phase (e.g. "inferring"), status text
    Snapshot(AnalysisSnapshot),     // current ranked results (from JSON status)
    Finished(AnalysisResult),       // AnalysisResult carries its source: live or opening book (D20)
    Stopped(Option<AnalysisResult>),// the result at the stop; None if stopped before the analysis had one (§5.3)
    Paused,                         // no worker is still running (§9 item 5)
    Resumed,
}

pub struct EngineConfig {
    pub budget: EngineBudget,       // threads, tt_mib, wmp policy, rit; defaults per target/device
    /* data paths (desktop), test-only bundle URL override (web), … */
}

// magpie-client
pub struct Engine { /* backend handle; cheap to clone */ }

impl Engine {
    pub async fn connect(cfg: EngineConfig) -> Result<Engine, EngineError>;

    // data / lexica
    pub async fn lexica(&self) -> Result<Vec<LexiconInfo>, EngineError>;
    pub fn ensure_lexicon(&self, name: &str) -> impl Stream<Item = DataEvent>; // fetch/cache/prepare

    // game context: run alongside an analysis (§5.3)
    pub async fn evaluate_move(&self, game: &GameRecord, at: usize, mv: &MoveInput) -> Result<MoveCheck, EngineError>;
    pub async fn generate(&self, game: &GameRecord, at: usize, opts: GenOpts) -> Result<Vec<Move>, EngineError>; // static (D35)
    pub async fn apply(&self, game: &GameRecord, action: GameAction) -> Result<GameRecord, EngineError>;
    pub async fn import_gcg(&self, text: &str, lexicon: &str) -> Result<GameRecord, EngineError>;
    pub async fn export_gcg(&self, game: &GameRecord) -> Result<String, EngineError>;

    // play against Magpie (D16): deal, live move, and live challenge are GameActions
    // in the game context; the computer's move runs on the analysis handle, with the
    // human's rack hidden from it (as wasmentry's analysis.mjs does)
    pub async fn computer_move(&self, game: &GameRecord, budget: ThinkBudget) -> Result<GameRecord, EngineError>;

    // analysis handle
    pub fn analyze(&self, game: &GameRecord, at: usize, req: AnalysisRequest) -> AnalysisHandle;
}

pub struct AnalysisHandle { /* events: Stream<Item = AnalysisEvent> */ }
impl AnalysisHandle {
    pub fn events(&self) -> impl Stream<Item = AnalysisEvent>;
    pub fn stop(&self);
    pub fn set_paused(&self, paused: bool); // fire-and-forget; Paused/Resumed (or a refusal in Progress) arrive as events
}
```

"Continue sim", "Continue selected", and "Add to sim", which the current web UI has, are `Sim` requests carrying prior results. `magpie-client` pools the new rollouts into the prior results, as `combineSim` in `wasmentry/analysis-model.mjs` does today. Pooling is only valid if every continuation uses a fresh seed, as the current UI does. (The engine's own sim resume isn't a substitute: it doesn't check the position, it resets when the candidate set changes, and through `cmd_api` it reruns inference.)

Only add methods as GUI features need them (v1 scope in section 10). For engine debugging, a `run_raw(cmd) -> String` method can exist behind a `dev-console` feature. GUI features must never depend on it.

### 5.3 Concurrency model

Each engine (worker or child process) has two contexts:

- **The analysis handle**: one `Magpie` handle (D7). While a command runs on it, `cmd_api` allows only status, stop, and pause calls, so its requests go through one queue in the dispatcher.
- **The game context**: a per-engine game context (§9 item 3). It holds a KWG/KLV configuration with the inference and pre-endgame tables but no WMP, and answers game operations and static move generation without touching the analysis handle.

**How the dispatcher is called.** Three C functions, none of which ever waits on a running command: `create(data paths, options)`; `request(json)`, which returns a JSON reply as soon as the request is accepted, refused, or answered (a game-context answer); and `poll()`, which returns the JSON events produced since the last call. Both relays call `poll` on a timer (every 100 ms, as `wasm-worker.js` polls today) and forward what it returns. Blocking is not an option on the web: joining a command thread whose status is USER_INTERRUPT blocks the very thread that starts and reclaims pthread workers, so the join never returns (`wasm-worker.js:172-178`). So `poll` reaps a command thread only once its status is FINISHED, and every "then" and "waits" in the table below is a state the dispatcher holds and `poll` advances, not a blocking call. A thread can't push events to the worker's JS thread, which is why the relays poll.

`request` can still take time: `magpie_run_async` loads a command's data on the calling thread (`cmd_api.c:170-176`), so a request that switches lexicon loads the KWG, KLV and any WMP or RIT before it returns, and `browser_game` discards its configuration whenever the lexicon changes (`browser_game.c:393-394`). The dispatcher can't fetch files, so `magpie-client` tracks which lexicon each context has loaded and runs `ensure_lexicon` (download or re-precache) before any request that switches it; the list of files a lexicon needs comes from the per-lexicon manifest (the web packaging, the desktop manifest of D45), not from engine errors, which name only the first missing file (`data_filepaths.c:157-161`) and skip missing auto tables silently. The GUI shows a lexicon switch as loading.

What a request does while an analysis runs:

| Request | Context | While an analysis is running |
|---|---|---|
| `apply`, `import_gcg`, `export_gcg`, `evaluate_move`, `generate` | game | Runs immediately, once §9 item 3 makes that safe; until then it waits. An `apply` that changes the analysed position (an edit at or before the analysed turn) stops the analysis; notes and edits to later turns don't (D33). |
| `analyze` | analysis | Stops the running analysis, then starts the new one. A paused analysis is discarded too, so the GUI warns before replacing it. |
| `computer_move` (D16) | analysis | Stops any analysis. While playing, the user's analysis of the current position is off during the computer's turn. |
| `ensure_lexicon`: WMP build (desktop) | none | Runs immediately, on the dispatcher's own thread. `cmd_api_build_wmp` can't be used here: it builds from the handle's loaded KWG and needs the handle idle (`cmd_api.c:291-292`, `cmd_api_wmp.h:8-11`). Instead the dispatcher loads X's KWG and letter distribution itself (`kwg_create`, `ld_create` take no `Config`) and calls `make_wmp_from_kwg_with_progress` (`wmp_maker.h:24`), then saves the file. Desktop contexts use `-wmp auto`, which checks for the file on every command and retries a table it left out once the file's size or mtime changes (`config.c:10034-10043`, `:9525-9548`), so the saved file is picked up by the next command; `-wmp true` would fail while the file is missing (`config.c:10380-10391`). Installing the built WMP with `cmd_api_install_wmp` at the handle's next idle point, after naming it (`wmp_maker.c:1124` leaves `wmp->name` unset), only saves the reload. |
| `ensure_lexicon`: WMP build (web) | analysis | Runs only while the analysis handle is idle, as in `wasmentry/`, with `cmd_api_build_wmp` from the handle's loaded KWG: no extra KWG copy and no file read, which matters because the worker may already have released the KWG's bytes. Overlapping a build with an analysis would add the build (178 MB for CSW24's WMP) and its threads to the 1 GB cap and the warmed pthread pool. Afterwards the dispatcher installs it and sets `-wmp true` explicitly, since `auto` drops a WMP that has no file (`config.c:10040-10043`); before switching lexicon it sends `set -wmp false -lex NAME` (`cmd_api_wmp.h:14-16`, as `engine-client.mjs:140` does). |
| `analyze` while a WMP build runs | analysis | Desktop: runs without the WMP, which only speeds move generation up; this happens on a lexicon's first use (D3). Web: waits for the build, which shows progress and can be cancelled. |
| `lexica`; `ensure_lexicon`: downloads | none | Runs immediately. |

When an analysis is stopped, the command thread still finishes and stores its output, which `magpie_get_last_command_output` returns after `magpie_await`. That output can't decide what `Stopped` carries: a sim stopped while inferring marks its sim results invalid (`config.c:5100-5110`), and the output then falls back to the static move list (`config_resolve_current_moves`, `config.c:7144-7150`), so it is never empty. The dispatcher decides from the sim results' validity: valid gives `Stopped(Some(result))`; invalid gives `Stopped(None)`, never unranked moves dressed as sim results. Validity alone isn't enough: a stop that lands after `infer()` returns but before the sim starts (`simmer.c:285-300`) returns before `rvs_reset` (`simmer.c:375-379`) without marking inference interrupted, so the results are marked valid while still holding the previous sim's, perhaps for another position. So the engine resets the sim results before inference starts (§9 item 5), and the dispatcher also checks that the results have samples for this request's plays. Contract tests stop a sim during inference and just after it, and expect `None`. For `infer`, endgame and PEG, Phase 3 defines when a stopped command has a usable result, with a contract test for each.

Engine-held state: `peg resume` depends on a checkpoint kept in the analysis handle's configuration. Loading a game doesn't discard it: it is keyed by the board, racks, lexicon, settings, and candidate sets, and a resume anywhere else is refused. Any `peg` that isn't a resume clears it, and it needs `-pegjson` with outcomes on. So the dispatcher records the most recent `peg` request (game, turn, parameters), offers resume when a new request matches it, and lets the engine check the key. After a page reload, app restart, or engine restart, the checkpoint is gone.

The handle count is hidden inside `magpie-client`. If a later feature needs two analysis handles, they must share read-only lexicon data (KWG/KLV/WMP) in C, since `src/ent/players_data.c` has no process-wide cache. Today the analysis handle and the game context each load their own KWG and KLV, and on the web the worker also keeps every fetched file's bytes for the session (`fileproxy.h`), so a lexicon costs about three times its KWG and KLV in the wasm heap. `fileproxy` can only drop its whole cache, and only after every cached stream is closed and its users joined (`fileproxy.h`), so releasing one lexicon's bytes needs a per-file release (§9 item 6). With it, the worker releases a lexicon's KWG and KLV2 bytes (the large files) once both contexts have loaded them. It keeps the table, PAT, letter-distribution, win% and layout files cached: every command re-resolves its `auto` tables (`config_load_data`, `config.c:16864`; `config.c:11119-11139`, `:16669-16690`), and on the web those files exist only in the cache, so releasing them would quietly unload PAT, inftemp and pegadjust. A contract test releases, runs a command, and checks those tables are still loaded. The worker fetches the KWG and KLV2 again (from the HTTP cache) when a context reloads that lexicon. Until it exists, Phase 0's memory measurement counts the 3×.

## 6. The GUI (`gui/`)

### 6.1 Rendering

Dioxus renders HTML/CSS everywhere: the DOM in the browser, and a system webview on desktop (WebView2 on Windows, WKWebView on macOS, WebKitGTK 4.1 on Linux). Treat **"it's a webview"** as the platform abstraction:

- The board is a CSS grid (or inline SVG for overlays such as move arrows and heatmaps). No canvas-only paths, so text selection, accessibility, and zoom work the same everywhere.
- **Tile movement runs in JavaScript**, in a module ported from `wasmentry/tile-drag.mjs` with its tests, shipped as a GUI asset and started through `document::eval`. Dioxus elements offer no pointer capture, and on desktop every pointer move would cross the webview-to-Rust bridge. The module owns pointer capture, the drag ghost, hit-testing, auto-scroll, and swallowing WebKit's synthetic click after a tap, and sends only `tap(source)` and `drop(source, target)` to Rust. Today's module decides drop validity by calling into app state synchronously; Rust can't answer synchronously across `eval`, so Dioxus renders that state onto the squares and rack as `data-*` attributes (occupied, draggable, mode, rack full, opens a dialog), and the module reads them. Classes the module adds go on an overlay or on `body`, never on nodes Dioxus owns, and board squares are keyed so a re-render during a drag (analysis updates arrive about 10 times a second) never replaces them. Moves can be entered three ways (D5): tap a rack tile and then a square, drag, or type.
- **Tiles in every alphabet** (D36). Lexica include Catalan (`L·L`, `NY`, `QU` as single tiles), Polish, German, Dutch, and French. Tiles render multi-character letters (a rule fits three characters such as `L·L` on a 24 px square), tiles sort in the letter distribution's own order (today's `tile-order.mjs` is a fixed A–Z string), and the bundled fonts cover Latin Extended-A and `·` (U+00B7). Tiles are entered with an on-screen tile picker everywhere, and typed on physical keyboards (D48).
- **Theme** (D39): dark by default, with a light theme and "follow the system" in settings. All colours are CSS custom properties, keyed off a `data-theme` attribute, with `color-scheme` set to match. Board, tile, and premium-square colours meet WCAG AA contrast in both themes. There is no flash of light content at startup:
  - **Web:** the crate-root `index.html` runs an inline theme script in `<head>` before the CSS, as `wasmentry/theme.js` does today, and sets a dark `background-color` and `theme-color`. The manifest's `theme_color` and `background_color` are dark, for Android's splash screen.
  - **Desktop:** the saved setting is read before the window is created, and the window is created with a dark background colour and window theme (tao's `with_background_color` and `with_theme`, through Dioxus's window builder). In "follow the system" mode the window theme is left unset.
- Use one stylesheet for all targets. Run all layout through CSS custom properties (theme, board size).
- **Responsive layout** (D4). Wide screens (desktop, tablets, phones in landscape) use the Quackle-style layout (D58): a menu bar and toolbar (New game, Generate choices, Simulate, Ask MAGPIE, Back, Forward); on the left a tabbed panel (Choices: the ranked plays with score, valuation, and win %, and the sim's progress with Pause and Stop; History; Settings); in the middle a typed move box with Commit above the board, and the rack with Set rack and Shuffle below it; on the right both scores with the player to move, the unseen tiles with counts, and notes; a status bar at the bottom. Narrow screens (phones in portrait) get one column: the board at full width, the rack under it, then the same Choices / History / Settings tabs. Media/container queries switch between them. Respect safe-area insets (`env(safe-area-inset-*)`). Controls have touch targets of at least 44 px. Board squares are smaller on phones (about 24 px for 15×15), so the board has a "Zoom board" toggle, as the current UI does (a scrollable 200 % board, with `touch-action: manipulation` against double-tap zoom), plus the browser's own page zoom (D27). The 44 px rule covers controls, not board squares.
- Under cross-origin isolation (§7.2) every resource must be same-origin or carry CORP/CORS headers, so fonts and icons are bundled, never loaded from a CDN.
- Test the CSS against the three desktop webviews and the browsers: Chromium, Firefox, desktop Safari, and Android Chrome on the test phone; iOS Safari only through Playwright's WebKit and desktop Safari (D49). WebKitGTK and iOS Safari are the most likely to differ.

### 6.2 State

- Dioxus signals/stores in `gui/src/state/`: `GameState` (a `GameRecord` plus cursor), `AnalysisState` (the current handle, latest snapshot), `Settings`, and `EngineStatus` (connecting, lexicon download progress, errors, engine restarts).
- The `Engine` is provided through context at the root. Components call typed methods and never see a backend.
- A spawned task drains `AnalysisHandle::events()` into signals, throttled to about 10 updates/s (lower on phones) so large sim tables don't flood rendering.
- **Hidden tabs** (D28): on the web, when the tab becomes hidden, the current `GameRecord` is autosaved. A setting decides whether analysis pauses; it defaults to pausing on the phone tier and not on desktop browsers. Phone browsers throttle or discard hidden tabs, and autosave is what makes a discarded tab harmless. Desktop Chrome with Energy Saver on can also freeze a CPU-heavy tab hidden for more than 5 minutes, so the web build handles the Page Lifecycle `freeze` and `resume` events: it autosaves on `freeze` and, on `resume`, says the browser paused the tab.
- **Screen lock on phones**: a phone's auto-lock hides the page after 30 seconds to a few minutes. While an analysis runs, the web build holds a Screen Wake Lock (`navigator.wakeLock`), feature-detected, with a rejected request handled, and takes it again on `visibilitychange`. (On iOS, it works in home-screen apps only from iOS 18.4.)
- **Hidden desktop windows**: Windows lowers the priority of a process whose window is minimized or covered, and macOS App Nap throttles hidden apps. While an analysis runs, the engine process opts out (Windows `SetProcessInformation` with `ProcessPowerThrottling`, macOS `beginActivityWithOptions`), so the desktop app keeps analysing at full speed when hidden. This lives in `magpie-client`'s engine side, not `gui/`.
- **Engine crashes** (D24): if the engine process or worker dies, `EngineStatus` shows "The engine stopped", `magpie-client` restarts it, and the game is intact. Diagnostics go to a local log, and the banner has a "Copy diagnostics" button (D50).

### 6.3 Platform services (`gui/src/platform/`)

This is the only place `cfg`s may appear in `gui/src`. It's a small, fixed surface:

| Service | Desktop | Web (desktop and phone) |
|---|---|---|
| Launch | Dioxus desktop config: window, menu bar, context menu, dark background and window theme | web launch |
| Open file (GCG, CGP) | `rfd` async dialog | a Dioxus `<input type=file>`, reading the files from its change event |
| Save / export file | `rfd` save dialog | Blob download, or `navigator.share` when `canShare` accepts the file |
| Settings and autosave | JSON under the GUI's root folder (D45) | `localStorage`, plus `navigator.storage.persist()` |
| Clipboard | `arboard` or webview clipboard | `navigator.clipboard` |
| Open external link | `open` / `webbrowser` | `window.open` |
| Visibility | n/a (§6.2) | `visibilitychange`, `pagehide`, `freeze`, `resume` |
| Keep screen awake during analysis | n/a | Screen Wake Lock API, feature-detected |
| Update check (D37) | GitHub releases API at startup; can be turned off | n/a (the site is always current) |

`rfd` isn't used on the web: its wasm backend draws its own unstyled dialog, and its save returns without a prompt. Chrome grants persistent storage silently, based on engagement or installation, and never prompts. Safari deletes a site's script-written storage after 7 days of Safari use without visiting it, but not for home-screen web apps; so installing to the home screen (D32) is the iOS persistence fix, autosave asks for persistent storage, and games can always be exported.

These are not engine concerns, so they stay in `gui/`. None of them change during the engine migration.

### 6.4 Entrypoint

`gui/src/main.rs` first calls `magpie_client::run_engine_if_requested()`, which never returns when the executable was started as the engine child process (D24), and then `platform::launch(App)`. Engine mode is detected from an exact command-line argument plus a handshake on stdin, before tao starts, so no other launch (such as a future deep link) can trigger it. The Dioxus `desktop`/`web` features are chosen in `gui/Cargo.toml` and by `dx serve --platform …`. `EngineConfig` defaults come from `magpie-client`, which knows its own backend and, on the web, the device's tier.

## 7. Backends (in `api/`)

### 7.1 Native: a child process running the C engine (today)

- **Process model** (D24). The desktop executable starts a copy of itself with an engine argument. The engine process holds both contexts (analysis handle and game context), so engine aborts and GCG or share-link parsing are isolated from the GUI. The engine aborts on fatal errors (`log_fatal`, `malloc_or_die`, failed stream writes), including running out of memory, which is predictable rather than a bug: the transposition table is sized as a fraction of RAM and allocated with `malloc_or_die`.
- **The pipe.** Rust's `std::process` can redirect only stdin, stdout, and stderr, so the protocol runs over the child's stdin and stdout. In engine mode, before the engine starts, the child points the engine's output stream at stderr (`io_set_stream_out`; all engine output goes through `io_util`'s stream) and turns off Windows error dialogs (`cterm_disable_error_dialogs`), so an abort doesn't raise a dialog or Windows Error Reporting. Both are exposed through `cmd_api` (§9 item 7). The parent captures stderr for diagnostics (D50), restarts the engine if it dies, and reloads data after a restart.
- **Stacks.** PEG, the endgame, and BAI recurse deeply. The engine process's main thread gets 8 MB on Linux and macOS from the OS (Windows sets it with a linker flag), but the `cmd_api` async thread is created with the default stack (512 KB on macOS), and Rust threads default to 2 MB. So engine work runs only on threads with an 8 MB stack (§9 item 7; native only, since wasm's pthread stacks are sized by `Makefile-wasm`).
- **The library.** `libmagpie_core.a` today is built with whatever `BUILD` is set (dev by default: `-O0` with sanitizers), every optimized flavor uses `-flto`, and the `lib` and PGO flavors use `-march=native`, which can't be distributed. §9 adds a **portable, non-LTO core flavor** without PGO (D23): `-O3` at the CLI releases' instruction-set level (`PORTABLE_MARCH=nehalem` / `armv8-a`), one library per architecture, written into the per-flavor object folder rather than the repo root (where builds for two architectures would overwrite each other). On macOS, two `dx` builds are joined with `lipo` into one universal app, as `release-macos.yml` does for the CLI, and the app is ad-hoc signed again after joining (D31). The CLI is built with `-flto` and this library isn't; Phase 0 measures the cost, with `-Clinker-plugin-lto` (matching LLVM versions) as the fallback.
- **`build.rs`** builds that flavor through the Makefile for the Cargo target and links the same system libraries the Makefile does (`-lm`, `-pthread`, `-ldl` on Linux; `-lwinhttp` and `_WIN32_WINNT=0x0A00` on Windows), using `llvm-ar` for cross builds.
- Use bindgen over `src/impl/cmd_api.h`, plus a safe wrapper (`MagpieHandle`: `Drop` → `magpie_destroy`, strings freed with `magpie_free_string`). The engine-mode loop passes protocol messages between stdin/stdout and the C dispatcher.
- **Data paths** (D21, D45). Data that ships inside the installed app is read-only (a signed macOS `.app` breaks if its contents change, and a Linux package's files are root-owned; the Windows per-user install folder is writable, but the same layout is used everywhere), so the engine gets two data paths, `<user data dir>` then `<installed data dir>` (MAGPIE already takes a list: `;` on Windows, `:` elsewhere). Downloads, WMPs, the RIT, and the opening book go to the user data dir: the engine writes to the first path, but fails if the subfolder (such as `lexica/`) is missing (`data_filepaths.c:191-232`). Changing that would change the CLI (D40), so the dispatcher's save, build, and download paths create their folders first. Reads take the first match (`data_filepaths.c:141-153`), so a file in the user data dir shadows the installer's copy: downloads are recorded in the GUI's manifest with the data revision they came from, and replaced when an upgrade pins a newer one. Built WMPs need the same: a WMP file carries no record of the KWG it was built from (`kwg_hash` is runtime-only and 0 when serialized, `wmp.h:149-151`), so an upgrade that changes a KWG would leave a stale WMP that still loads. The manifest records each built WMP's source KWG SHA-256, as the web's IndexedDB cache does (`wmp-cache.mjs:73`), and the app rebuilds on a mismatch. (The RIT already checks its provenance, `players_data.c:642`.) The user data dir is the GUI's own, not shared with the CLI (D45).
- **What ships** (D21). The installer includes CSW24 and NWL23 (KWG, KLV, and the per-lexicon tables), so the app works offline on first run, plus real copies of the XS share-link files (`xs/english-v1`: frozen CSW24 and NWL23 KWG/KLV and the codebooks), which aren't in the MAGPIE-DATA tarball and are symlinks in the MAGPIE-DATA repo. Other lexica are downloaded file by file from a pinned MAGPIE-DATA commit (D45). The existing `data fetch` downloads one versioned tarball of everything: 341 MB in nine chunks, 457 MB unpacked, of which 187 MB is `.rvt` files that only `-poolshift exact` uses. The engine's own description (`data_fetch.c:40-41`, the CLI prompt at `exec.c:554`) still says 195 MB and 270 MB, and its 600 MB free-space check is below the roughly 800 MB a fetch needs; §9 item 6 corrects both.
- **WMPs** aren't downloaded; they are built locally on a lexicon's first use. The CLI does that with `build_missing_wordmaps`, inside lexicon loading, with no progress and no stop. The GUI keeps `build_missing_wordmaps` off; the dispatcher builds with `make_wmp_from_kwg_with_progress` from a KWG it loads itself, with progress and cancel, and saves it to disk, where `-wmp auto` picks it up (§5.3, §9 item 6). OSPS49 (Polish, 32 letters plus the blank) can't have a WMP (`config_wordmap_unsupported_reason`), so `LexiconInfo.has_wordmap` is false for it and the dispatcher's build checks compatibility first (`bit_rack_is_compatible_with_ld`). `ensure_lexicon` wraps the download and the build.
- **RIT** (~1.9 GB, built locally, never downloaded): a desktop setting, off by default (D13). `magpie_create_with_options`'s single `use_wmp` flag switches the WMP, the RIT and two other tables together, and `magpie_create` loads an RIT already on disk whenever memory allows. So the dispatcher sets `-rit` per context (§5.1), off unless the setting is on.
- **Opening book** (D20): a desktop-only opt-in download (about 1.3 GB, CSW24 only), into the user data dir. On the game's first move, the analysis result comes from the book, marked as such.
- **Windows**: Rust's `x86_64-pc-windows-gnullvm` and `aarch64-pc-windows-gnullvm` targets (Tier 2 with host tools), paired with the pinned llvm-mingw (UCRT) that the Makefile and CI already use (D9). On gnu targets the WebView2 bindings can't link the static loader, so `WebView2Loader.dll` ships next to the exe. Don't mix a MinGW static library with an MSVC Rust target.

### 7.2 Web: Web Worker (today)

- **The bundle.** `api/web-worker/` builds the worker bundle into `api/magpie-client/dist/web/`, with a stable entry `magpie-worker.js` and whatever else it needs (today `magpie_wasm.mjs` and `.wasm` from Emscripten). It uses a new `Makefile-wasm` target derived from the current `magpie_wasm` target, linking the existing exports plus the new JSON dispatcher entry point (§9 item 2). The worker JS is a thin relay between `postMessage` and the dispatcher, plus what the browser side needs, ported from `wasmentry/`: file fetching and precache (`wasm-worker.js`), WMP caching in IndexedDB (`wmp-cache.mjs`) and prebuilt WMP downloads (`wmp-assets.mjs`), the memory probe (`memory.c`), and warming the pthread pool (`warm-threads.js`, called at `wasm-worker.js:131-133`), to the budget's maximum thread count. PEG's thread count is cut to fit memory (`pegThreadsForMemory`, `wasm-worker.js:136-145`); today the worker does that by rewriting the command string, so it moves into the dispatcher, which builds the commands. The existing WMP exports (`wasm_prepare_wmp`, `wasm_finish_wmp`, `wasm_wmp_data`) act on `api.c`'s static `wasm_magpie`, not on the dispatcher's handle, so the GUI's worker uses the dispatcher's WMP operations instead (§9 item 6). It stays the Emscripten C build until Rust wasm threads work on stable Rust (D14).
- **How the GUI gets the bundle.** `magpie-client` declares `asset!("/dist/web")` itself, so `gui/` never names it and rule 1 holds. Dioxus's `asset!` only accepts paths inside the calling crate and needs the files at compile time, which is why the bundle is built into `magpie-client`. The `asset!` sits behind the wasm32 `cfg` inside `magpie-client` (allowed: rule 2 covers `gui/src` only), so desktop and mock builds don't need it. A `wasm-bindgen-test` build isn't bundled by `dx`, so nothing would serve that asset path; `EngineConfig` has a test-only override for the bundle URL. The folder is served without hashing its file names, because Emscripten finds its `.wasm` and thread scripts by fixed relative names. Phase 0 checks this works with `dx` 0.7.
- `magpie-client`'s web backend spawns the worker through `web-sys`, does the version handshake, restarts it if it dies, and exposes the same `Engine` API.
- **Lexicon data** (D22, D36). Every lexicon in the latest MAGPIE-DATA tarball is packaged into the web deploy with what it needs (KWG, KLV2, letter distribution, win% table, PAT weights, inference temperature and pre-endgame tables where they exist, layout file, and the XS codebooks) and fetched from the same site when first used, the way `wasmentry/` fetches its three (`engine-client.mjs:110-124`). `wasmentry/` packages only CSW24, NWL23 and FRA24 (`package_preview.py:30-31`), so D36 takes the public site from 3 lists to 20, distributed as today's lists are (D44). The HTTP cache keeps them. The packaging leaves out the `.rvt` files. FRA24, which `wasmentry/` gets from liwords, isn't in the tarball; the GUI offers FRA20 only (D52).
- **WMP on the web** keeps the current behaviour (D3): off by default, built on the device from the KWG when the user turns it on, cached in IndexedDB, released for late-game searches on phones, and turned off after a build that crashed the tab. The option is hidden for OSPS49. The worker can also download prebuilt, checksummed WMPs, which the current UI doesn't offer.
- **Budgets** (D6, D29). `device-budget.mjs` treats a phone that reports ≤4 GB, or reports no memory at all, as constrained: 2 threads and a 16 MiB TT; other phones get up to 4 threads and 32 MiB. iOS Safari never reports memory (`navigator.deviceMemory` doesn't exist there), so every iPhone and iPad is constrained. Chrome on Android reports 2, 4, or 8 GB; the test phone, a Galaxy S21 (D30), reports 8 GB and has 8 cores, so it gets the unconstrained phone tier with 4 threads. Desktop browsers default to 4 threads, up to 32. The TT setting offers only 16 or 32 MiB, and wasm memory starts at 256 MB and is capped at 1 GB. Users can raise the limits only up to these caps.
- **Memory on phones.** Sims infer by default (D34), lexica range up to OSPS49 (15.3 MB KWG and 10.6 MB KLV2), and the Dioxus page adds its own wasm instance to the tab. Phase 0 measures peak memory on the S21 with CSW24 and with OSPS49, with inference on, the game context loaded, and after switching lexicon. PEG already probes memory before choosing its thread count (`wasm_peg_memory_fits`); once measured, the budget probes the same way (D29).
- **Cross-origin isolation is required**: Emscripten pthreads need `SharedArrayBuffer`, which needs COOP/COEP headers.
  - **Development:** `dx serve --cross-origin-policy` sets them for the files it serves.
  - **Production:** CloudFront sets COOP, COEP, and CORP on every file (D43).
  - **Other hosts:** the bundle carries `_headers` for hosts that read that format. Hosts that read neither use the service-worker shim ported from `wasmentry/isolation.mjs` and `isolation-worker.js`, which costs one reload on first visit (D32).
- **Custom `index.html`, service worker, and manifest** (D32). `dx` 0.7 generates no manifest or service worker; it uses a crate-root `index.html` when one exists and loads the app's wasm with an `async` script at the end of `<body>`. So `gui/index.html` holds, in `<head>`: the inline theme script, `<link rel="manifest">`, and the isolation bootstrap, which must run before the app's wasm loads, or a first visit would download and start the Dioxus app twice. The isolation worker and the manifest live in `gui/public/`, served unhashed at the site root: a service worker's scope can't be wider than its own folder without a `Service-Worker-Allowed` header, which header-less hosts (the only ones that need the shim) can't send. The manifest has a fixed `id`, a root `start_url` and `scope`, and dark colours. A scope has one service worker, so the isolation fallback and any later offline caching are the same worker. The shim only passes fetches through, so an installed app opened offline shows the browser's error page until offline caching is added (later). Phase 0 checks cross-origin isolation in a browser tab and in the home-screen app, on Android Chrome (iOS is best effort, D49), and that `dx` 0.7 serves `public/` unhashed.
- **Deployment** (D17, D43). The web build is deployed to its own site at a stable root path (needed for the manifest and service-worker scopes). `wasmentry/`'s site, its uploader, and its release format are unchanged.

### 7.3 Mock

`magpie-client` with feature `mock` returns canned games, moves, and streaming sim snapshots with no engine at all. It's used for fast UI iteration (Dioxus hot-patching without waiting on C builds), for UI tests, and for designing views before engine support exists.

## 8. The engine migration (why `gui/` won't change)

| Piece | Today (C) | After the Rust port | `gui/` changes |
|---|---|---|---|
| `magpie-types` | data types + protocol | unchanged (or extended in a compatible way) | none |
| `magpie-client` public API | as specified | unchanged | none |
| protocol dispatcher | C, behind `cmd_api` | Rust, in a `magpie-engine` crate | none |
| native backend | engine child process relaying to the C dispatcher via `magpie-sys` | the same child process relaying to the Rust dispatcher | none |
| `magpie-sys` | bindgen + Makefile build | deleted | none |
| web worker | Emscripten C + JS relay | stays C until Rust wasm threads are stable, then a Rust wasm worker (D14) | none |
| engine protocol | JSON, versioned | same | none |

The incremental port (C modules replaced by Rust behind FFI) happens entirely below the protocol. Both the C-backed and Rust-backed engines can coexist behind a Cargo feature on `magpie-client` during the transition.

**Contract tests** (`api/contract-tests/`) enforce this. One suite of typed-API tests runs against every backend: native C, web worker, and later native Rust. It covers golden moves for fixed games and positions, seeded sims, endgame results, GCG round-trips, every lexicon loading and generating moves and recording a turn with a rack, and pausing and resuming a sim, endgame, PEG, and inference. If all of them pass, the GUI can't tell which engine it's running.

Sims are only reproducible with every setting pinned. BAI results repeat across thread counts only when the sim ends by its fold rule, not by clock or stop. The census rollout finds the same moves but runs faster, so it changes how far a timed sim gets (D41). And wasm has no fused multiply-add and a different libm. So sim tests pin the seed, `-threshold none`, a fixed iteration count, `-scensus false`, `-sinfer false` (inference is tested separately), and the table flags. Native results also differ by CPU architecture (armv8-a has fused multiply-add and nehalem doesn't, and `Makefile` says builds are only comparable within one architecture), so exact golden results are kept per backend *and* architecture; and across them the tests compare rankings, and values within a tolerance.

## 9. Changes outside `gui/`

Expected changes outside `gui/`, all of them API plumbing. Every one is **additive** (D40): new functions, options, and output modes sit beside the existing ones, which keep their names, arguments, and output, so `wasmentry/` keeps building from the current engine and passing its tests. Each item names the phase that needs it.

1. **New `api/` directory** (section 4). *Phase 0–1.*
2. **The JSON protocol in C** (D8). *Phase 0 (generate), growing through Phase 3.* A new `cmd_api` entry point takes a JSON request and emits JSON events, dispatching to the analysis handle or the game context. It needs:
   - opt-in JSON output for the commands the GUI uses, and JSON *status* while they run. The existing text output stays the default, unchanged. Today sim status is machine-readable text, endgame status is display text, `-pegjson` output is a `peginfo <json>` line followed by a table, and `magpie_get_peg_outcomes` answers one move per call.
   - a status function for `infer`, which has only the generic one (running or finished), so it reports progress and partial results.
   - cJSON is already vendored (`src/compat/cjson.h`, wrapper `src/util/json.h`).
   - A heap probe for cutting PEG's thread count to fit memory (§7.2). Today's probe, `wasm_peg_memory_fits`, is in `wasmentry/memory.c:39` under `#ifdef __EMSCRIPTEN__`, and the dispatcher lives in `src/`, where platform code must stay in `src/compat` (`check_portability.py`). So the probe goes into `src/compat`, always fitting on native builds.
3. **A per-engine game context.** *Phase 0 (static generate), Phase 2 (the rest), Phase 3 (running alongside an analysis).* `browser_game.c` is exported only in the wasm build, and it isn't ready to be exposed as is: it keeps one process-global `Config`, loads data from `./data`, accepts only CSW24, NWL23, and FRA24, limits games to 1 MB and 1000 events, and accepts racks only of `A`–`Z` and `?` up to `RACK_SIZE` *bytes* (`valid_rack`), which rejects German, Polish, and Catalan letters and the bracketed multi-character tiles. Add a new per-engine game-context API beside it, created with data paths, that accepts every lexicon in the data (D36), validates racks through the letter distribution, turns on the inference and pre-endgame tables (item 6), and adds a check-only move evaluation (`evaluate_move`) and static move generation (`generate`, D35). It shares `browser_game.c`'s implementation and JSON, which already includes the position after each event. Importing a GCG needs a header read first: the lexicon comes from the GCG's `#lexicon` line (`gcg.c:682-683`; the lexicon argument is used only when it is missing, `gcg.c:469-479`), and `config_load_game_history` loads it (`config.c:11322-11332`), so `magpie-client` can't run `ensure_lexicon` (§5.3) without knowing it, and `wasmentry/` reads it with a JS regex today (`gcg-loader-worker.js:50-51`). So the dispatcher adds a request that parses only the header (`parse_gcg_settings`, `gcg.c:1029-1046`, which stops at the first event and loads no data) and returns the lexicon, letter distribution, and players. It takes the same fallback lexicon `import_gcg` does, since many GCGs have no `#lexicon` line and `parse_gcg_settings` errors without one (`gcg.c:469-476`; `wasmentry/` falls back to its current lexicon, `gcg-loader-worker.js:49-50`); and when deriving the letter distribution fails for a lexicon it doesn't know (`letter_distribution.h:724-753`), it still returns the name the GCG gave (`gcg.c:682-683`); `magpie-client` checks the lexicon against `lexica()`, runs `ensure_lexicon`, or returns a typed `UnsupportedLexicon { name, suggestion }` error (FRA24 suggests FRA20, D52). `import_gcg` takes an optional lexicon override that replaces the `#lexicon` line, which is how "open it as FRA20" works. A failed import may already have freed the context's loaded lexicon (`config.c:11376-11379`), so after any failure `magpie-client` treats that context's lexicon as unknown. The existing `browser_game_action` and `browser_game_import_gcg` exports keep their behaviour for `wasmentry/`, as wrappers over the new context.

   **Running it alongside an analysis isn't safe today.** Every game operation runs engine commands through `config_run_str_api_command`, which sets and clears the movegen limit. That limit lives in process-wide statics (`movegen_limit`, `movegen_limit_thread_control`, and the shared counters in `move_gen.c`), documented as "set and cleared with no thread generating moves". A game edit during a sim would race with it and could clear the sim's limit. Fix: move the limit into the command's `ThreadControl` or `Config`, or skip the globals when the limit is 0 (sufficient only if neither context ever sets `-movegenlimit`, which then becomes a requirement); audit the engine's other file-scope statics; and add a contract test, run under `BUILD=thread`, that applies edits and imports in a loop during a sim. Until then, game operations wait for the analysis to finish or be stopped.
4. **Loading a game at a turn on the analysis handle.** *Phase 3.* A `cmd_api` entry point that loads GCG text and goes to event N, so sims keep the game history that inference needs. Today `load` reads only a file, URL, or ID; `browser_game.c` already does the steps (parse the GCG, `goto end`, `goto N`). The entry point mustn't set a GCG filename, because `autosave_gcg` defaults to on.
5. **Pause in place for sims and inference** (D15, D25). *Phase 3.* Today `magpie_set_search_paused` accepts only `peg` and `endgame`, and only their workers call `thread_control_search_checkpoint`. The sim commands are `simulate`, `rsimulate`, `snoprune`, `gsimulate`, and `rgsimulate`; there is no `sim`.
   - The sim's work loop is `bai_worker_round_loop` (`src/impl/bai.h`). A checkpoint must go where the worker doesn't hold the BAI sync mutex, because workers also sleep on `work_available` and the avoid-prune `checkpoint_wait`.
   - Checkpoints also go in the unpruned-to-winner phase and the inference workers (which makes `infer` pausable too). The LAMC search and census table builds finish first, and the GUI shows "pausing…" until they end.
   - Reset the sim results before inference starts, so a stop between `infer()` and the sim (`simmer.c:285-300`) shows empty results rather than the previous sim's. This is a bug fix: CLI output changes only in that race, and `wasmentry/`'s sims never infer. The `resume_results` path (`simmer.c:383`) is exempt, or the CLI's sim resume breaks.
   - The dispatcher emits `Paused` once no worker is still running, and `Resumed` after. Counting workers at the checkpoint isn't enough, because many wait elsewhere and would never be counted: PEG pool workers wait for work (`peg_pool.c:179`), PEG cache waiters (`peg.c:2795`), and BAI workers on `work_available` (`bai.h:1845`) and in `checkpoint_wait` (`bai.h:1950`). So `thread_control` counts live workers and marks one parked whenever it blocks, wherever it waits, and the sim, inference, PEG and endgame workers all report it. Until then the GUI shows "pausing…" and treats the request as accepted.
   - `magpie_set_search_paused` accepts the five sim command names and `infer`. This only widens what it accepts; PEG and endgame behave as before, and `wasmentry/` only pauses those two.
   - A sim's time limit is a wall-clock deadline that a pause doesn't extend, as for PEG and endgame. Inference runs before the sim's clock starts (`bai()` starts it), so `-tlim` doesn't bound inference today (`simmer.c:285-300`). A new opt-in sim option makes the time limit include inference; `-tlim` alone keeps its meaning (D42). When inference uses up the limit, the sim's remaining time is floored, as after LAMC exploration (D47).
6. **Data and tables.** *Phase 2 (data, tables, WMP, `fileproxy` size and release), Phase 4 (RIT, book).*
   - Expose `data_fetch` (or D45's per-file download) through `cmd_api` with progress reporting and cancellation; correct `data_fetch`'s size description and raise its free-space check to what a fetch needs.
   - Dispatcher WMP operations: on desktop, a build from a KWG the dispatcher loads itself (`make_wmp_from_kwg_with_progress`), on its own thread, with progress and cancel; on the web, `cmd_api_build_wmp` on the idle handle (§5.3); save to the user data dir (native); export the bytes (for IndexedDB) and install from bytes (prebuilt downloads) (web); and the compatibility check `cmd_api_build_wmp` lacks (`bit_rack_is_compatible_with_ld`).
   - Tables need no new create options: the dispatcher sets each `auto_tables` effect with existing settings (§5.1): the WMP, the RIT and mapping it (`-ritmmap`), the census rollout (`-scensus`, per D41), and the inftemp and pegadjust tables.
   - An RIT build entry (the `klvwmp2rit` conversion) with progress, cancel, a free-space check, and output to the user data dir. The RIT is built on first use only with `build_missing_wordmaps` (`config.c:10249`, `:10807`), which the GUI keeps off.
   - The opening-book download, with gunzip and SHA-256 checks; today it exists only in `download_data.sh:87-91`. In C (`chttp`) or in `magpie-client`'s Rust.
   - A `fileproxy` helper that returns a cached file's size, used by `config_table_file_bytes` when `stat` fails, so `auto` tables and PAT load on the web (§5.1). Internal; `wasmentry/` output unchanged.
   - A per-file release in `fileproxy`, safe when no stream of that file is open, used only for KWG and KLV2 files, so the web worker can drop a lexicon's cached bytes (§5.3).
7. **Engine process support** (D24). *Phase 0.* `cmd_api` functions to point the engine's output stream at a given stream (wrapping `io_set_stream_out`) and to turn off Windows error dialogs (wrapping `cterm_disable_error_dialogs`), and an 8 MB stack for the `cmd_api` async thread on native builds.
8. **Build targets.** *Phase 0.* The portable, non-LTO core flavor of `libmagpie_core.a`, written into the per-flavor object folder (§7.1), and a `Makefile-wasm` target for the GUI worker bundle that adds the dispatcher to the existing exports.
9. **Share links** (D18). *Phase 4.* XS encode/decode in `cmd_api` (beside `wasm_xs_convert`, which stays), and the `xs/english-v1` files in the desktop installer as real copies. Share links work only for English lexica today.
10. **CI and release** (D12, D31). *Phases 0–5.* `api/` contract tests and GUI builds in their own workflow; a GUI release workflow on the CLI's release tags; a manually dispatched web deploy workflow with its own tags (D43). `scripts/release.py` changes so these can't block a CLI release: today `wait_for_workflows` waits on every run of the commit and stops at a failure (`release.py:424-430`, `:457-497`, `:696-697`), and the waits on main before tagging see every run on the main commit (`:550-562`), including the GUI's CI and a web deploy dispatched from main. So `wait_for_workflows` prints every run, then keeps only runs whose `workflowName` is in `required` (`release.py:457`, `:484`) before computing what is unfinished or failed; `failed_runs` stays as it is, since `offer_rerun` passes it job objects, which have no `workflowName` (`:442`). The pre-release check on main (`:671-676`) gets the same `CI_WORKFLOWS` filter. `publish()` still checks only the CLI's `release_files()` (`:145-157`, `:594-607`), so after publishing, the script prints the GUI release workflow's state and URL and says it will upload into the published release. (A release-script change, not an engine change.)

`wasmentry/` stays deployed indefinitely (D17) and keeps building from the current engine. `test-wasm.yml` still rebuilds it from `src/` and runs its Playwright suites on every PR, which is how a non-additive change gets caught. Because the GUI's changes are additive (D40), they don't require edits to `wasm-worker.js`, `wasmentry/api.c`, or `Makefile-wasm`'s existing exports. Internal fixes that don't change behaviour, such as moving the movegen limit out of global state (item 3), are allowed.

## 10. Phases

v1 is Phases 0–5. The test phone is a Samsung Galaxy S21 in Chrome (D30); record which chip it has (Exynos 2100 or Snapdragon 888), since they throttle differently. Each phase lists the §9 items it needs.

**Phase 0: Spikes (de-risk; throwaway code is fine).** §9 items 1, 2 (generate only), 3 (static generate only), 7, 8.
- Dioxus app showing a static board, in dark mode with no light flash, run with `dx serve` for web and desktop on all three OSes, and opened in Chrome on the Galaxy S21.
- Native: the executable starts itself as the engine child process and, through the dispatcher, runs `generate` in the game context and on the analysis handle; the analysis handle's `generate` is within 5% of the released CLI's speed on the same machine with the same WMP setting (if not, try `-Clinker-plugin-lto`).
- Web: a worker from the Emscripten build, loaded through `magpie-client`'s `asset!`, runs `generate` under COOP/COEP with `dx serve --cross-origin-policy` and with a static host, on desktop browsers and on the S21, in a tab and as a home-screen app, with the isolation bootstrap in `index.html` and the worker and manifest served from `public/`.
- Measure and confirm (the measurements may drive the engine through the bundle's existing exports or `run_raw`, since items 2–4 aren't done yet):
  - peak memory on the S21 of the Dioxus page plus the engine worker during a sim with inference, at the default budget, with CSW24 and with OSPS49, with the game context loaded and after switching lexicon (D29, D34);
  - inference time on the S21 after a one-tile exchange (D47);
  - that the Dioxus desktop dependencies build on `gnullvm`, and that the app runs on x64 and arm64 Windows with `WebView2Loader.dll` (D9);
  - that the ported `tile-drag.mjs` works through `document::eval` in all three desktop webviews.
- Exit: all spikes are green, and the results are recorded in this doc.

**Phase 1: Contract + mock.**
- `magpie-types`, the `magpie-client` API surface, the mock backend, and the protocol definition.
- GUI skeleton against the mock: the Quackle-style wide layout (D58) and the narrow layout, dark and light themes, board, rack, move list, tap/drag/typed move entry (D48), multi-character tiles, and the tile picker.
- Exit:
  - the GUI runs on web and desktop against the mock; the `cfg` lint passes;
  - the ported tile-drag tests pass, including a drag while snapshots stream at 10 per second;
  - every control on the narrow layout has a 44 px touch target; both themes meet WCAG AA contrast; axe-core reports no violations on each view.

**Phase 2: Games and generation (real engines).** §9 items 2, 3, 6 (data, tables, WMP, `fileproxy` size and release).
- Native and web backends: `connect`, `lexica`, `ensure_lexicon`, the game context (`apply`, `import_gcg`, `export_gcg`, `evaluate_move`, `generate`), and engine restart after a crash.
- GUI: load or paste a CGP or GCG, edit the board and rack, enter a move, navigate history, see generated moves, choose any lexicon (D53), first-run data setup, the Lexicons view with disk use.
- Exit: the game, generation, lexicon, and GCG parts of the contract tests pass on native C and web, for every lexicon. A tournament GCG round-trips on every platform, including import and export from the S21. Killing the engine process or worker shows "The engine stopped" and recovers with the game intact.

**Phase 3: Analysis.** §9 items 2 (status), 3 (concurrency fix), 4, 5.
- `analyze` with Sim and Endgame first, then PEG and inference, on every platform. Streaming snapshots, stop, pause, continue.
- GUI: analysis panel with live-updating ranked table and progress (including an "inferring" phase), with a compact table on phones.
- Hidden-tab setting (D28), Page Lifecycle handling, wake lock, and autosave on the web; the power-throttling opt-out on desktop.
- Exit:
  - While a sim runs at the default budget, a tap on the board shows its result within 100 ms on the S21 and on desktop.
  - Stop works for every analysis; pause works for sims, endgames, PEG, and inference.
  - Game edits during an analysis follow §5.3, and the `BUILD=thread` concurrency test passes.
  - On the S21, a 10-minute sim with inference runs in the browser, with the screen kept awake, without the tab being killed; sim throughput at minute 10 is logged against minute 1.

**Phase 4: Review, play, and the rest of D18.** §9 items 6 (RIT, book), 9.
- Untimed play against Magpie (D16): deal, live moves, challenges under the seven challenge rules, and the computer's move within the current UI's untimed budget (a seconds-per-move cap and a 10-second ceiling for sims, from `computer-time.mjs`), without inference (D47).
- Game review: Analyze game, auto-analyze turns, hide spoilers, played-move rank and loss. Saved analysis across reloads (IndexedDB on the web, `analysis/` under the GUI's root folder on desktop, D45).
- Share links, the opening book (D20) and RIT setting (D13) on desktop, and the remaining v1 features in D18.
- Exit: every v1 feature in D18 works on desktop and web, with its `wasmentry/tests` suite ported or replaced; a keyboard-only script completes each D18 flow; axe-core reports no violations.

**Phase 5: Packaging + release.** §9 item 10.
- Minimum versions: as the CLI states (Windows 10 1903+, macOS 11+), plus WebKitGTK 4.1 at version 2.40 or later on Linux, and browsers with cross-origin isolation (iOS best effort, D49).
- Desktop packages (D31): macOS universal, ad-hoc signed and not notarized; Windows with Inno Setup, as the CLI installer, with the WebView2 bootstrapper and `WebView2Loader.dll`, unsigned at first; Linux packages per D56, WebKitGTK 4.1 (2.40 or later) minimum, with `WEBKIT_DISABLE_DMABUF_RENDERER=1` set to avoid blank windows on NVIDIA under X11 (Dioxus already disables DMA-BUF on Wayland). Names and identifiers per D46, D54 and D56; data location and uninstall per D45.
- The update check (D37), which looks for a newer release that has the GUI's installer for this platform, not just a newer tag.
- Web: deployed to the new site (D43).
- Exit:
  - the release smoke test passes on the three desktop webviews and on the S21;
  - on macOS, Open Anyway appears in System Settings for a quarantined download, and the app then opens;
  - a fresh install works offline with CSW24 and NWL23;
  - uninstall behaves as D45 says;
  - the update check finds the release;
  - the web build serves with COOP/COEP on the new site and installs to the home screen.

Later: clocks, timed thinking, and Watch (D16); offline caching (D32); the Dioxus 0.8 upgrade (D10); and the Rust engine landing behind `magpie-client`.

## 11. Testing and CI

The GUI and `api/` jobs run in their own workflow, so engine-only PRs aren't slowed down (D12).

- **Per PR:**
  - `api/contract-tests` against the native C backend on Linux and macOS, and on Windows by cross-compiling on Linux with llvm-mingw and running on a Windows runner, as the CLI tests do;
  - the web backend's contract tests through `wasm-bindgen-test` in Chromium and Firefox (it drives only chromedriver, geckodriver, and safaridriver, so not Playwright's WebKit), with origin isolation on and the Emscripten bundle served from the test folder;
  - `gui/` component tests against the mock backend;
  - Playwright tests of the built web app in Chromium and WebKit, at desktop size, with a custom Galaxy S21 profile (360×800 at 3× density; Playwright has no S21 profile) and an iPhone profile. An init script sets `navigator.deviceMemory` and `hardwareConcurrency`, so both budget tiers are tested (emulation otherwise reports the host's). Playwright's touchscreen only taps and emulates no virtual keyboard, so drag tests dispatch `PointerEvent`s with `pointerType: "touch"`, as `wasmentry/tests/tile-drag.test.js` does, and typed-entry tests dispatch `beforeinput`/`input` events;
  - axe-core accessibility checks on each view.
- **Nightly:** the web contract tests in Safari on a macOS runner (`safaridriver --enable`).
- **Per release, manual:** smoke tests on the three desktop webviews and in Chrome on the Galaxy S21; iOS is best effort, with no real-device test (D49).
- A CI lint that fails if `gui/` depends on `magpie-sys`, or if the regex `\bcfg(_attr)?!?\s*\(` matches anywhere in `gui/src` outside `platform/`.
- Perf check: native `generate`/sim throughput through `magpie-client` is within 5% of the released CLI with the same WMP setting (D23).

## 12. Decisions

Decided 2026-12-06. Where a decision was your answer, its "Why" says so; the rest follow recommendations. "Fallback" names what to do if Phase 0 or later work rules out the decision.

| # | Decision | Fallback |
|---|---|---|
| D1 | Phones are supported only through the web build. No native iOS or Android apps. | — |
| D2 | *Replaced by D21, D22, and D45.* | — |
| D3 | WMP: desktop builds it on a lexicon's first use and uses it by default. The web keeps its current behaviour: off by default, built on the device when the user turns it on, released for late-game searches on phones. No WMP for OSPS49, which can't have one. Revised 2026-12-17: a game started, opened or shown in a lexicon without one (deleted too) builds it, with a note, under Build word maps automatically, on by default but on phones and tablets; browsers off phones and tablets use word maps by default; a download builds none. | — |
| D4 | Phones in portrait get one column: board at full width, rack, then tabs (Choices / History / Settings, as D58). Wide screens use the Quackle-style layout (D58). | — |
| D5 | Touch input: tap a tile and then a square, as well as drag and typed entry. Drag runs in the ported `tile-drag.mjs` (§6.1). | — |
| D6 | Phone budgets start from `device-budget.mjs` (§7.2). The screen is kept awake during an analysis. The game autosaves when the tab is hidden. Users can raise the limits up to the web's caps. | — |
| D7 | One analysis handle per engine, plus the game context (§5.3). If a second analysis handle is ever added, the handles share read-only lexicon data in C. | — |
| D8 | The engine protocol is JSON, implemented once in a C dispatcher behind `cmd_api`, with opt-in JSON output and status for the commands it uses. | — |
| D9 | Windows uses Rust's `gnullvm` targets with the pinned llvm-mingw, shipping `WebView2Loader.dll`. | `clang-cl` + Rust `-msvc` targets, if a GUI dependency fails on `gnullvm` |
| D10 | Pin Dioxus to an exact 0.7 release (`=0.7.10` today) and install `dx` at the matching exact version in CI. Upgrade to 0.8 after v1, unless 0.8 is stable before Phase 1 starts. | — |
| D11 | *Replaced by D32 and D43.* | — |
| D12 | CI per PR: desktop contract tests, web contract tests in Chromium and Firefox, Playwright on Chromium and WebKit (including phone profiles), axe-core, and GUI component tests, in their own workflow. Safari nightly. The S21 and desktop webviews are tested manually per release. | — |
| D13 | RIT: a desktop-only setting, off by default, set per context with the existing `-rit` and `-ritmmap` settings. Never on the web. `OPENING_BOOK.md` says the RIT may be removed from MAGPIE; if it is, the setting goes too. Superseded (December 2026): MAGPIE removed the RIT, and the setting went with it. | — |
| D14 | After the Rust port, the web keeps the Emscripten C worker until Rust wasm threads work on stable Rust. | — |
| D15 | Pausing a sim is a v1 feature. | — |
| D16 | Untimed play against Magpie is in v1 (Phase 4), with challenge rules; the computer thinks within the current UI's untimed budget. Clocks, timed thinking, and Watch come later. | — |
| D17 | The GUI is a new product on its own site. `wasmentry/` is not retired at the launch: it stays deployed and maintained at magpie.birdtest.org, to be deprecated later (D55). | — |
| D18 | v1 features: game review (Analyze game, auto-analyze, hide spoilers, played-move rank and loss); saved analysis; Continue sim, Continue selected, Add to sim; PEG review details and resume; XS share links (open and create; English lexica); GCG loading diagnostics; undo game change, tile ownership, undo edit; recent positions and examples, unseen-tile pool, premium labels; endgame principal-variation preview; inference on every platform; keyboard and screen-reader access, checked by axe-core and keyboard-only scripts. | — |
| D19 | English only: no translations and no translation infrastructure. | — |
| D20 | Opening book: a desktop-only opt-in download (CSW24). Book results come back as `Finished` with a "from the book" source. The web simulates live. | — |
| D21 | Desktop installers include CSW24 and NWL23 and the XS share-link files; other lexica are downloaded file by file (D45). | — |
| D22 | The web build packages its lexica and serves them from its own site, as `wasmentry/` does. | — |
| D23 | No PGO in v1: the desktop engine uses a portable, non-LTO core flavor at the CLI releases' instruction-set level. | `-Clinker-plugin-lto` if the non-LTO cost is over 5% |
| D24 | The desktop engine runs in a child process of the same executable, relaying the JSON protocol over stdin and stdout. A crash restarts the engine, not the app. | In-process with big-stack threads, if the child process can't work on a platform |
| D25 | Sims and inference pause in place, like PEG and the endgame: checkpoints in the BAI loop, the unpruned-to-winner phase, and the inference workers. | — |
| D26 | 15×15 boards only in v1. | — |
| D27 | Phones zoom the board with a "Zoom board" toggle plus browser page zoom. No custom pinch. | — |
| D28 | A setting decides whether a hidden browser tab pauses analysis; it defaults to pausing on the phone tier and not on desktop browsers. The game always autosaves. | — |
| D29 | iPhones and iPads keep the constrained budget (2 threads, 16 MiB). After Phase 0's measurements, the web budget probes memory as PEG does. | — |
| D30 | The real test device is a Samsung Galaxy S21 in Chrome. | — |
| D31 | The desktop app releases on the CLI's tags, built by its own workflow that `release.py` reports on but doesn't wait for. No Apple Developer account in v1 (D46): the macOS app is ad-hoc signed after `lipo` (`codesign --force --deep -s -`) and not notarized, since Apple Silicon won't run unsigned arm64 code and a bundle with an invalid signature reports "is damaged" with no Open Anyway button; the download page explains Open Anyway. Windows is unsigned at first. The GUI workflow uploads into a release `release.py` has already published, which works only while the repository's immutable releases stay off (they are off today). | With an account later: signed and notarized. |
| D32 | The web build keeps the service-worker isolation fallback and adds a manifest for home-screen install. One service worker, designed to add offline caching later. | — |
| D33 | Game edits stop a running analysis only when they change the analysed position (an edit at or before the analysed turn). Notes and edits to later turns don't. | — |
| D34 | Sims at a game turn use inference by default on every platform, as the CLI does. | — |
| D35 | Move generation runs statically in the game context, alongside any analysis. | — |
| D36 | The GUI offers every lexicon in the latest MAGPIE-DATA tarball, on desktop and web (FRA20 for French, D52). | — |
| D37 | The desktop app checks GitHub for a new version at startup; users can turn the check off. | — |
| D38 | The new GUI starts with fresh storage; nothing is migrated from `wasmentry/`. Games move between them by GCG. | — |
| D39 | Dark mode by default, with light and "follow the system" in settings. | — |
| D40 | Engine changes for the GUI are additive: new entry points, options, and output modes beside the existing ones, which keep working unchanged. `wasmentry/` keeps building from the current engine, and its CI stays on every PR. | — |
| D41 | The census rollout is auto on desktop (it turns itself on within a quarter of RAM, leaving 1 GB free) and off on the web, where a 1 GB wasm cap means auto would never turn it on. It finds the same moves as a plain rollout, only faster. | — |
| D42 | User sims in the GUI count inference in their time limit, through a new opt-in sim option the GUI sets; `-tlim` alone keeps its meaning (D40). | — |
| D43 | The new site is on AWS, as magpie.birdtest.org is: a private S3 bucket behind CloudFront, in birdtest's `infra/magpiedx` (its own Terraform state, apart from birdtest's service). It is deployed by MAGPIE's own manually dispatched workflow with its own tags, as `release-wasm-preview.yml` does with `wasm-preview-v*`; it builds the engine from main, so a web fix can ship the same day. CloudFront sets COOP, COEP, and CORP. Each deploy is a folder of its own in the bucket, and a CloudFront key-value store names the live one, so a deploy goes live all at once and can be rolled back. The workflow signs in with GitHub's own token (OIDC) to a role that can only add deploys and choose the live one, so there is no AWS key to keep. CloudFront's free allowance is 1 TB a month. Share links the GUI creates, on desktop and web, point at the new site; the GUI recognises a share link by its `xsp`/`xsg` query parameter on any host, so links to magpie.birdtest.org open, and a later domain change can't break released desktop builds. The domain is magpiedx.birdtest.org, on the owner's AWS account (D55). *Changed 2026-12-27 from Cloudflare Pages: birdtest.org is all on AWS, so that was one more account and a stored token for nothing AWS lacks.* | Cloudflare Pages, whose bandwidth is free, if traffic outgrows CloudFront's free allowance. |
| D44 | Word lists are distributed as `wasmentry/` and the CLI distribute them today, without seeking new permission: the installer bundles CSW24 and NWL23 (D21), the site serves every tarball lexicon (D36), and a provenance file records where each data file comes from. An About screen credits the word-list sources, the fonts (OFL), and `WebView2Loader.dll`'s redistribution terms. | — |
| D45 | Everything the desktop app writes lives under one root folder of its own, not shared with the CLI: `%LOCALAPPDATA%\MAGPIE Dioxus` (the CLI owns `%LOCALAPPDATA%\MAGPIE`), `~/Library/Application Support/MAGPIE` (the CLI uses `~/.magpie`), and `$XDG_DATA_HOME/magpiedx` on Linux (the CLI has no user folder there today, and this leaves `magpie` free for one), built from the `directories` crate's `BaseDirs` plus that name, not its per-app `ProjectDirs` paths. The macOS path has a space, and the CLI chose `~/.magpie` because a data path is one token in commands and settings files (`cpath.h:33-34`), so the GUI passes data paths only through `magpie_create`'s argument (`cmd_api.c:60`), never as a `-path` token or in a saved settings file. Under it: `data/` (the engine's user data dir), `settings.json`, `autosave/`, `analysis/` (saved analysis), and `logs/` (D50). Other lexica download file by file from a MAGPIE-DATA commit each GUI release pins, checked against SHA-256s in the GUI's manifest; the generator resolves symlinks (including whole-folder links) and leaves out `.rvt` and `*_super21` files, and the release check confirms the commit's files match the tarball version the installer's copies come from. Uninstall offers to delete the whole root folder, saying that it holds saved games and analysis, and keeps it by default, always in a silent uninstall, as the CLI's does; the Lexicons view has "Remove all downloaded data", which empties `data/` only and is the only cleanup on macOS and Linux. | — |
| D46 | The app is called "MAGPIE" for now. Identifiers that must differ from the CLI's: executable `magpiedx`, a new Inno Setup AppId, install folder `%LOCALAPPDATA%\Programs\MAGPIE Dioxus`, data folder per D45, macOS bundle ID `io.github.jvc56.magpie` (the CLI's pkg receipt is `com.github.jvc56.magpie` and installs `/usr/local/magpie`, so `MAGPIE.app` doesn't collide, `release-macos.yml:117-118`); on Linux, `magpiedx` for the package name, `.desktop` file ID, Wayland app_id, and icon name (no GTK application ID is set, since a GApplication ID needs a dot; GTK then uses the program name, `magpiedx`). Windows shortcut and Apps & features names are D54; release asset names and packages are D56. No Apple Developer account in v1 (D31). | — |
| D47 | The computer's move runs without inference in v1, as `wasmentry/`'s does. When inference uses up a user sim's time limit (D42), the sim still gets a minimum time, as it does after LAMC exploration (`SIM_LAMC_MIN_TIME_LEFT`, `simmer.c:343-348`), and the panel says the limit was exceeded. | Revisit once Phase 0 measures inference on the S21. |
| D48 | Tiles are entered with an on-screen tile picker everywhere (blanks, multi-character tiles), plus greedy typing on physical keyboards: keystrokes map onto the distribution's tiles (`NY`, `QU`, `L·L` become one tile), read from a real `<input>` through `beforeinput`/`input` with autocorrect, autocapitalize, and spellcheck off. | — |
| D49 | iOS Safari is best effort, and the site says so. It is tested only through Playwright's WebKit and desktop Safari. On iOS the maximum wasm memory is lowered, and when the engine can't start the app shows a clear message instead of failing silently. | — |
| D50 | No telemetry. Engine stderr and crash notes go to a local log file in `logs/` under the GUI's root folder (D45), rotated; the "The engine stopped" banner has a "Copy diagnostics" button. The update check (D37) and data downloads are the only network calls on desktop. | — |
| D51 | Desktop fixes ride the next CLI release; there are no GUI-only patch tags in v1. The web deploys on its own cadence (D43). | GUI-only patch tags if fixes turn out frequent. |
| D52 | French is FRA20 only; FRA24 isn't offered. The Lexicons view says so, and importing a FRA24 game (as `wasmentry/` records them) returns `UnsupportedLexicon`, read from the GCG's header before any data loads, and the GUI offers to open it as FRA20 through `import_gcg`'s lexicon override (§9 item 3). | Add FRA24, with its tables, at a future MAGPIE-DATA release. |
| D53 | The lexicon list shows current editions first (CSW24, NWL23, FRA20, DISC2, RD29, DSW25, OSPS49) and the older ones (CSW07–21, NWL20, TWL98–14, OSW1–4, OSWI) under "Older lexica". | — |
| D54 | On Windows, the GUI's Start-menu and desktop shortcuts and its Apps & features entry are "MAGPIE Dioxus", for now; the window title, the macOS app, and the site stay "MAGPIE". The CLI's installer is unchanged. The CLI already uses "MAGPIE" for `AppName`, `UninstallDisplayName`, and its shortcuts (`windows/magpie.iss:26`, `:44`, `:63-64`), with Inno Setup's default append uninstall log, so any shared shortcut name would let one program's install or uninstall overwrite or delete the other's. | Rename the CLI's entries later, once old CLIs are rare. |
| D55 | The site is magpiedx.birdtest.org: a new subdomain of birdtest.org, whose DNS is in Route 53, pointed at its CloudFront distribution by the same Terraform (D43). magpie.birdtest.org stays `wasmentry/`'s for now (D17), to be deprecated later. When it is, its domain can move to the same distribution, whose routing function already serves `old-link.html` at that app's addresses (`/wasmentry/`, `/releases/<version>/wasmentry/`), which opens the app at `/` with the query and fragment kept, so its share links still work. The owner holds the AWS account and applies the Terraform, and its outputs go in MAGPIE's repository variables. The owner is the only admin for now; a second admin would remove the single point of failure. The domain is the web origin, so autosave, saved analysis, the persistent-storage grant, and home-screen installs belong to it, and released desktop builds and shared links keep naming it; moving it later strands users' data and breaks links unless the old host redirects with the query string preserved. | Add a second admin to the AWS account. |
| D56 | GUI release assets are named `magpiedx-{ver}-…`, with a `.sha256` each as the CLI's have; the CLI's names are unchanged, and release notes lead with the app. Linux: one `.deb` per architecture; macOS: a `.dmg` holding the universal `MAGPIE.app`. `dx` builds only the executable and the `.app`, because `dx bundle` names the product after the executable in PascalCase (`MagpieDioxus.app`; `bundled_app_name`, `packages/cli/src/build/request.rs:3823-3826`), lists only hand-written `.deb` dependencies, and bundles one architecture per run. The release workflow assembles the packages. macOS: rename to `MAGPIE.app`, set `CFBundleName` and `CFBundleDisplayName`, `lipo`, ad-hoc sign, `hdiutil`. Linux, on the CLI's `ubuntu-22.04` and `ubuntu-22.04-arm` runners (glibc 2.35: Ubuntu 22.04 and Debian 12): `dpkg-deb` with `Package: magpiedx`, `Depends:` generated by `dpkg-shlibdeps` (it catches WebKitGTK 2.40 from wry's `linux-body` feature, `libxdo3` from muda, and `libssl3` if kept), a release check asserting `libwebkit2gtk-4.1-0 (>= 2.40)`, and a `magpiedx.desktop` with `Name=MAGPIE`. | — |
| D57 | The update check only notifies: a banner with the new version and a button that opens the release page. It skips drafts and the stub prereleases a bare tag push creates. In-app download would skip Gatekeeper, since the app's own downloads aren't quarantined, and with no signing (D31) that isn't worth it. | In-app download, checked against the release's SHA-256, once the app is signed. |
| D58 | The wide layout is Quackle-style, for now: mockup A on the [mockup canvas](https://claude.ai/artifact/4ueD7bAJiKXPqKsASoTyTb), chosen over the two-pane layout (mockup B). It borrows Quackle's arrangement, not its look: colours and styling follow D39. | The two-pane layout (mockup B). |

### Why

- **D1, D15–D17, D19, D30, D34, D36, D38–D40:** your calls.
- **D3:** a 178 MB WMP is cheap on desktop and pays for itself in speed. On the web it can be built on the device, so nothing that size is downloaded.
- **D4, D5:** phones are held in portrait. A 15×15 board at full width on a 375-px-wide screen gives squares of about 24 px, which can be tapped but not dragged to precisely. So tap-to-place is the main touch input, and drag and typing stay for those who prefer them.
- **D6:** these are the current web build's defaults. Phone browsers throttle or discard hidden tabs whatever the GUI does, so autosave makes that harmless.
- **D7:** a second analysis handle would only let analysis-handle calls run alongside an analysis. Game operations and move generation already run alongside it in the game context, and browsing history needs no engine.
- **D8:** one implementation for both backends, so the worker and the child process can't drift apart, contract tests cover it once, and the Rust port has an exact target.
- **D9:** this reuses the existing Windows cross-compile and its CI job, and builds from Linux.
- **D10:** an exact pin avoids surprise breakage and `dx`'s version-mismatch warning; an upgrade in the middle of v1 would cost more than it gains.
- **D12:** this catches most breakage per PR without lengthening the engine CI.
- **D13:** desktop power users keep the speedup, and nobody gets a 1.9 GB local build by surprise.
- **D14:** waiting costs nothing, because the protocol hides the swap from `gui/`.
- **D18:** everything people use in review and analysis in `wasmentry/` today. Inference is on every platform because sims infer by default (D34).
- **D20:** adding the source field now avoids an API change later; the book is too big for phones.
- **D21:** most users need one lexicon, and the full tarball is 341 MB of mostly unused lexica. Share links need their frozen files on disk.
- **D22:** it works under COEP with no third-party hosting: the files come from the same site as the app.
- **D23:** matches what CLI users already run.
- **D24:** running out of memory aborts the engine, and downloaded GCGs and share links are parsed by C. A child process isolates both without new packaging. Standard input and output are the only pipes Rust's standard library can give a child on every platform.
- **D25:** the same semantics PEG and the endgame have. The engine's sim resume doesn't check the position and reruns inference through `cmd_api`.
- **D26:** matches the current web UI; 21×21 needs separate engine builds.
- **D27:** proven in the current UI, with no gesture conflicts.
- **D28:** phones throttle hidden tabs anyway; desktop users expect a background sim to keep running.
- **D29:** iOS has known problems with shared wasm memory, and there's no iPhone to measure on (D49).
- **D31:** versions stay in step without a GUI failure blocking CLI releases. Ad-hoc signing is the least a downloaded app bundle needs to open at all.
- **D32:** existing, tested code; a manifest makes the phone experience app-like, and on iOS it also protects saved data from Safari's 7-day deletion.
- **D33:** adding a note shouldn't end an hour-long endgame, but analysis of a position that no longer exists shouldn't keep running.
- **D35:** static generation is fast without the WMP for one position, and needs no second handle.
- **D37:** GUI users are less likely to watch the repository; the check contacts GitHub, so it can be turned off.
- **D43:** a host MAGPIE deploys itself, with a stable root path for the manifest and service worker; web fixes don't wait for a multi-hour CLI release.
- **D44:** the owner's decision; it keeps the exposure `wasmentry/` and the CLI already have, and the credits screen is needed for the fonts and WebView2 anyway.
- **D45:** the CLI versions a data folder as a whole (`.data-version`, `data_fetch.c:785-799`), which per-lexicon downloads would break; files at a pinned commit never change, so an old app keeps fetching the data it was built for.
- **D47:** keeps the computer's move inside the 10-second ceiling on phones; the minimum-time floor reuses an existing pattern, where guaranteeing minimum samples would be new BAI behaviour.
- **D48:** the picker is the only input that works for every alphabet on every device; typing keeps fast entry.
- **D52:** liwords' FRA24 has no `.pat`, `_pegadjust`, `_inftemp` or `_outcheck` files, so it would play weaker than FRA20, and adding it to the tarball makes a new data version for every CLI user.

## 13. Open questions

None. The second loop's Q1–Q12 were answered on 2026-12-07 (Q1 → D43, Q2 → D44, Q3 and Q5 → D45, Q4 → D46, Q6 → D47, Q7 → D48, Q8 → D49, Q9 → D50, Q10 → D51, Q11 → D52, Q12 → D53), and the third loop's Q13–Q16 the same day (Q13 → D54, Q14 → D55, Q15 → D56, Q16 → D57).
