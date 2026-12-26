//! The desktop app's updates (D37): at startup, unless turned off, and on
//! MAGPIEdx ▸ Check for updates…, the engine fetches the release list, and a
//! newer release that has this platform's package shows a banner. Update
//! now downloads the package into the Downloads folder and opens its
//! installer (platform/installer.rs); on Windows the app quits for it.
//! Dismissing the banner keeps that release from showing again at startup.

use crate::platform::installer::DownloadEvent;
use crate::state::AppState;
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use futures::StreamExt;
use magpie_client::types::release::{newer_release, AppPlatform, RELEASES_URL};

/// A newer release: its version, its page, and this platform's package.
#[derive(Clone, Debug, PartialEq)]
pub struct Update {
    pub version: String,
    pub url: String,
    /// The package's name and where to download it.
    pub asset_name: String,
    pub asset_url: String,
    /// The package's SHA-256, in hex, as the release gives it.
    pub asset_sha256: Option<String>,
    pub progress: UpdateProgress,
}

/// How Update now goes.
#[derive(Clone, Debug, Default, PartialEq)]
pub enum UpdateProgress {
    #[default]
    Offered,
    /// Bytes downloaded, of how many (0 when not known).
    Downloading(u64, u64),
    /// Its installer is open, from this path.
    Opened(String),
    Failed(String),
}

/// The release the user dismissed, which doesn't show again.
const DISMISSED_FILE: &str = "update-dismissed";
const POLL_MS: u64 = 500;
const POLLS: u32 = 60;

impl AppState {
    /// At startup, unless Settings turns it off: a newer release shows a
    /// banner, unless it was dismissed; a failed check says nothing.
    pub(crate) fn check_for_update(self) {
        if crate::platform::WEB || !self.settings.read().check_updates {
            return;
        }
        self.look_for_update(false);
    }

    /// MAGPIEdx ▸ Check for updates…: says what it finds, even nothing.
    pub fn check_for_update_now(self) {
        self.look_for_update(true);
    }

    fn look_for_update(mut self, asked: bool) {
        let Some(platform) = AppPlatform::current() else {
            if asked {
                self.note(tr!(
                    "There are no packages of MAGPIE for this computer to update to."
                ));
            }
            return;
        };
        let Some(engine) = self.engine() else { return };
        spawn_forever(async move {
            let Ok(version) = engine.engine_version().await else {
                if asked {
                    self.warn(tr!("Couldn't tell which version this is."));
                }
                return;
            };
            if engine.check_releases(RELEASES_URL).await.is_err() {
                if asked {
                    self.warn(tr!("Couldn't reach GitHub to check for updates."));
                }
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
                if let (Some(error), true) = (&status.check_error, asked) {
                    self.warn(tr!("Couldn't check for updates: {error}", error));
                    return;
                }
                let releases = status.releases.unwrap_or_default();
                let Some(release) = newer_release(&releases, &version, platform) else {
                    if asked {
                        self.note(tr!("MAGPIE {version} is the latest version.", version));
                    }
                    return;
                };
                let dismissed = crate::platform::load_text(DISMISSED_FILE).unwrap_or_default();
                if asked || dismissed != release.tag_name {
                    let number = release.tag_name.trim_start_matches('v').to_string();
                    let asset_name = platform.asset_name(&number);
                    let asset = release.assets.iter().find(|asset| asset.name == asset_name);
                    let asset_url = asset
                        .map(|asset| asset.browser_download_url.clone())
                        .unwrap_or_default();
                    let asset_sha256 = asset
                        .and_then(|asset| asset.digest.as_deref())
                        .and_then(|digest| digest.strip_prefix("sha256:"))
                        .map(str::to_ascii_lowercase);
                    self.update.set(Some(Update {
                        version: number,
                        url: release.html_url.clone(),
                        asset_name,
                        asset_url,
                        asset_sha256,
                        progress: UpdateProgress::Offered,
                    }));
                }
                return;
            }
        });
    }

    /// Update now: downloads the package, then opens its installer.
    pub fn install_update(self) {
        let Some(update) = self.update.read().clone() else {
            return;
        };
        if matches!(update.progress, UpdateProgress::Downloading(..)) {
            return;
        }
        let set_progress = move |mut state: AppState, progress: UpdateProgress| {
            if let Some(update) = state.update.write().as_mut() {
                update.progress = progress;
            }
        };
        set_progress(self, UpdateProgress::Downloading(0, 0));
        let mut events = crate::platform::installer::download(
            update.asset_url.clone(),
            update.asset_name,
            update.asset_sha256,
        );
        spawn_forever(async move {
            while let Some(event) = events.next().await {
                match event {
                    DownloadEvent::Progress(done, total) => {
                        set_progress(self, UpdateProgress::Downloading(done, total));
                    }
                    DownloadEvent::Failed(message) => {
                        set_progress(self, UpdateProgress::Failed(message));
                        return;
                    }
                    DownloadEvent::Done(path) => {
                        match crate::platform::installer::open_installer(&path) {
                            Ok(()) => {
                                set_progress(self, UpdateProgress::Opened(path));
                                if crate::platform::installer::QUIT_TO_INSTALL {
                                    crate::platform::quit();
                                }
                            }
                            Err(message) => set_progress(self, UpdateProgress::Failed(message)),
                        }
                        return;
                    }
                }
            }
        });
    }

    pub fn dismiss_update(mut self) {
        if let Some(update) = self.update.take() {
            crate::platform::save_text(DISMISSED_FILE, &format!("v{}", update.version));
        }
    }
}

/// Megabytes, to a tenth.
fn megabytes(bytes: u64) -> String {
    // i18n: Megabytes, as "12.3 MB".
    tr!(
        "{megabytes} MB",
        megabytes = crate::i18n::decimal(bytes as f64 / 1_000_000.0, 1)
    )
}

#[component]
pub fn UpdateBanner() -> Element {
    let state = use_context::<AppState>();
    let update = state.update.read().clone();
    rsx! {
        if let Some(update) = update {
            div { class: "banner", role: "status",
                match update.progress.clone() {
                    UpdateProgress::Offered => rsx! {
                        span { {tr!("MAGPIE {version} is available.", version = update.version)} }
                        if !update.asset_url.is_empty() {
                            button {
                                class: "primary",
                                title: tr!(
                                    "Download {file} into your Downloads folder and open its installer",
                                    file = update.asset_name
                                ),
                                onclick: move |_| state.install_update(),
                                {tr!("Update now")}
                            }
                        }
                        a { href: "{update.url}", target: "_blank", rel: "noopener", {tr!("What's new")} }
                        button { class: "link", onclick: move |_| state.dismiss_update(), {tr!("Dismiss")} }
                    },
                    UpdateProgress::Downloading(done, total) => rsx! {
                        span {
                            if total > 0 {
                                {tr!(
                                    "Downloading MAGPIE {version}: {done} of {total}",
                                    version = update.version,
                                    done = megabytes(done),
                                    total = megabytes(total)
                                )}
                            } else {
                                {tr!(
                                    "Downloading MAGPIE {version}: {done}",
                                    version = update.version,
                                    done = megabytes(done)
                                )}
                            }
                        }
                        progress { max: "{total.max(1)}", value: "{done}" }
                    },
                    UpdateProgress::Opened(path) => rsx! {
                        span {
                            {tr!(
                                "MAGPIE {version}'s installer is open ({path}). Follow it, then start MAGPIE again.",
                                version = update.version,
                                path
                            )}
                        }
                        button { class: "link", onclick: move |_| state.dismiss_update(), {trc!("verb", "Close")} }
                    },
                    UpdateProgress::Failed(message) => rsx! {
                        span {
                            {tr!(
                                "Couldn't update to MAGPIE {version}: {error}",
                                version = update.version,
                                error = message
                            )}
                        }
                        button { onclick: move |_| state.install_update(), {tr!("Try again")} }
                        a { href: "{update.url}", target: "_blank", rel: "noopener", {tr!("Download it yourself")} }
                        button { class: "link", onclick: move |_| state.dismiss_update(), {tr!("Dismiss")} }
                    },
                }
            }
        }
    }
}
