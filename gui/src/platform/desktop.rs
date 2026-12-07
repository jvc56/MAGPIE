use dioxus::desktop::{Config, LogicalSize, WindowBuilder};
use dioxus::prelude::*;
use magpie_client::types::EngineConfig;
use std::path::{Path, PathBuf};

const BACKGROUND: (u8, u8, u8, u8) = (0x14, 0x16, 0x1b, 0xff);

pub fn launch(app: fn() -> Element) {
    let window = WindowBuilder::new()
        .with_title("MAGPIE")
        .with_inner_size(LogicalSize::new(1440.0, 960.0))
        .with_min_inner_size(LogicalSize::new(720.0, 560.0))
        .with_theme(Some(dioxus::desktop::tao::window::Theme::Dark));
    let config = Config::new()
        .with_window(window)
        .with_background_color(BACKGROUND)
        .with_menu(None)
        .with_disable_context_menu(!cfg!(debug_assertions));
    dioxus::LaunchBuilder::desktop()
        .with_cfg(config)
        .launch(app);
}

/// The GUI's own data folder (D45), which downloads and built tables go to.
fn user_data_dir() -> Option<PathBuf> {
    #[cfg(target_os = "windows")]
    {
        std::env::var_os("LOCALAPPDATA")
            .map(|base| PathBuf::from(base).join("MAGPIE Dioxus").join("data"))
    }
    #[cfg(target_os = "macos")]
    {
        std::env::var_os("HOME").map(|home| {
            PathBuf::from(home)
                .join("Library/Application Support/MAGPIE")
                .join("data")
        })
    }
    #[cfg(not(any(target_os = "windows", target_os = "macos")))]
    {
        let base = std::env::var_os("XDG_DATA_HOME")
            .map(PathBuf::from)
            .filter(|path| path.is_absolute())
            .or_else(|| {
                std::env::var_os("HOME").map(|home| PathBuf::from(home).join(".local/share"))
            })?;
        Some(base.join("magpie-dioxus").join("data"))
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
