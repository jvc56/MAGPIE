//! The files the app is asked to open, as a document app is: GCG files
//! named on its command line (`magpiedx game1.gcg game2.gcg`), and on macOS
//! the files the system sends (Open With, a double-click on a file of the
//! type Info.plist declares, a file dropped on the Dock icon, `open -a`),
//! as an open-documents event, when the app starts and while it runs. They
//! wait here until the app has a game shown and takes them
//! (`AppState::open_waiting_files`).

use dioxus::desktop::tao::event::Event;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Mutex;

/// The files waiting to open, full paths, in the order they came.
static WAITING: Mutex<Vec<String>> = Mutex::new(Vec::new());

/// Whether the app's own handler (`use_opened_files`) takes the system's
/// open events: until the app first renders, `launch`'s does.
static APP_LISTENING: AtomicBool = AtomicBool::new(false);

/// The GCG files named on the command line, kept to open. Called before
/// the window exists.
pub fn wait_for_arguments() {
    wait_for(gcg_arguments(std::env::args().skip(1)));
}

/// Keeps the files of an open-documents event that comes before the app
/// is there to take it: the system sends the files the app is launched
/// with before the window opens. For `Config::with_custom_event_handler`.
pub fn wait_for_launch_files<T>(event: &Event<'_, T>) {
    if APP_LISTENING.load(Ordering::Acquire) {
        return;
    }
    if let Some(paths) = opened_paths(event) {
        wait_for(paths);
    }
}

/// Calls `arrived` whenever the system sends files to open while the app
/// runs, once they wait to be taken.
pub fn use_opened_files(mut arrived: impl FnMut() + 'static) {
    dioxus::prelude::use_hook(|| APP_LISTENING.store(true, Ordering::Release));
    dioxus::desktop::use_wry_event_handler(move |event, _| {
        if let Some(paths) = opened_paths(event) {
            wait_for(paths);
            arrived();
        }
    });
}

/// Takes the files waiting to open.
pub fn take() -> Vec<String> {
    WAITING
        .lock()
        .map(|mut waiting| std::mem::take(&mut *waiting))
        .unwrap_or_default()
}

/// The files an open-documents event sends; links of other kinds aren't
/// files.
fn opened_paths<T>(event: &Event<'_, T>) -> Option<Vec<String>> {
    let Event::Opened { urls } = event else {
        return None;
    };
    Some(
        urls.iter()
            .filter_map(|url| url.to_file_path().ok())
            .map(|path| path.to_string_lossy().into_owned())
            .collect(),
    )
}

/// Keeps `paths` to open, each once, as full paths: macOS may send the
/// files named on the command line again as an open-documents event.
fn wait_for(paths: impl IntoIterator<Item = String>) {
    let Ok(mut waiting) = WAITING.lock() else {
        return;
    };
    for path in paths {
        let full = super::existing_file(&path)
            .or_else(|| {
                std::path::absolute(&path)
                    .ok()
                    .map(|full| full.to_string_lossy().into_owned())
            })
            .unwrap_or(path);
        if !waiting.contains(&full) {
            waiting.push(full);
        }
    }
}

/// The command line's arguments that name GCG files (any case of `.gcg`),
/// in order. Others (a share link, the system's own flags) aren't files to
/// open.
fn gcg_arguments(arguments: impl IntoIterator<Item = String>) -> Vec<String> {
    arguments
        .into_iter()
        .filter(|argument| !argument.starts_with('-'))
        .filter(|argument| {
            std::path::Path::new(argument)
                .extension()
                .is_some_and(|extension| extension.eq_ignore_ascii_case("gcg"))
        })
        .collect()
}

#[cfg(test)]
mod tests {
    use super::gcg_arguments;

    #[test]
    fn picks_the_gcg_files_out_of_the_arguments() {
        let arguments = [
            "game1.gcg",
            "-psn_0_12345",
            "https://magpiedx.birdtest.org/?xsg=abc",
            "/games/Round 2.GCG",
            "notes.txt",
            "gcg",
        ]
        .map(String::from);
        assert_eq!(
            gcg_arguments(arguments),
            ["game1.gcg", "/games/Round 2.GCG"]
        );
    }
}
