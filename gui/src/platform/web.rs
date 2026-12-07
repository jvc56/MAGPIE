use dioxus::prelude::*;
use magpie_client::types::EngineConfig;
use std::cell::Cell;

/// The prefix of the app's local storage keys; the rest is the file name
/// desktop would use. index.html reads the theme under the same key.
const STORAGE_PREFIX: &str = "magpie-dioxus/";

pub fn launch(app: fn() -> Element) {
    dioxus::LaunchBuilder::web().launch(app);
}

/// The web engine (§7.2): the worker under the site's `engine/`, with its
/// data under `data/`, on this device's budget (D29).
pub fn engine_config() -> EngineConfig {
    EngineConfig {
        budget: magpie_client::browser_budget(),
        data_paths: Vec::new(),
        engine_executable: None,
        web_root: Some("/".into()),
    }
}

fn local_storage() -> Option<web_sys::Storage> {
    web_sys::window()?.local_storage().ok().flatten()
}

pub fn load_text(name: &str) -> Option<String> {
    local_storage()?
        .get_item(&format!("{STORAGE_PREFIX}{name}"))
        .ok()
        .flatten()
}

thread_local! {
    static PERSISTENCE_REQUESTED: Cell<bool> = const { Cell::new(false) };
}

/// Saves under the site's local storage. The first save asks the browser to
/// keep the site's storage (§6.3); browsers decide without prompting.
/// Failures (storage full or disabled) are silent.
pub fn save_text(name: &str, text: &str) {
    let Some(storage) = local_storage() else { return };
    let _ = storage.set_item(&format!("{STORAGE_PREFIX}{name}"), text);
    if !PERSISTENCE_REQUESTED.replace(true) {
        if let Some(window) = web_sys::window() {
            let _ = window.navigator().storage().persist();
        }
    }
}
