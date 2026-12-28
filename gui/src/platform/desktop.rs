use crate::state::Theme;
use dioxus::desktop::tao::window::Theme as WindowTheme;
use dioxus::desktop::{Config, LogicalSize, WindowBuilder};
use dioxus::prelude::*;
use magpie_client::types::EngineConfig;
use std::path::{Path, PathBuf};

/// The themes' page backgrounds (assets/main.css), so the window never
/// flashes another color before the page paints (§6.1).
const DARK_BACKGROUND: (u8, u8, u8, u8) = (0x14, 0x16, 0x1b, 0xff);
const LIGHT_BACKGROUND: (u8, u8, u8, u8) = (0xf4, 0xf5, 0xf7, 0xff);

/// Whether the window is drawn the compatible way (Linux): through
/// XWayland on a Wayland desktop and without WebKitGTK's DMA-BUF renderer,
/// as Dioxus does by default. That renderer leaves the window blank with
/// NVIDIA's own driver, so its driver loaded means compatible; so does
/// Settings ▸ Session ▸ Compatible graphics. Otherwise the window is a
/// native Wayland one where the desktop is Wayland, drawn by the GPU: the
/// compatible way composites every frame in software, so animations, and
/// resizing, lagged, and moving to a monitor of another scale rescaled
/// the window as a picture first.
#[cfg(target_os = "linux")]
fn compatible_graphics(chosen: bool) -> bool {
    chosen || Path::new("/proc/driver/nvidia").exists()
}

pub fn launch(app: fn() -> Element) {
    super::opened_files::wait_for_arguments();
    let saved = crate::persist::load_settings();
    #[cfg(target_os = "linux")]
    let compatible = compatible_graphics(saved.compatible_graphics);
    // Set before any thread starts; a value the user set is kept.
    #[cfg(target_os = "linux")]
    if compatible && std::env::var_os("WEBKIT_DISABLE_DMABUF_RENDERER").is_none() {
        std::env::set_var("WEBKIT_DISABLE_DMABUF_RENDERER", "1");
    }
    // The saved theme, read before the window exists. Following the system
    // leaves the window's theme unset, with the dark default behind it.
    let saved_theme = saved.theme;
    let (theme, background) = match saved_theme {
        Theme::Dark => (Some(WindowTheme::Dark), DARK_BACKGROUND),
        Theme::Light => (Some(WindowTheme::Light), LIGHT_BACKGROUND),
        Theme::System => (None, DARK_BACKGROUND),
    };
    let window = WindowBuilder::new()
        .with_title("MAGPIE")
        .with_inner_size(LogicalSize::new(1440.0, 960.0))
        .with_min_inner_size(LogicalSize::new(720.0, 560.0))
        // It opens filling the screen; restored, it is 1440 by 960.
        .with_maximized(true)
        .with_theme(theme);
    let mut config = Config::new()
        .with_window(window)
        .with_background_color(background)
        .with_menu(None)
        .with_disable_context_menu(!cfg!(debug_assertions))
        .with_custom_head(styled_head(saved_theme));
    #[cfg(target_os = "linux")]
    {
        config = config.with_disable_dma_buf_on_wayland(compatible);
    }
    // The webview's own storage under the app's folder too (D45): WebView2
    // would otherwise make %LOCALAPPDATA%\magpiedx.
    if let Some(root) = root_dir() {
        config = config.with_data_directory(root.join("webview"));
    }
    // In Windows releases Dioxus loads resource 32512 from magpiedx.rc.
    // Overriding it with the GTK bitmap would lose the small icon artwork.
    #[cfg(any(target_os = "linux", debug_assertions))]
    if let Ok(icon) = dioxus::desktop::icon_from_memory(include_bytes!("../../assets/icon.png")) {
        config = config.with_icon(icon);
    }
    // The files macOS sends as the app starts, before the window is there.
    config = config.with_custom_event_handler(|event, _| {
        super::opened_files::wait_for_launch_files(event);
    });
    dioxus::LaunchBuilder::desktop()
        .with_cfg(config)
        .launch(app);
}

/// The page's head before the app first renders: the style sheet, and
/// the saved theme on the root, so the first paint is already styled (the
/// sheet the app adds loads after it).
fn styled_head(theme: Theme) -> String {
    const STYLE: &str = include_str!("../../assets/main.css");
    format!(
        "<style>{STYLE}</style><script>document.documentElement.dataset.theme = {:?};</script>",
        theme.attribute()
    )
}

/// WebKitGTK's smooth scrolling off: wheel turns that come faster than its
/// animation pile up, so a fast scroll goes on crawling after the wheel
/// stops. The setting doesn't reach every renderer (drawn natively on
/// Wayland, a fast scroll crawled again), so the page also scrolls by the
/// wheel itself, a frame's turns at once (assets/wheel.js, which
/// e2e/tests/wheel.spec.js checks). Run once, from the app's first render
/// (the webview's thread).
pub fn tune_webview() {
    #[cfg(target_os = "linux")]
    {
        use dioxus::desktop::wry::WebViewExtUnix;
        use webkit2gtk::{SettingsExt, WebViewExt};
        let view = dioxus::desktop::window().webview.webview();
        if let Some(settings) = WebViewExt::settings(&view) {
            settings.set_enable_smooth_scrolling(false);
        }
        let _ = dioxus::document::eval(WHEEL_SCRIPT);
    }
}

/// The page's own wheel scrolling (Linux).
#[cfg(target_os = "linux")]
const WHEEL_SCRIPT: &str = include_str!("../../assets/wheel.js");

/// Closes the window, which ends the app (Ctrl+Q).
/// Titles the window. On native Wayland tao draws the title bar itself, a
/// GTK header bar given the window's first title and never told of a new
/// one, so its title is set here too.
pub fn set_window_title(title: &str) {
    let window = dioxus::desktop::window();
    window.set_title(title);
    #[cfg(target_os = "linux")]
    {
        use dioxus::desktop::tao::platform::unix::WindowExtUnix;
        use gtk::prelude::*;
        let header = window
            .window
            .gtk_window()
            .titlebar()
            .and_then(|bar| bar.downcast::<gtk::Bin>().ok())
            .and_then(|bar| bar.child())
            .and_then(|child| child.downcast::<gtk::HeaderBar>().ok());
        if let Some(header) = header {
            header.set_title(Some(title));
        }
    }
}

pub fn quit() {
    dioxus::desktop::window().close();
}

/// The GUI's own folder (D45), apart from the CLI's: everything the app
/// writes goes under it.
pub(super) fn root_dir() -> Option<PathBuf> {
    #[cfg(target_os = "windows")]
    {
        std::env::var_os("LOCALAPPDATA").map(|base| PathBuf::from(base).join("MAGPIE Dioxus"))
    }
    #[cfg(target_os = "macos")]
    {
        std::env::var_os("HOME")
            .map(|home| PathBuf::from(home).join("Library/Application Support/MAGPIE"))
    }
    #[cfg(not(any(target_os = "windows", target_os = "macos")))]
    {
        let base = std::env::var_os("XDG_DATA_HOME")
            .map(PathBuf::from)
            .filter(|path| path.is_absolute())
            .or_else(|| {
                std::env::var_os("HOME").map(|home| PathBuf::from(home).join(".local/share"))
            })?;
        let root = base.join("magpiedx");
        moved_from_old_name(&base, &root);
        Some(root)
    }
}

/// Moves the folder the app used under its old name, `magpie` and
/// `-dioxus`, to `root`, once, when only the old one is there.
#[cfg(not(any(target_os = "windows", target_os = "macos")))]
fn moved_from_old_name(base: &Path, root: &Path) {
    static MOVED: std::sync::Once = std::sync::Once::new();
    MOVED.call_once(|| {
        let old = base.join(["magpie", "-dioxus"].concat());
        if old.is_dir() && !root.exists() {
            let _ = std::fs::rename(&old, root);
        }
    });
}

/// The engine's user data folder, which downloads and built tables go to.
pub(super) fn user_data_dir() -> Option<PathBuf> {
    Some(root_dir()?.join("data"))
}

/// The bytes of everything downloaded or built into the user data folder.
pub fn downloaded_data_bytes() -> u64 {
    fn folder_bytes(folder: &Path) -> u64 {
        let Ok(entries) = std::fs::read_dir(folder) else {
            return 0;
        };
        entries
            .filter_map(Result::ok)
            .map(|entry| match entry.file_type() {
                Ok(kind) if kind.is_dir() => folder_bytes(&entry.path()),
                Ok(_) => entry.metadata().map_or(0, |metadata| metadata.len()),
                Err(_) => 0,
            })
            .sum()
    }
    user_data_dir().map_or(0, |folder| folder_bytes(&folder))
}

/// Empties the user data folder: downloaded lexica and built tables (D45).
/// The data that ships with the app stays.
pub fn remove_downloaded_data() -> Result<(), String> {
    let Some(folder) = user_data_dir() else {
        return Ok(());
    };
    let Ok(entries) = std::fs::read_dir(&folder) else {
        return Ok(());
    };
    for entry in entries.filter_map(Result::ok) {
        // The user's own board layouts, which can't be downloaded again.
        if entry.file_name() == "layouts" {
            continue;
        }
        let path = entry.path();
        let removed = if entry.file_type().is_ok_and(|kind| kind.is_dir()) {
            std::fs::remove_dir_all(&path)
        } else {
            std::fs::remove_file(&path)
        };
        removed.map_err(|error| {
            tr!(
                "Couldn't remove {file}: {error}",
                file = path.display(),
                error
            )
        })?;
    }
    Ok(())
}

/// A file under the root folder, by its relative path.
pub fn load_text(name: &str) -> Option<String> {
    std::fs::read_to_string(root_dir()?.join(name)).ok()
}

/// Whether a file under the root folder holds anything.
pub fn has_text(name: &str) -> bool {
    root_dir()
        .and_then(|root| std::fs::metadata(root.join(name)).ok())
        .is_some_and(|metadata| metadata.len() > 0)
}

/// The size of a file under the root folder: 0 when there is none.
pub fn text_bytes(name: &str) -> u64 {
    root_dir()
        .and_then(|root| std::fs::metadata(root.join(name)).ok())
        .map_or(0, |metadata| metadata.len())
}

/// Removes a file under the root folder; failures are silent.
pub fn remove_text(name: &str) {
    if let Some(root) = root_dir() {
        let _ = std::fs::remove_file(root.join(name));
    }
}

/// Replaces a file under the root folder whole: written beside it, then
/// renamed over it, so a crash never leaves half a file. Failures are
/// silent; the app runs on without saving.
pub fn save_text(name: &str, text: &str) {
    let Some(path) = root_dir().map(|root| root.join(name)) else {
        return;
    };
    let Some(folder) = path.parent() else { return };
    if std::fs::create_dir_all(folder).is_err() {
        return;
    }
    let mut temporary = path.clone().into_os_string();
    temporary.push(".tmp");
    if std::fs::write(&temporary, text).is_ok() && std::fs::rename(&temporary, &path).is_err() {
        let _ = std::fs::remove_file(&temporary);
    }
}

/// Replaces a file under the root folder whole, as `save_text` does, with
/// one only you can read: its full path.
pub fn save_private_text(name: &str, text: &str) -> Result<String, String> {
    use std::io::Write;
    let path = root_dir()
        .map(|root| root.join(name))
        .ok_or(tr!("The app has no folder to keep it in."))?;
    let mut temporary = path.clone().into_os_string();
    temporary.push(".tmp");
    // A leftover would keep the permissions it had.
    let _ = std::fs::remove_file(&temporary);
    let written = (|| {
        if let Some(folder) = path.parent() {
            std::fs::create_dir_all(folder)?;
        }
        let mut options = std::fs::OpenOptions::new();
        options.write(true).create_new(true);
        #[cfg(unix)]
        {
            use std::os::unix::fs::OpenOptionsExt;
            options.mode(0o600);
        }
        options.open(&temporary)?.write_all(text.as_bytes())?;
        std::fs::rename(&temporary, &path)
    })();
    written.map_err(|error: std::io::Error| {
        let _ = std::fs::remove_file(&temporary);
        tr!(
            "Couldn't save {path}: {error}",
            path = path.display(),
            error
        )
    })?;
    Ok(path.to_string_lossy().into_owned())
}

/// A store's records (saved analysis, D45): the files of its folder under
/// the root folder. Each record's text carries its own key.
pub async fn load_records(store: &str) -> Vec<String> {
    let Some(folder) = root_dir().map(|root| root.join(store)) else {
        return Vec::new();
    };
    let Ok(entries) = std::fs::read_dir(folder) else {
        return Vec::new();
    };
    entries
        .filter_map(Result::ok)
        .filter(|entry| {
            entry
                .path()
                .extension()
                .is_some_and(|extension| extension == "json")
        })
        .filter_map(|entry| std::fs::read_to_string(entry.path()).ok())
        .collect()
}

/// The file a record is kept in: named for its key by FNV-1a, a stable
/// name for any key.
fn record_file(store: &str, key: &str) -> String {
    let hash = key.bytes().fold(0xcbf2_9ce4_8422_2325_u64, |hash, byte| {
        (hash ^ u64::from(byte)).wrapping_mul(0x0100_0000_01b3)
    });
    format!("{store}/{hash:016x}.json")
}

/// Saves a record in its store, as a file named for its key.
pub fn save_record(store: &str, key: &str, text: &str) {
    save_text(&record_file(store, key), text);
}

/// Reads one record of a store, by its key, as it is needed.
pub fn load_record(store: &str, key: &str) -> Option<String> {
    load_text(&record_file(store, key))
}

/// Removes a store and all its records; failures are silent.
pub fn remove_store(store: &str) {
    if let Some(root) = root_dir() {
        let _ = std::fs::remove_dir_all(root.join(store));
    }
}

/// Whether a store's records are read one at a time as they are needed
/// (`load_record`), rather than all at once (`load_records`).
pub const RECORDS_ON_DEMAND: bool = true;

/// The data that ships with the app, read-only.
fn installed_data_dir() -> Option<PathBuf> {
    let executable = std::env::current_exe().ok()?;
    let folder = executable.parent()?;
    [
        folder.join("data"),
        folder.join("../Resources/data"),
        folder.join("../share/magpiedx/data"),
        // The .deb's /usr/lib/magpiedx/magpiedx.
        folder.join("../../share/magpiedx/data"),
    ]
    .into_iter()
    .find(|path| path.is_dir())
}

/// Never a phone or tablet.
pub fn mobile_device() -> bool {
    false
}

/// The engine's data folders: `MAGPIE_DATA` (a list, for development), or
/// the user's then the installed data (§7.1), then, in a build from the
/// repository, its `data/`.
pub fn engine_config() -> EngineConfig {
    let separator = if cfg!(windows) { ';' } else { ':' };
    let mut paths: Vec<String> = Vec::new();
    if let Ok(list) = std::env::var("MAGPIE_DATA") {
        paths.extend(
            list.split(separator)
                .filter(|path| !path.is_empty())
                .map(String::from),
        );
    } else {
        if let Some(user) = user_data_dir() {
            paths.push(user.to_string_lossy().into_owned());
        }
        if let Some(installed) = installed_data_dir() {
            paths.push(installed.to_string_lossy().into_owned());
        }
        let repository = Path::new(env!("CARGO_MANIFEST_DIR")).join("../data");
        if repository.is_dir() {
            paths.push(repository.to_string_lossy().into_owned());
        }
    }
    magpie_client::desktop_config(paths)
}

/// Asks where to save a text file, with `name` suggested, and saves it
/// there: the file's path, or `None` when the user cancels.
pub async fn save_text_file(
    name: &str,
    extension: &str,
    contents: String,
) -> Result<Option<String>, String> {
    let mut chooser = rfd::AsyncFileDialog::new()
        .set_file_name(name)
        .add_filter(extension.to_uppercase(), &[extension]);
    // The folder saved to last, if it is still there.
    if let Some(folder) = load_text(LAST_SAVE_FOLDER)
        .map(|text| PathBuf::from(text.trim()))
        .filter(|folder| folder.is_dir())
    {
        chooser = chooser.set_directory(folder);
    }
    let Some(handle) = chooser.save_file().await else {
        return Ok(None);
    };
    std::fs::write(handle.path(), contents).map_err(|error| {
        tr!(
            "Couldn't save {file}: {error}",
            file = handle.path().display(),
            error
        )
    })?;
    if let Some(folder) = handle.path().parent() {
        save_text(LAST_SAVE_FOLDER, &folder.to_string_lossy());
    }
    Ok(Some(handle.path().to_string_lossy().to_string()))
}

/// Writes a text file saved before over again: beside it first, then
/// renamed over it, so a full disk or a crash never leaves the user's file
/// empty or cut short.
pub fn write_text_file(path: &str, contents: &str) -> Result<(), String> {
    let mut temporary = std::ffi::OsString::from(path);
    temporary.push(".magpiedx-saving");
    let written =
        std::fs::write(&temporary, contents).and_then(|()| std::fs::rename(&temporary, path));
    written.map_err(|error| {
        let _ = std::fs::remove_file(&temporary);
        tr!("Couldn't save {file}: {error}", file = path, error)
    })
}

/// A file's text, by its path; `None` when it can't be read.
pub fn read_file(path: &str) -> Option<String> {
    std::fs::read_to_string(path).ok()
}

/// The full paths of a folder's files with `extension` (any case), in name
/// order; none when it can't be read.
pub fn folder_files(folder: &str, extension: &str) -> Vec<String> {
    let Ok(entries) = std::fs::read_dir(folder) else {
        return Vec::new();
    };
    let mut files: Vec<String> = entries
        .filter_map(Result::ok)
        .map(|entry| entry.path())
        .filter(|path| path.is_file())
        .filter(|path| {
            path.extension()
                .is_some_and(|each| each.to_string_lossy().eq_ignore_ascii_case(extension))
        })
        .map(|path| path.to_string_lossy().to_string())
        .collect();
    files.sort();
    files
}

/// When the file at `path` was made, in milliseconds since the Unix epoch:
/// its last change where the file system keeps no creation time.
pub fn file_created_ms(path: &str) -> Option<f64> {
    let metadata = std::fs::metadata(path).ok()?;
    let time = metadata.created().or_else(|_| metadata.modified()).ok()?;
    let since = time.duration_since(std::time::UNIX_EPOCH).ok()?;
    Some(since.as_secs_f64() * 1000.0)
}

/// When the file at `path` was last changed, in milliseconds since the Unix
/// epoch.
pub fn file_modified_ms(path: &str) -> Option<f64> {
    let time = std::fs::metadata(path).ok()?.modified().ok()?;
    let since = time.duration_since(std::time::UNIX_EPOCH).ok()?;
    Some(since.as_secs_f64() * 1000.0)
}

/// The full path of the file at `path`, when there is a file there.
pub fn existing_file(path: &str) -> Option<String> {
    let path = std::path::Path::new(path);
    if !path.is_file() {
        return None;
    }
    // Not canonicalize, whose Windows paths start \\?\, unlike those
    // folder_files lists, so the same file would compare unequal.
    let full = std::path::absolute(path).ok()?;
    Some(full.to_string_lossy().to_string())
}

/// Where the folder files were last saved to is kept, under the root.
const LAST_SAVE_FOLDER: &str = "last-save-folder.txt";

/// The system's languages, in its order of preference ("fr-FR", "en-US"):
/// on macOS the app's own, where System Settings gives it one.
/// `MAGPIEDX_LANGUAGE` puts one first, for trying a language out.
pub fn system_languages() -> Vec<String> {
    let mut languages: Vec<String> = std::env::var("MAGPIEDX_LANGUAGE").into_iter().collect();
    languages.extend(sys_locale::get_locales());
    languages
}

/// The time, in milliseconds since the Unix epoch.
pub fn now_ms() -> f64 {
    std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map_or(0.0, |since| since.as_secs_f64() * 1000.0)
}

/// A random value, for deals and sims (the OS seeds the hasher).
pub fn random_seed() -> u32 {
    use std::hash::{BuildHasher, Hasher};
    let mut hasher = std::collections::hash_map::RandomState::new().build_hasher();
    if let Ok(now) = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH) {
        hasher.write_u128(now.as_nanos());
    }
    hasher.finish() as u32
}

#[cfg(all(test, target_os = "linux"))]
mod tests {
    use super::*;

    #[test]
    fn records_round_trip_through_their_folder() {
        let root = std::env::temp_dir().join(format!("magpiedx-test-{}", std::process::id()));
        std::env::set_var("XDG_DATA_HOME", &root);
        save_record("analysis", "first|key", "{\"one\":1}");
        save_record("analysis", "second|key", "{\"two\":2}");
        save_record("analysis", "first|key", "{\"one\":11}");
        let mut records = block_on(load_records("analysis"));
        records.sort();
        assert_eq!(records, ["{\"one\":11}", "{\"two\":2}"]);
        let _ = std::fs::remove_dir_all(root);
    }

    /// Runs a future that never waits.
    fn block_on<T>(future: impl std::future::Future<Output = T>) -> T {
        let waker = std::task::Waker::noop();
        let mut context = std::task::Context::from_waker(waker);
        let mut future = std::pin::pin!(future);
        loop {
            if let std::task::Poll::Ready(value) = future.as_mut().poll(&mut context) {
                return value;
            }
        }
    }
}

/// A share link the app was started with (`magpiedx <link>`), as an
/// operating system passes a link it opens with the app.
pub fn startup_link() -> Option<String> {
    std::env::args()
        .skip(1)
        .find(|argument| argument.contains("xsp=") || argument.contains("xsg="))
}

/// Nothing to forget: the arguments stay, but only startup reads them.
pub fn forget_startup_link() {}
