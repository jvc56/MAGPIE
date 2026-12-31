//! Everything that differs between desktop and the web (§6.3). The only
//! place in `gui/src` with `cfg`s.

#[cfg(not(target_arch = "wasm32"))]
pub mod annotate;
#[cfg(not(target_arch = "wasm32"))]
mod board_image;
#[cfg(not(target_arch = "wasm32"))]
mod desktop;
#[cfg(not(target_arch = "wasm32"))]
pub mod installer;
#[cfg(not(target_arch = "wasm32"))]
pub mod lexicon_files;
#[cfg(target_os = "macos")]
pub mod native_menu;
#[cfg(not(target_arch = "wasm32"))]
pub mod opened_files;
#[cfg(not(target_arch = "wasm32"))]
mod results_image;
#[cfg(target_arch = "wasm32")]
mod web;
#[cfg(not(target_arch = "wasm32"))]
pub mod woogles;

#[cfg(not(target_arch = "wasm32"))]
pub use desktop::{
    downloaded_data_bytes, engine_config, existing_file, file_created_ms, file_modified_ms,
    folder_files, forget_startup_link, has_text, launch, load_record, load_records, load_text,
    mobile_device, now_ms, quit, random_seed, read_file, remove_downloaded_data, remove_store,
    remove_text, save_private_text, save_record, save_text, save_text_file, set_window_title,
    startup_link, system_languages, text_bytes, tune_webview, write_text_file, RECORDS_ON_DEMAND,
};
#[cfg(target_arch = "wasm32")]
pub use web::{
    downloaded_data_bytes, engine_config, existing_file, file_created_ms, file_modified_ms,
    folder_files, forget_startup_link, has_text, launch, load_record, load_records, load_text,
    mobile_device, now_ms, quit, random_seed, read_file, remove_downloaded_data, remove_store,
    remove_text, save_private_text, save_record, save_text, save_text_file, set_window_title,
    startup_link, system_languages, text_bytes, tune_webview, write_text_file, RECORDS_ON_DEMAND,
};

/// Waits `ms` milliseconds, through the page's timer on every platform.
pub async fn sleep_ms(ms: u64) {
    let mut eval = dioxus::prelude::document::eval(&format!(
        "await new Promise((resolve) => setTimeout(resolve, {ms})); dioxus.send(true);"
    ));
    let _ = eval.recv::<bool>().await;
}

/// Copies text to the clipboard through the page, on every platform: the
/// Clipboard API where the page may use it, else a selected text area.
pub async fn copy_text(text: String) -> bool {
    let mut eval = dioxus::prelude::document::eval(
        r#"
        const text = await dioxus.recv();
        let copied = false;
        try { await navigator.clipboard.writeText(text); copied = true; } catch (error) {
            const focused = document.activeElement;
            const area = document.createElement("textarea");
            area.value = text;
            area.style.position = "fixed";
            area.style.opacity = "0";
            document.body.append(area);
            area.select();
            try { copied = document.execCommand("copy"); } catch (ignored) {}
            area.remove();
            focused?.focus?.({ preventScroll: true });
        }
        dioxus.send(copied);
        "#,
    );
    if eval.send(text).is_err() {
        return false;
    }
    eval.recv::<bool>().await.unwrap_or(false)
}

/// The text at `url`, read by the page, on every platform: only a site
/// that lets any page read it (as cross-tables' API does) answers, within
/// `timeout_ms`.
pub async fn fetch_page_text(url: &str, timeout_ms: u64) -> Result<String, String> {
    page_text(url, None, timeout_ms).await
}

/// What `url` answers the page's GET, or its POST of the JSON `body`.
async fn page_text(url: &str, body: Option<&str>, timeout_ms: u64) -> Result<String, String> {
    let mut eval = dioxus::prelude::document::eval(
        r#"
        const [url, body, timeout] = await dioxus.recv();
        const post = body === null ? {} : {
            method: "POST", headers: {"Content-Type": "application/json"}, body,
        };
        try {
            const response = await fetch(url, {...post, signal: AbortSignal.timeout(timeout)});
            dioxus.send(response.ok ? {text: await response.text()} : {status: response.status});
        } catch (error) {
            dioxus.send({error: error.name === "TimeoutError" ? "timeout" : "unreachable"});
        }
        "#,
    );
    eval.send((url, body, timeout_ms))
        .map_err(|error| error.to_string())?;
    let reply = eval
        .recv::<serde_json::Value>()
        .await
        .map_err(|error| error.to_string())?;
    if let Some(text) = reply.get("text").and_then(|text| text.as_str()) {
        return Ok(text.to_string());
    }
    if let Some(status) = reply.get("status").and_then(|status| status.as_u64()) {
        // i18n: {status} is an HTTP status code, such as 404.
        return Err(tr!("the site answered {status}", status));
    }
    Err(match reply.get("error").and_then(|error| error.as_str()) {
        Some("timeout") => tr!("the site didn't answer"),
        Some("unreachable") => tr!("the site couldn't be reached"),
        _ => tr!("the download failed"),
    }
    .to_string())
}

/// What annotation mode's picture of the board shows
/// (platform/board_image.rs): the position written, the last move's
/// squares, the tiles' values, and how it looks.
#[derive(Clone, Debug, PartialEq)]
// The web has no annotation mode to draw it.
#[cfg_attr(target_arch = "wasm32", allow(dead_code))]
pub struct BoardPicture {
    pub position: magpie_client::types::Position,
    pub layout: magpie_client::types::BoardLayout,
    pub last: Vec<(usize, usize)>,
    pub distribution: Option<magpie_client::types::Distribution>,
    pub look: crate::appearance::BoardLook,
}

/// What annotation mode's results image shows (platform/results_image.rs):
/// the Engine tab shown's best plays, a row each, with lines of detail
/// under a play (its plies, its endgame line, its draws).
#[derive(Clone, Debug, PartialEq)]
#[cfg_attr(target_arch = "wasm32", allow(dead_code))]
pub struct ResultsPicture {
    /// What the results are, and how far along: "Sim · 2 plies · 4,000
    /// iterations".
    pub title: String,
    /// The columns' headings, and whether each holds numbers (set right).
    pub columns: Vec<(String, bool)>,
    pub rows: Vec<ResultsRow>,
    pub light: bool,
}

/// A play of the results image: its cells, a column each, and the lines
/// under it.
#[derive(Clone, Debug, PartialEq)]
#[cfg_attr(target_arch = "wasm32", allow(dead_code))]
pub struct ResultsRow {
    pub cells: Vec<String>,
    pub details: Vec<ResultsDetail>,
}

/// A line of detail under a play: a label, then its cells, each as wide
/// as the widest cell of its kind, so they line up from play to play; the
/// cells of a long line (an endgame line) wrap.
#[derive(Clone, Debug, PartialEq)]
#[cfg_attr(target_arch = "wasm32", allow(dead_code))]
pub struct ResultsDetail {
    pub label: String,
    pub cells: Vec<String>,
    /// Cells laid out as a grid of equal columns (plies), rather than
    /// written one after another (a line's moves).
    pub grid: bool,
}

/// Whether this build has annotation mode, which watches a GCG file and
/// writes files beside it: desktop alone.
pub const ANNOTATION: bool = cfg!(not(target_arch = "wasm32"));

/// The files the app is asked to open (platform/opened_files.rs): the web
/// has no command line, and no files sent by the system.
#[cfg(target_arch = "wasm32")]
pub mod opened_files {
    pub fn use_opened_files(_arrived: impl FnMut() + 'static) {}

    pub fn take() -> Vec<String> {
        Vec::new()
    }
}

/// Annotation mode's file side (platform/annotate.rs); the web has none.
#[cfg(target_arch = "wasm32")]
pub mod annotate {
    use crate::state::AnnotationSettings;

    pub struct Annotated {
        pub written: usize,
    }

    #[derive(Default)]
    pub struct Definitions;

    impl Definitions {
        pub fn of(_: std::rc::Rc<std::collections::HashMap<String, String>>) -> Definitions {
            Definitions
        }
    }

    pub fn annotate(
        _: &AnnotationSettings,
        _: &str,
        _: &Definitions,
        _: Option<&super::BoardPicture>,
        _: crate::notation::Notation,
    ) -> Result<Annotated, String> {
        Err(tr!("Streaming mode is for the desktop app.").into())
    }

    pub fn write_output(_: &AnnotationSettings, _: &str, _: &str) -> Result<(), String> {
        Err(tr!("Streaming mode is for the desktop app.").into())
    }

    pub fn write_results(
        _: &AnnotationSettings,
        _: Option<&super::ResultsPicture>,
    ) -> Result<(), String> {
        Err(tr!("Streaming mode is for the desktop app.").into())
    }

    pub async fn pick_path(_: bool, _: &[&str]) -> Option<String> {
        None
    }

    pub fn read_file(_: &str) -> Result<String, String> {
        Err(tr!("Reading files needs the desktop app.").into())
    }
}

/// What a followed game sends.
#[derive(Clone, Debug, PartialEq)]
// The web build only ever fails to follow.
#[cfg_attr(target_arch = "wasm32", allow(dead_code))]
pub enum LiveUpdate {
    /// The game so far, as a GCG.
    Game {
        gcg: String,
        rule: magpie_client::types::ChallengeRule,
        ended: bool,
    },
    Ended,
    Status(String),
    Failed(String),
    Lobby(Vec<crate::live::LiveGame>),
}

/// Whether this build can follow woogles.io games: desktop alone, since
/// Woogles gives its socket token to no page on another site.
pub const FOLLOW_WOOGLES: bool = cfg!(not(target_arch = "wasm32"));

/// Whether the app can contribute to birdtest (contribute.rs): the engine's
/// client for it isn't in the browser's build.
pub const CONTRIBUTE: bool = cfg!(not(target_arch = "wasm32"));

/// A lexicon's files in the user data folder (platform/lexicon_files.rs);
/// the web keeps none of its own.
#[cfg(target_arch = "wasm32")]
pub mod lexicon_files {
    use crate::lexicons::LexiconFile;

    pub fn bytes(_: &str, _: LexiconFile) -> u64 {
        0
    }

    pub fn remove(_: &str, _: LexiconFile) -> Result<(), String> {
        Ok(())
    }
}

/// Updating the app in place (platform/installer.rs); the web updates
/// itself.
#[cfg(target_arch = "wasm32")]
pub mod installer {
    use futures::channel::mpsc::{unbounded, UnboundedReceiver};

    // The web's stub only fails; the variants match the desktop's.
    #[allow(dead_code)]
    #[derive(Clone, Debug, PartialEq)]
    pub enum DownloadEvent {
        Progress(u64, u64),
        Done(String),
        Failed(String),
    }

    pub const QUIT_TO_INSTALL: bool = false;

    pub fn download(_: String, _: String, _: Option<String>) -> UnboundedReceiver<DownloadEvent> {
        let (sender, receiver) = unbounded();
        let _ = sender.unbounded_send(DownloadEvent::Failed(
            tr!("The web app updates itself.").into(),
        ));
        receiver
    }

    pub fn open_installer(_: &str) -> Result<(), String> {
        Err(tr!("The web app updates itself.").into())
    }

    pub async fn fetch_text(
        _: String,
        _: &'static str,
        _: Option<futures::channel::mpsc::UnboundedSender<DownloadEvent>>,
    ) -> Result<String, String> {
        Err(tr!("Downloading definitions needs the desktop app.").into())
    }
}

/// Following woogles.io games (platform/woogles.rs); the web can't.
#[cfg(target_arch = "wasm32")]
pub mod woogles {
    use crate::live::LiveUpdate;
    use futures::channel::mpsc::{unbounded, UnboundedReceiver};

    pub struct FollowHandle;

    impl FollowHandle {
        pub fn stop(&self) {}
    }

    pub fn follow(_: Option<String>) -> (UnboundedReceiver<LiveUpdate>, FollowHandle) {
        let (sender, receiver) = unbounded();
        let _ = sender.unbounded_send(LiveUpdate::Failed(
            tr!("Following Woogles games needs the desktop app.").into(),
        ));
        (receiver, FollowHandle)
    }

    /// What Woogles' GetMetadata says of a game, from this site, which
    /// forwards the call: Woogles lets no other site's page read it
    /// (engine-worker.js, which asks for games' GCGs so, says more).
    pub async fn game_metadata(id: String) -> Result<String, String> {
        let body = serde_json::json!({ "game_id": id }).to_string();
        super::page_text(METADATA_PATH, Some(&body), 10_000).await
    }

    const METADATA_PATH: &str = "/api/game_service.GameMetadataService/GetMetadata";
}

/// Whether this is the web build, which alone acts on a hidden tab (D28).
pub const WEB: bool = cfg!(target_arch = "wasm32");

/// Whether this is a Linux build, whose window can be drawn through
/// XWayland (Settings' compatible graphics).
pub const LINUX: bool = cfg!(target_os = "linux");

/// Whether this is the macOS desktop app, whose system takes a few ⌘ keys
/// other platforms leave the app (⌘M minimizes, ⌘H hides): shortcuts.rs
/// gives those actions the Control key there.
pub const MAC: bool = cfg!(target_os = "macos");

/// Whether the app's menus are in the system's menu bar (macOS) rather
/// than the window's top row (menus.rs, platform/native_menu.rs).
pub const NATIVE_MENU: bool = cfg!(target_os = "macos");

/// The menu bar's menus (platform/native_menu.rs); elsewhere the menus are
/// the window's own.
#[cfg(not(target_os = "macos"))]
pub mod native_menu {
    pub fn sync(_: &[crate::menus::NativeMenu]) {}

    pub fn use_events(_: impl FnMut(&str) + 'static) {}

    pub fn minimize() {}

    pub fn hide() {}
}

/// Whether this build talks to the canned mock engine.
pub const MOCK_ENGINE: bool = cfg!(feature = "mock");
