//! Messages as toasts: cards stacked in the window's corner. An error stays
//! until it is closed, or until what caused it is put right (a toast's
//! tag); a warning or a note goes after a while.

use crate::state::AppState;
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use std::sync::atomic::{AtomicU64, Ordering};

/// How long a warning or a note stays, in milliseconds.
const FADE_MS: u64 = 10_000;
/// The most toasts shown at once: past it, the oldest goes.
const MOST_TOASTS: usize = 4;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ToastKind {
    Error,
    Warning,
    Note,
}

impl ToastKind {
    fn class(self) -> &'static str {
        match self {
            ToastKind::Error => "toast error",
            ToastKind::Warning => "toast warning",
            ToastKind::Note => "toast note",
        }
    }

    fn fades(self) -> bool {
        self != ToastKind::Error
    }
}

/// What an error was about, so putting it right takes its toast away: a
/// move typed that isn't one goes once a move is listed or committed.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ToastTag {
    TypedMove,
}

#[derive(Clone, Debug, PartialEq)]
pub struct Toast {
    pub id: u64,
    pub kind: ToastKind,
    pub text: String,
    pub tag: Option<ToastTag>,
}

static NEXT_TOAST: AtomicU64 = AtomicU64::new(1);

impl AppState {
    /// Shows an error, until it is closed.
    pub(crate) fn report(self, error: impl ToString) {
        self.toast(ToastKind::Error, error.to_string(), None);
    }

    /// Shows an error about `tag`, until it is closed or put right.
    pub(crate) fn report_about(self, tag: ToastTag, error: impl ToString) {
        self.toast(ToastKind::Error, error.to_string(), Some(tag));
    }

    /// Shows a warning for a while.
    pub(crate) fn warn(self, warning: impl ToString) {
        self.toast(ToastKind::Warning, warning.to_string(), None);
    }

    /// Shows a note for a while.
    pub(crate) fn note(self, note: impl ToString) {
        self.toast(ToastKind::Note, note.to_string(), None);
    }

    /// Takes away the errors about `tag`, now put right.
    pub(crate) fn put_right(mut self, tag: ToastTag) {
        if self
            .toasts
            .peek()
            .iter()
            .any(|toast| toast.tag == Some(tag))
        {
            self.toasts.write().retain(|toast| toast.tag != Some(tag));
        }
    }

    pub(crate) fn dismiss_toast(mut self, id: u64) {
        self.toasts.write().retain(|toast| toast.id != id);
    }

    fn toast(mut self, kind: ToastKind, text: String, tag: Option<ToastTag>) {
        let text = text.trim().to_string();
        if text.is_empty() {
            return;
        }
        let id = NEXT_TOAST.fetch_add(1, Ordering::Relaxed);
        {
            let mut toasts = self.toasts.write();
            // The same message again replaces the one shown.
            toasts.retain(|toast| !(toast.kind == kind && toast.text == text));
            toasts.push(Toast {
                id,
                kind,
                text,
                tag,
            });
            while toasts.len() > MOST_TOASTS {
                toasts.remove(0);
            }
        }
        if kind.fades() {
            spawn_forever(async move {
                crate::platform::sleep_ms(FADE_MS).await;
                self.dismiss_toast(id);
            });
        }
    }
}

/// The toasts, newest at the foot, over the window's lower right corner.
/// The engine failing to start shows first, for as long as it lasts.
#[component]
pub fn Toasts() -> Element {
    let state = use_context::<AppState>();
    let toasts = state.toasts.read().clone();
    let engine_error = state.engine_error.read().clone();
    if toasts.is_empty() && engine_error.is_none() {
        return rsx! {};
    }
    rsx! {
        section { class: "toasts", "aria-label": "Messages",
            if let Some(error) = engine_error {
                ToastCard {
                    kind: ToastKind::Error,
                    title: "The engine couldn't start".to_string(),
                    text: error,
                    id: None,
                }
            }
            for toast in toasts {
                ToastCard {
                    key: "{toast.id}",
                    kind: toast.kind,
                    title: String::new(),
                    text: toast.text,
                    id: Some(toast.id),
                }
            }
        }
    }
}

/// One toast: its message, Copy for an error (to paste into a report), and
/// Close.
#[component]
fn ToastCard(kind: ToastKind, title: String, text: String, id: Option<u64>) -> Element {
    let state = use_context::<AppState>();
    let mut copied = use_signal(|| false);
    let role = if kind == ToastKind::Error {
        "alert"
    } else {
        "status"
    };
    rsx! {
        div { class: kind.class(), role,
            div { class: "toast-text",
                if !title.is_empty() {
                    strong { "{title}" }
                }
                span { "{text}" }
            }
            div { class: "toast-actions",
                if kind == ToastKind::Error {
                    button {
                        r#type: "button",
                        class: "link",
                        title: "Copy the message, to paste into a report",
                        onclick: {
                            let text = if title.is_empty() { text.clone() } else { format!("{title}: {text}") };
                            move |_| {
                                let text = text.clone();
                                spawn(async move {
                                    if crate::platform::copy_text(text).await {
                                        copied.set(true);
                                    }
                                });
                            }
                        },
                        if *copied.read() { "Copied" } else { "Copy" }
                    }
                }
                if let Some(id) = id {
                    button {
                        r#type: "button",
                        class: "toast-close",
                        "aria-label": "Close",
                        title: "Close",
                        onclick: move |_| state.dismiss_toast(id),
                        "×"
                    }
                }
            }
        }
    }
}
