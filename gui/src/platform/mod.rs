//! Everything that differs between desktop and the web (§6.3). The only
//! place in `gui/src` with `cfg`s.

#[cfg(not(target_arch = "wasm32"))]
mod desktop;
#[cfg(target_arch = "wasm32")]
mod web;

#[cfg(not(target_arch = "wasm32"))]
pub use desktop::{
    downloaded_data_bytes, engine_config, forget_startup_link, launch, load_records, load_text,
    now_ms, random_seed, remove_downloaded_data, save_record, save_text, save_text_file,
    startup_link,
};
#[cfg(target_arch = "wasm32")]
pub use web::{
    downloaded_data_bytes, engine_config, forget_startup_link, launch, load_records, load_text,
    now_ms, random_seed, remove_downloaded_data, save_record, save_text, save_text_file,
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

/// Whether this is the web build, which alone acts on a hidden tab (D28).
pub const WEB: bool = cfg!(target_arch = "wasm32");

/// Whether this build talks to the canned mock engine.
pub const MOCK_ENGINE: bool = cfg!(feature = "mock");
