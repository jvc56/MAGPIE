//! The page's lifecycle (D28): a hidden tab can pause analysis, a frozen
//! one says so when it comes back, and the screen stays awake while
//! analysis runs. Desktop webviews report the same events when the window
//! is minimized, but only the web acts on them.

use crate::state::AppState;
use dioxus::prelude::*;
use serde::Deserialize;

#[derive(Deserialize)]
#[serde(tag = "event", rename_all = "camelCase")]
enum PageEvent {
    /// Sent once: whether this looks like a phone (a coarse pointer and a
    /// small screen), which decides the hidden-tab default.
    Device {
        phone: bool,
    },
    Hidden,
    Visible,
    /// The browser froze the tab (Chrome's Energy Saver, or a phone's tab
    /// management) and then let it run again.
    Resumed,
}

const PAGE_EVENTS: &str = r#"
dioxus.send({event: "device", phone: matchMedia("(pointer: coarse)").matches && Math.min(screen.width, screen.height) < 600});
document.addEventListener("visibilitychange", () => {
    dioxus.send({event: document.hidden ? "hidden" : "visible"});
});
document.addEventListener("resume", () => dioxus.send({event: "resumed"}));
await new Promise(() => {});
"#;

/// Follows the page's events for the app's life.
pub fn run(mut state: AppState) {
    spawn(async move {
        let mut events = document::eval(PAGE_EVENTS);
        while let Ok(event) = events.recv::<PageEvent>().await {
            match event {
                PageEvent::Device { phone } => state.phone.set(phone),
                PageEvent::Hidden => {
                    if crate::platform::WEB && state.pause_when_hidden() {
                        state.pause_for_hidden_tab();
                    }
                }
                PageEvent::Visible => state.resume_after_hidden_tab(),
                PageEvent::Resumed => {
                    if crate::platform::WEB {
                        state.message.set(Some(
                            "The browser paused this tab while it was hidden. Analysis carries on from where it was.".into(),
                        ));
                    }
                }
            }
        }
    });
}

const WAKE_LOCK: &str = r#"
let lock = null;
let wanted = false;
const take = async () => {
    if (!wanted || lock || document.hidden || !navigator.wakeLock) return;
    try {
        lock = await navigator.wakeLock.request("screen");
        lock.addEventListener("release", () => { lock = null; });
    } catch (error) {}
};
// The browser drops the lock when the tab is hidden; take it back on return.
document.addEventListener("visibilitychange", take);
while (true) {
    wanted = await dioxus.recv();
    if (wanted) { await take(); } else if (lock) { await lock.release(); lock = null; }
}
"#;

/// Keeps the screen awake while analysis runs (web; the screen-wake API is
/// absent from desktop webviews, which then do nothing).
pub fn keep_awake(state: AppState) {
    let eval = use_hook(|| document::eval(WAKE_LOCK));
    use_effect(move || {
        let running = state.sim.read().running && !state.sim.read().paused;
        let _ = eval.send(running);
    });
}
