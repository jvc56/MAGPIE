use dioxus::prelude::*;
use magpie_client::types::EngineConfig;
use std::cell::Cell;

/// The prefix of the app's local storage keys; the rest is the file name
/// desktop would use. index.html reads the theme under the same key.
const STORAGE_PREFIX: &str = "magpiedx/";

pub fn launch(app: fn() -> Element) {
    dioxus::LaunchBuilder::web().launch(app);
}

/// Whether this is a phone or tablet, by the browser's user agent, as the
/// engine's budget decides (D29).
pub fn mobile_device() -> bool {
    magpie_client::browser_is_mobile()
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

/// The web build downloads nothing itself: the worker fetches a lexicon's
/// files the first time a game uses it.
pub fn downloaded_data_bytes() -> u64 {
    0
}

pub fn remove_downloaded_data() -> Result<(), String> {
    Ok(())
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

/// The browser keeps nothing private (desktop.rs): contributing, which would
/// need it, isn't in the web app.
pub fn save_private_text(_: &str, _: &str) -> Result<String, String> {
    Err(tr!("Contributing is only available on the desktop app.").into())
}

/// Whether local storage holds anything under a name.
pub fn has_text(name: &str) -> bool {
    load_text(name).is_some_and(|text| !text.is_empty())
}

/// The size of what local storage holds under a name: 0 for nothing.
pub fn text_bytes(name: &str) -> u64 {
    load_text(name).map_or(0, |text| text.len() as u64)
}

/// Removes a name from local storage; failures are silent.
pub fn remove_text(name: &str) {
    if let Some(storage) = local_storage() {
        let _ = storage.remove_item(&format!("{STORAGE_PREFIX}{name}"));
    }
}

thread_local! {
    static PERSISTENCE_REQUESTED: Cell<bool> = const { Cell::new(false) };
}

/// Saves under the site's local storage. The first save asks the browser to
/// keep the site's storage (§6.3); browsers decide without prompting.
/// Failures (storage full or disabled) are silent.
pub fn save_text(name: &str, text: &str) {
    let Some(storage) = local_storage() else {
        return;
    };
    let _ = storage.set_item(&format!("{STORAGE_PREFIX}{name}"), text);
    if !PERSISTENCE_REQUESTED.replace(true) {
        if let Some(window) = web_sys::window() {
            let _ = window.navigator().storage().persist();
        }
    }
}

/// Saves a text file: the share sheet on a phone that can share files,
/// otherwise a download named `name`. Always `Ok(None)`: the browser
/// doesn't say whether the user went through with it, nor where to.
pub async fn save_text_file(
    name: &str,
    _extension: &str,
    contents: String,
) -> Result<Option<String>, String> {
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
    eval.send((name, contents))
        .map_err(|error| error.to_string())?;
    Ok(None)
}

/// The web reads no file by its path.
pub fn read_file(_: &str) -> Option<String> {
    None
}

/// The web has no folders to read.
pub fn folder_files(_: &str, _: &str) -> Vec<String> {
    Vec::new()
}

/// The web has no files by path.
pub fn file_modified_ms(_: &str) -> Option<f64> {
    None
}

pub fn file_created_ms(_: &str) -> Option<f64> {
    None
}

/// The web has no files by path.
pub fn existing_file(_: &str) -> Option<String> {
    None
}

/// The web saves no file to write over again.
pub fn write_text_file(_: &str, _: &str) -> Result<(), String> {
    Err(tr!("Saving over a file needs the desktop app.").into())
}

/// Opens the site's IndexedDB database for a store of records.
const OPEN_STORE: &str = r#"
    // A store made new takes the records of the one the app kept under its
    // old name, `magpie` and `-dioxus`, when there is one.
    const copyOldStore = (db, store) => new Promise((resolve) => {
        const request = indexedDB.open(["magpie", "-dioxus-"].join("") + store, 1);
        // None there: open makes none.
        request.onupgradeneeded = () => request.transaction.abort();
        request.onerror = () => resolve();
        request.onblocked = () => resolve();
        request.onsuccess = () => {
            const old = request.result;
            const records = [];
            const cursor = old.transaction("records").objectStore("records").openCursor();
            cursor.onerror = () => { old.close(); resolve(); };
            cursor.onsuccess = () => {
                const at = cursor.result;
                if (at) {
                    records.push([at.key, at.value]);
                    at.continue();
                    return;
                }
                old.close();
                const transaction = db.transaction("records", "readwrite");
                for (const [key, value] of records) {
                    transaction.objectStore("records").put(value, key);
                }
                transaction.oncomplete = () => resolve();
                transaction.onabort = () => resolve();
            };
        };
    });
    const openStore = (store) => new Promise((resolve, reject) => {
        let made = false;
        const request = indexedDB.open(`magpiedx-${store}`, 1);
        request.onupgradeneeded = () => {
            made = true;
            request.result.createObjectStore("records");
        };
        request.onsuccess = async () => {
            if (made) {
                try {
                    await copyOldStore(request.result, store);
                } catch (error) {}
            }
            resolve(request.result);
        };
        request.onerror = () => reject(request.error);
        request.onblocked = () => reject(new Error("storage is blocked"));
    });
"#;

/// A store's records (saved analysis, D45), from the site's IndexedDB. Each
/// record's text carries its own key. None when storage is unavailable.
pub async fn load_records(store: &str) -> Vec<String> {
    let mut eval = document::eval(&format!(
        r#"{OPEN_STORE}
        const store = await dioxus.recv();
        try {{
            const db = await openStore(store);
            const records = await new Promise((resolve, reject) => {{
                const request = db.transaction("records").objectStore("records").getAll();
                request.onsuccess = () => resolve(request.result);
                request.onerror = () => reject(request.error);
            }});
            db.close();
            dioxus.send(records.filter((record) => typeof record === "string"));
        }} catch (error) {{
            dioxus.send([]);
        }}
        "#
    ));
    if eval.send(store).is_err() {
        return Vec::new();
    }
    eval.recv::<Vec<String>>().await.unwrap_or_default()
}

/// IndexedDB reads only asynchronously, so a store's records are read all
/// at once (`load_records`) rather than one at a time.
pub fn load_record(_store: &str, _key: &str) -> Option<String> {
    None
}

/// Removes all of a store's records. Failures are silent.
pub fn remove_store(store: &str) {
    let eval = document::eval(&format!(
        r#"{OPEN_STORE}
        const store = await dioxus.recv();
        try {{
            const db = await openStore(store);
            const transaction = db.transaction("records", "readwrite");
            transaction.objectStore("records").clear();
            transaction.oncomplete = () => db.close();
            transaction.onabort = () => db.close();
        }} catch (error) {{}}"#
    ));
    let _ = eval.send(store);
}

/// Whether a store's records are read one at a time as they are needed.
pub const RECORDS_ON_DEMAND: bool = false;

/// Saves a record in its store. Failures are silent.
pub fn save_record(store: &str, key: &str, text: &str) {
    let eval = document::eval(&format!(
        r#"{OPEN_STORE}
        const [store, key, text] = await dioxus.recv();
        try {{
            const db = await openStore(store);
            const transaction = db.transaction("records", "readwrite");
            transaction.objectStore("records").put(text, key);
            transaction.oncomplete = () => db.close();
            transaction.onabort = () => db.close();
        }} catch (error) {{}}
        "#
    ));
    let _ = eval.send((store, key, text));
}

/// The browser's languages, in the user's order of preference.
pub fn system_languages() -> Vec<String> {
    web_sys::window()
        .map(|window| {
            window
                .navigator()
                .languages()
                .iter()
                .filter_map(|language| language.as_string())
                .collect()
        })
        .unwrap_or_default()
}

/// The time, in milliseconds since the Unix epoch.
pub fn now_ms() -> f64 {
    js_sys::Date::now()
}

/// A random value, for deals and sims.
pub fn random_seed() -> u32 {
    (js_sys::Math::random() * f64::from(u32::MAX)) as u32
}

/// The page's address, when it carries a share link (`xsp` or `xsg`).
pub fn startup_link() -> Option<String> {
    let href = web_sys::window()?.location().href().ok()?;
    (href.contains("xsp=") || href.contains("xsg=")).then_some(href)
}

/// Takes the share link off the page's address once it is open, so that a
/// reload restores the game as it is then.
pub fn forget_startup_link() {
    let Some(window) = web_sys::window() else {
        return;
    };
    let Ok(path) = window.location().pathname() else {
        return;
    };
    if let Ok(history) = window.history() {
        let _ =
            history.replace_state_with_url(&web_sys::wasm_bindgen::JsValue::NULL, "", Some(&path));
    }
}

/// A page can't close its own tab: Ctrl+Q is the browser's.
/// The page's title is the tab's: `document::Title` sets it.
pub fn set_window_title(_title: &str) {}

pub fn quit() {}

/// The browser's own scrolling is left as it is.
pub fn tune_webview() {}
