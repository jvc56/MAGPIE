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

/// Saves a text file: the share sheet on a phone that can share files,
/// otherwise a download named `name`. Always `Ok(true)`: the browser
/// doesn't say whether the user went through with it.
pub async fn save_text_file(name: &str, _extension: &str, contents: String) -> Result<bool, String> {
    let eval = document::eval(
        r#"
        const [name, text] = await dioxus.recv();
        const file = new File([text], name, {type: "text/plain"});
        const touch = matchMedia("(pointer: coarse)").matches;
        if (touch && navigator.canShare?.({files: [file]})) {
            try { await navigator.share({files: [file]}); return; } catch (error) {
                if (error.name === "AbortError") return;
            }
        }
        const link = document.createElement("a");
        link.href = URL.createObjectURL(file);
        link.download = name;
        document.body.append(link);
        link.click();
        link.remove();
        setTimeout(() => URL.revokeObjectURL(link.href), 10000);
        "#,
    );
    eval.send((name, contents)).map_err(|error| error.to_string())?;
    Ok(true)
}

/// A random value, for deals and sims.
pub fn random_seed() -> u32 {
    (js_sys::Math::random() * f64::from(u32::MAX)) as u32
}
