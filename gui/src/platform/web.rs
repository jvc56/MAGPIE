use dioxus::prelude::*;
use magpie_client::types::EngineConfig;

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
