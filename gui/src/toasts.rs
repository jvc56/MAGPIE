//! Messages: an error, a warning or a note opens a message box over the
//! app, one at a time, the oldest first, until it is closed (OK, Enter or
//! Escape) or what caused it is put right (its tag). The keyboard then goes
//! back where it was. A note following a word map build is no box: it
//! shows in a corner, over nothing, with the build's progress, until it is
//! closed, and the app goes on being used under it.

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
            ToastKind::Error => tr!("Error"),
            ToastKind::Warning => tr!("Warning"),
            ToastKind::Note => tr!("Note"),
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
    /// The word map build the message is about, whose progress its box
    /// shows under the text.
    pub build: Option<BuildProgress>,
}

/// A word map build a message box follows: its lexicon, when it started,
/// and once it ended, when and whether it built the word map.
#[derive(Clone, Debug, PartialEq)]
pub struct BuildProgress {
    pub lexicon: String,
    pub started_ms: f64,
    pub ended: Option<(f64, bool)>,
}

/// Seconds as a build's time says them: tenths under 10 s.
pub fn seconds_text(ms: f64) -> String {
    let seconds = (ms / 1000.0).max(0.0);
    if seconds < 10.0 {
        // i18n: {seconds} is a number of seconds, as "4.2".
        tr!("{seconds} s", seconds = crate::i18n::decimal(seconds, 1))
    } else {
        tr!("{seconds} s", seconds = crate::i18n::decimal(seconds, 0))
    }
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

    /// Shows a note about `lexicon`'s word map build, with its progress,
    /// until it is closed.
    pub(crate) fn note_wordmap_build(self, lexicon: &str, note: impl ToString) {
        let build = BuildProgress {
            lexicon: lexicon.to_string(),
            started_ms: crate::platform::now_ms(),
            ended: None,
        };
        self.push_toast(ToastKind::Note, note.to_string(), None, Some(build));
    }

    /// Marks the message following `lexicon`'s word map build as ended,
    /// having built it or not.
    pub(crate) fn end_wordmap_build_note(mut self, lexicon: &str, built: bool) {
        let following = |toast: &Toast| {
            toast
                .build
                .as_ref()
                .is_some_and(|build| build.lexicon == lexicon && build.ended.is_none())
        };
        if !self.toasts.peek().iter().any(following) {
            return;
        }
        let now = crate::platform::now_ms();
        for toast in self.toasts.write().iter_mut() {
            if following(toast) {
                if let Some(build) = toast.build.as_mut() {
                    build.ended = Some((now, built));
                }
            }
        }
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

    fn toast(self, kind: ToastKind, text: String, tag: Option<ToastTag>) {
        self.push_toast(kind, text, tag, None);
    }

    fn push_toast(
        mut self,
        kind: ToastKind,
        text: String,
        tag: Option<ToastTag>,
        build: Option<BuildProgress>,
    ) {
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
                build,
            });
        }
    }
}

/// The first message in a box over the app, the others waiting their
/// turn. The engine failing to start shows first, for as long as it lasts,
/// until its box is closed. Word map builds' notes show in a corner
/// instead, each its own, blocking nothing.
#[component]
pub fn Toasts() -> Element {
    let state = use_context::<AppState>();
    let (builds, toasts): (Vec<Toast>, Vec<Toast>) = state
        .toasts
        .read()
        .iter()
        .cloned()
        .partition(|toast| toast.build.is_some());
    let engine_error = state.engine_error.read().clone();
    let mut engine_seen = use_signal(|| None::<String>);
    let engine_error = engine_error.filter(|error| engine_seen.read().as_ref() != Some(error));
    let first = toasts.first().cloned();
    let waiting = toasts.len().saturating_sub(1);
    rsx! {
        if !builds.is_empty() {
            div { class: "build-notes",
                for toast in builds {
                    BuildNote { key: "{toast.id}", toast }
                }
            }
        }
        if let Some(error) = engine_error {
            MessageBox {
                kind: ToastKind::Error,
                title: tr!("The engine couldn't start").to_string(),
                text: error.clone(),
                progress: None,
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
                    progress: toast.build,
                    waiting,
                    onclose: move |_| state.dismiss_toast(toast.id),
                }
            }
        }
    }
}

/// A message in a box over the app: its text, the progress of the word
/// map build it is about, Copy for an error or a warning (to paste into a
/// report), and OK, which Enter and Escape press too. How many more wait
/// after it.
#[component]
fn MessageBox(
    kind: ToastKind,
    title: String,
    text: String,
    progress: Option<BuildProgress>,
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
                if let Some(progress) = progress {
                    BuildMeter { progress }
                }
                div { class: "actions",
                    if waiting > 0 {
                        span { class: "muted small message-waiting",
                            {trn!("{n} more message", "{n} more messages", waiting)}
                        }
                    }
                    if kind != ToastKind::Note {
                    button {
                        r#type: "button",
                        title: tr!("Copy the message, to paste into a report"),
                        onclick: move |_| {
                            let text = copy_text.clone();
                            spawn(async move {
                                copy_marking(text, "message", copied).await;
                            });
                        },
                        if copied.read().is_some() { {tr!("Copied ✓")} } else { {trc!("verb", "Copy")} }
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
                        {tr!("OK")}
                    }
                }
            }
        }
    }
}

/// A word map build's note in the corner: its text and the build's
/// progress, and a button that closes it (the build goes on). A status, not
/// a dialog: it takes neither the keyboard nor the pointer from the app.
#[component]
fn BuildNote(toast: Toast) -> Element {
    let state = use_context::<AppState>();
    let id = toast.id;
    rsx! {
        div {
            class: "build-note",
            role: "status",
            "aria-live": "polite",
            div { class: "build-note-head",
                p { class: "message-text", "{toast.text}" }
                button {
                    r#type: "button",
                    class: "quiet build-note-close",
                    title: tr!("Close this note; the word map goes on building"),
                    "aria-label": tr!("Close the note"),
                    onclick: move |_| state.dismiss_toast(id),
                    "✕"
                }
            }
            if let Some(progress) = toast.build {
                BuildMeter { progress }
            }
        }
    }
}

/// A word map build's progress bar, with how far it has come and how long
/// it has taken, and Stop; once it ends, how long it took.
#[component]
fn BuildMeter(progress: BuildProgress) -> Element {
    let build = progress;
    let state = use_context::<AppState>();
    // Redrawn as the time passes, while the build runs.
    let mut tick = use_signal(|| 0u32);
    use_future(move || async move {
        loop {
            crate::platform::sleep_ms(200).await;
            tick += 1;
        }
    });
    let _ = tick.read();
    let running = state
        .wordmap_build
        .read()
        .as_ref()
        .filter(|status| status.lexicon == build.lexicon && status.table != "rit")
        .map(|status| status.fraction());
    let label = tr!("Building the {lexicon} word map", lexicon = build.lexicon);
    match build.ended {
        Some((ended_ms, built)) => {
            let took = seconds_text(ended_ms - build.started_ms);
            rsx! {
                div { class: "message-build",
                    progress { max: "100", value: if built { "100" } else { "0" }, "aria-label": "{label}" }
                    span { class: "message-build-status",
                        if built { {tr!("Built in {took} ✓", took)} } else { {tr!("Stopped after {took}", took)} }
                    }
                }
            }
        }
        None => {
            let fraction = running.unwrap_or(0.0);
            let percent = (fraction * 100.0).round();
            let percent_text = crate::i18n::percent(&percent.to_string());
            let elapsed = seconds_text(crate::platform::now_ms() - build.started_ms);
            rsx! {
                div { class: "message-build",
                    progress { max: "100", value: "{percent}", "aria-label": "{label}" }
                    span { class: "message-build-status", "{percent_text} · {elapsed}" }
                    button {
                        r#type: "button",
                        title: tr!("Stop building the word map"),
                        onclick: move |_| state.cancel_wordmap(),
                        {trc!("verb", "Stop")}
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
