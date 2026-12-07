use dioxus::prelude::*;
use magpie_client::types::EngineConfig;

pub fn launch(app: fn() -> Element) {
    dioxus::LaunchBuilder::web().launch(app);
}

/// The web engine's budget (§7.2). Until the worker backend lands, the web
/// build talks to the mock engine.
pub fn engine_config() -> EngineConfig {
    let mut config = magpie_client::desktop_config(Vec::new());
    config.budget.threads = 4;
    config.budget.census = false;
    config
}
