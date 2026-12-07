use crate::state::Theme;
use dioxus::desktop::tao::window::Theme as WindowTheme;
use dioxus::desktop::{Config, LogicalSize, WindowBuilder};
use dioxus::prelude::*;
use magpie_client::types::EngineConfig;
use std::path::{Path, PathBuf};

/// The themes' page backgrounds (assets/main.css), so the window never
/// flashes another colour before the page paints (§6.1).
const DARK_BACKGROUND: (u8, u8, u8, u8) = (0x14, 0x16, 0x1b, 0xff);
const LIGHT_BACKGROUND: (u8, u8, u8, u8) = (0xf4, 0xf5, 0xf7, 0xff);

pub fn launch(app: fn() -> Element) {
    // The saved theme, read before the window exists. Following the system
    // leaves the window's theme unset, with the dark default behind it.
    let (theme, background) = match crate::persist::load_settings().theme {
        Theme::Dark => (Some(WindowTheme::Dark), DARK_BACKGROUND),
        Theme::Light => (Some(WindowTheme::Light), LIGHT_BACKGROUND),
        Theme::System => (None, DARK_BACKGROUND),
    };
    let window = WindowBuilder::new()
        .with_title("MAGPIE")
        .with_inner_size(LogicalSize::new(1440.0, 960.0))
        .with_min_inner_size(LogicalSize::new(720.0, 560.0))
        .with_theme(theme);
    let config = Config::new()
        .with_window(window)
        .with_background_color(background)
        .with_menu(None)
        .with_disable_context_menu(!cfg!(debug_assertions));
    dioxus::LaunchBuilder::desktop()
        .with_cfg(config)
        .launch(app);
}

/// The GUI's own folder (D45), apart from the CLI's: everything the app
/// writes goes under it.
fn root_dir() -> Option<PathBuf> {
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
        Some(base.join("magpie-dioxus"))
    }
}

/// The engine's user data folder, which downloads and built tables go to.
fn user_data_dir() -> Option<PathBuf> {
    Some(root_dir()?.join("data"))
}

/// A file under the root folder, by its relative path.
pub fn load_text(name: &str) -> Option<String> {
    std::fs::read_to_string(root_dir()?.join(name)).ok()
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

/// The data that ships with the app, read-only.
fn installed_data_dir() -> Option<PathBuf> {
    let executable = std::env::current_exe().ok()?;
    let folder = executable.parent()?;
    [
        folder.join("data"),
        folder.join("../Resources/data"),
        folder.join("../share/magpie-dioxus/data"),
    ]
    .into_iter()
    .find(|path| path.is_dir())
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
/// there. `Ok(false)` when the user cancels.
pub async fn save_text_file(name: &str, extension: &str, contents: String) -> Result<bool, String> {
    let Some(handle) = rfd::AsyncFileDialog::new()
        .set_file_name(name)
        .add_filter(extension.to_uppercase(), &[extension])
        .save_file()
        .await
    else {
        return Ok(false);
    };
    std::fs::write(handle.path(), contents)
        .map(|()| true)
        .map_err(|error| format!("Couldn't save {}: {error}", handle.path().display()))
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
