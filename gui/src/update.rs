//! The desktop app's update check (D37): at startup, unless turned off, the
//! engine fetches the release list, and a newer release that has this
//! platform's package shows a banner. Dismissing it keeps that release from
//! showing again.

use crate::state::AppState;
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::release::{newer_release, AppPlatform, RELEASES_URL};

/// A newer release: its version and its page.
#[derive(Clone, Debug, PartialEq)]
pub struct Update {
    pub version: String,
    pub url: String,
}

/// The release the user dismissed, which doesn't show again.
const DISMISSED_FILE: &str = "update-dismissed";
const POLL_MS: u64 = 500;
const POLLS: u32 = 60;

impl AppState {
    pub(crate) fn check_for_update(mut self) {
        if crate::platform::WEB || !self.settings.read().check_updates {
            return;
        }
        let Some(platform) = AppPlatform::current() else {
            return;
        };
        let Some(engine) = self.engine() else { return };
        spawn_forever(async move {
            // A failed check says nothing: the user didn't ask for it.
            let Ok(version) = engine.engine_version().await else {
                return;
            };
            if engine.check_releases(RELEASES_URL).await.is_err() {
                return;
            }
            for _ in 0..POLLS {
                crate::platform::sleep_ms(POLL_MS).await;
                let Ok(Some(status)) = engine.release_check_status().await else {
                    return;
                };
                if !status.finished {
                    continue;
                }
                let releases = status.releases.unwrap_or_default();
                let Some(release) = newer_release(&releases, &version, platform) else {
                    return;
                };
                let dismissed = crate::platform::load_text(DISMISSED_FILE).unwrap_or_default();
                if dismissed != release.tag_name {
                    self.update.set(Some(Update {
                        version: release.tag_name.trim_start_matches('v').to_string(),
                        url: release.html_url.clone(),
                    }));
                }
                return;
            }
        });
    }

    pub fn dismiss_update(mut self) {
        if let Some(update) = self.update.take() {
            crate::platform::save_text(DISMISSED_FILE, &format!("v{}", update.version));
        }
    }
}

#[component]
pub fn UpdateBanner() -> Element {
    let state = use_context::<AppState>();
    let update = state.update.read().clone();
    rsx! {
        if let Some(update) = update {
            div { class: "banner", role: "status",
                span { "MAGPIE {update.version} is available." }
                a { href: "{update.url}", target: "_blank", rel: "noopener", "Download" }
                button { class: "link", onclick: move |_| state.dismiss_update(), "Dismiss" }
            }
        }
    }
}
