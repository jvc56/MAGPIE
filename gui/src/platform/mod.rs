//! Everything that differs between desktop and the web (§6.3). The only
//! place in `gui/src` with `cfg`s.

#[cfg(not(target_arch = "wasm32"))]
pub mod annotate;
#[cfg(not(target_arch = "wasm32"))]
pub mod books;
#[cfg(not(target_arch = "wasm32"))]
mod desktop;
#[cfg(target_arch = "wasm32")]
mod web;
#[cfg(not(target_arch = "wasm32"))]
pub mod woogles;

#[cfg(not(target_arch = "wasm32"))]
pub use desktop::{
    downloaded_data_bytes, engine_config, forget_startup_link, launch, load_records, load_text,
    now_ms, quit, random_seed, remove_downloaded_data, save_record, save_text, save_text_file,
    startup_link,
};
#[cfg(target_arch = "wasm32")]
pub use web::{
    downloaded_data_bytes, engine_config, forget_startup_link, launch, load_records, load_text,
    now_ms, quit, random_seed, remove_downloaded_data, save_record, save_text, save_text_file,
    startup_link,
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
            const area = document.createElement("textarea");
            area.value = text;
            area.style.position = "fixed";
            area.style.opacity = "0";
            document.body.append(area);
            area.select();
            try { copied = document.execCommand("copy"); } catch (ignored) {}
            area.remove();
        }
        dioxus.send(copied);
        "#,
    );
    if eval.send(text).is_err() {
        return false;
    }
    eval.recv::<bool>().await.unwrap_or(false)
}

/// Whether this build has annotation mode, which watches a GCG file and
/// writes files beside it: desktop alone.
pub const ANNOTATION: bool = cfg!(not(target_arch = "wasm32"));

/// Annotation mode's file side (platform/annotate.rs); the web has none.
#[cfg(target_arch = "wasm32")]
pub mod annotate {
    use crate::state::AnnotationSettings;

    pub struct Annotated {
        pub gcg: String,
        pub unseen: i32,
        pub written: usize,
    }

    pub fn annotate(_: &AnnotationSettings) -> Result<Annotated, String> {
        Err("Annotation mode is for the desktop app.".into())
    }

    pub fn write_output(_: &AnnotationSettings, _: &str, _: &str) -> Result<(), String> {
        Err("Annotation mode is for the desktop app.".into())
    }

    pub fn file_stamp(_: &str) -> Option<(u64, u128)> {
        None
    }

    pub fn absolute_path(path: &str) -> String {
        path.to_string()
    }

    pub fn lexicon_of_definitions(_: &str) -> String {
        String::new()
    }

    pub async fn pick_path(_: bool, _: &[&str]) -> Option<String> {
        None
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

/// Importing opening books (platform/books.rs); the web uses none.
#[cfg(target_arch = "wasm32")]
pub mod books {
    pub struct BookHeader {
        pub lexicon: String,
    }

    pub fn has_book(_: &str) -> bool {
        false
    }

    pub fn remove_book(_: &str) -> Result<(), String> {
        Ok(())
    }

    pub async fn import_book(
        _: String,
        _: impl FnOnce(&BookHeader) -> Result<(), String> + Send + 'static,
    ) -> Result<BookHeader, String> {
        Err("Opening books need the desktop app.".into())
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
            "Following Woogles games needs the desktop app.".into(),
        ));
        (receiver, FollowHandle)
    }
}

/// Whether this is the web build, which alone acts on a hidden tab (D28).
pub const WEB: bool = cfg!(target_arch = "wasm32");

/// Whether this build talks to the canned mock engine.
pub const MOCK_ENGINE: bool = cfg!(feature = "mock");
