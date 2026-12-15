//! Messages: an error, a warning or a note opens a message box over the
//! app, one at a time, the oldest first, until it is closed (OK, Enter or
//! Escape) or what caused it is put right (its tag). The keyboard then goes
//! back where it was.

use crate::state::AppState;
use dioxus::prelude::*;
use std::sync::atomic::{AtomicU64, Ordering};

/// Keeps what had the keyboard when the first message box opened, and
/// gives it back when the last one closes.
const REMEMBER_FOCUS: &str = r#"
const active = document.activeElement;
if (active && active !== document.body && !active.closest('.message-box')) {
  window.magpieMessageFocus = active;
}
"#;
/// Waits a few frames for the box to go (the app draws its closing after
/// this runs); another box opening in its place keeps the focus to give.
const RESTORE_FOCUS: &str = r#"
(function restore(tries) {
  if (document.querySelector('.message-box')) {
    if (tries < 10) requestAnimationFrame(() => restore(tries + 1));
    return;
  }
  const element = window.magpieMessageFocus;
  window.magpieMessageFocus = null;
  if (element && element.isConnected) element.focus({preventScroll: true});
})(0);
"#;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ToastKind {
    Error,
    Warning,
    Note,
}

impl ToastKind {
    fn class(self) -> &'static str {
        match self {
            ToastKind::Error => "dialog message-box error",
            ToastKind::Warning => "dialog message-box warning",
            ToastKind::Note => "dialog message-box note",
        }
    }

    fn heading(self) -> &'static str {
        match self {
            ToastKind::Error => "Error",
            ToastKind::Warning => "Warning",
            ToastKind::Note => "Note",
        }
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

    /// Shows a warning, until it is closed.
    pub(crate) fn warn(self, warning: impl ToString) {
        self.toast(ToastKind::Warning, warning.to_string(), None);
    }

    /// Shows a note, until it is closed.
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
        }
    }
}

/// The first message in a box over the app, the others waiting their
/// turn. The engine failing to start shows first, for as long as it lasts,
/// until its box is closed.
#[component]
pub fn Toasts() -> Element {
    let state = use_context::<AppState>();
    let toasts = state.toasts.read().clone();
    let engine_error = state.engine_error.read().clone();
    let mut engine_seen = use_signal(|| None::<String>);
    let engine_error = engine_error.filter(|error| engine_seen.read().as_ref() != Some(error));
    let first = toasts.first().cloned();
    let waiting = toasts.len().saturating_sub(1);
    rsx! {
        if let Some(error) = engine_error {
            MessageBox {
                kind: ToastKind::Error,
                title: "The engine couldn't start".to_string(),
                text: error.clone(),
                waiting: 0,
                onclose: move |_| engine_seen.set(Some(error.clone())),
            }
        } else {
            // Keyed, so each message's box is its own, and takes focus.
            for toast in first {
                MessageBox {
                    key: "{toast.id}",
                    kind: toast.kind,
                    title: String::new(),
                    text: toast.text,
                    waiting,
                    onclose: move |_| state.dismiss_toast(toast.id),
                }
            }
        }
    }
}

/// A message in a box over the app: its text, Copy for an error or a
/// warning (to paste into a report), and OK, which Enter and Escape press
/// too. How many more wait after it.
#[component]
fn MessageBox(
    kind: ToastKind,
    title: String,
    text: String,
    waiting: usize,
    onclose: EventHandler<()>,
) -> Element {
    let copied = use_signal(|| None::<&'static str>);
    let heading = if title.is_empty() {
        kind.heading().to_string()
    } else {
        title.clone()
    };
    let close = move || {
        onclose.call(());
        document::eval(RESTORE_FOCUS);
    };
    let copy_text = if title.is_empty() {
        text.clone()
    } else {
        format!("{title}: {text}")
    };
    rsx! {
        div {
            class: "scrim message-scrim",
            onclick: move |_| close(),
            div {
                class: kind.class(),
                role: "alertdialog",
                "aria-modal": "true",
                "aria-label": "{heading}",
                onclick: move |event| event.stop_propagation(),
                onkeydown: move |event| {
                    if matches!(event.key(), Key::Escape | Key::Enter) {
                        event.prevent_default();
                        event.stop_propagation();
                        close();
                    }
                },
                h2 { "{heading}" }
                p { class: "message-text", "{text}" }
                div { class: "actions",
                    if waiting > 0 {
                        span { class: "muted small message-waiting",
                            if waiting == 1 { "1 more message" } else { "{waiting} more messages" }
                        }
                    }
                    if kind != ToastKind::Note {
                    button {
                        r#type: "button",
                        title: "Copy the message, to paste into a report",
                        onclick: move |_| {
                            let text = copy_text.clone();
                            spawn(async move {
                                copy_marking(text, "message", copied).await;
                            });
                        },
                        if copied.read().is_some() { "Copied ✓" } else { "Copy" }
                    }
                    }
                    button {
                        r#type: "button",
                        class: "primary",
                        onmounted: move |element| async move {
                            document::eval(REMEMBER_FOCUS);
                            let _ = element.data().set_focus(true).await;
                        },
                        onclick: move |_| close(),
                        "OK"
                    }
                }
            }
        }
    }
}

/// Copies `text`, and on success marks `what` as copied in `copied` for a
/// moment: the button that copied says so itself, with no note.
pub(crate) async fn copy_marking(
    text: String,
    what: &'static str,
    mut copied: Signal<Option<&'static str>>,
) -> bool {
    if !crate::platform::copy_text(text).await {
        return false;
    }
    copied.set(Some(what));
    crate::platform::sleep_ms(1500).await;
    if *copied.peek() == Some(what) {
        copied.set(None);
    }
    true
}
