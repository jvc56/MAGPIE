//! The desktop app's update check (D37): GitHub's list of releases, and the
//! newest one that is newer than this app and carries this platform's
//! package, not only a newer tag (the GUI's packages are uploaded after the
//! CLI's release is published, D31).

use serde::{Deserialize, Serialize};

/// Where the app's releases are listed: the CLI's repository, whose tags the
/// app releases on (D31).
pub const RELEASES_URL: &str = "https://api.github.com/repos/jvc56/MAGPIE/releases?per_page=20";

/// One release, as GitHub's API lists it (the fields the check reads).
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub struct Release {
    pub tag_name: String,
    #[serde(default)]
    pub html_url: String,
    #[serde(default)]
    pub draft: bool,
    #[serde(default)]
    pub prerelease: bool,
    #[serde(default)]
    pub assets: Vec<ReleaseAsset>,
}

#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub struct ReleaseAsset {
    pub name: String,
    #[serde(default)]
    pub browser_download_url: String,
    /// GitHub's checksum of the file, as `sha256:<hex>`.
    #[serde(default)]
    pub digest: Option<String>,
}

/// How the engine's release check is going.
#[derive(Clone, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ReleaseCheckStatus {
    pub finished: bool,
    #[serde(default)]
    pub releases: Option<Vec<Release>>,
    #[serde(default)]
    pub check_error: Option<String>,
}

/// A platform the app is packaged for (D56).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum AppPlatform {
    LinuxX86_64,
    LinuxAarch64,
    MacOs,
    WindowsX86_64,
    WindowsAarch64,
}

impl AppPlatform {
    /// The platform this build runs on, if the app is packaged for it.
    pub fn current() -> Option<AppPlatform> {
        let arm = cfg!(target_arch = "aarch64");
        if cfg!(target_os = "macos") {
            Some(AppPlatform::MacOs)
        } else if cfg!(target_os = "windows") {
            Some(if arm {
                AppPlatform::WindowsAarch64
            } else {
                AppPlatform::WindowsX86_64
            })
        } else if cfg!(target_os = "linux") {
            Some(if arm {
                AppPlatform::LinuxAarch64
            } else {
                AppPlatform::LinuxX86_64
            })
        } else {
            None
        }
    }

    /// The release asset holding the app for this platform at `version`
    /// (D56); the release workflow names its packages so.
    pub fn asset_name(self, version: &str) -> String {
        let suffix = match self {
            AppPlatform::LinuxX86_64 => "linux-x86_64.deb",
            AppPlatform::LinuxAarch64 => "linux-aarch64.deb",
            AppPlatform::MacOs => "macos-universal.dmg",
            AppPlatform::WindowsX86_64 => "windows-x86_64-setup.exe",
            AppPlatform::WindowsAarch64 => "windows-aarch64-setup.exe",
        };
        format!("magpiedx-{version}-{suffix}")
    }
}

/// A version as MAGPIE tags it (`v0.1.5` or `0.1.5`), for comparing; `None`
/// for anything else, such as `wasm-preview-v0.1.0`.
pub fn parse_version(text: &str) -> Option<(u64, u64, u64)> {
    let text = text.strip_prefix('v').unwrap_or(text);
    let mut parts = text.split('.');
    let major = parts.next()?.parse().ok()?;
    let minor = parts.next()?.parse().ok()?;
    let patch = parts.next()?.parse().ok()?;
    parts.next().is_none().then_some((major, minor, patch))
}

/// The newest published release newer than `current` that has this
/// platform's package, if any.
pub fn newer_release<'a>(
    releases: &'a [Release],
    current: &str,
    platform: AppPlatform,
) -> Option<&'a Release> {
    let current = parse_version(current)?;
    releases
        .iter()
        .filter(|release| !release.draft && !release.prerelease)
        .filter_map(|release| Some((parse_version(&release.tag_name)?, release)))
        .filter(|(version, _)| *version > current)
        .filter(|(_, release)| {
            let version = release
                .tag_name
                .strip_prefix('v')
                .unwrap_or(&release.tag_name);
            let wanted = platform.asset_name(version);
            release.assets.iter().any(|asset| asset.name == wanted)
        })
        .max_by_key(|(version, _)| *version)
        .map(|(_, release)| release)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn release(tag: &str, assets: &[&str]) -> Release {
        Release {
            tag_name: tag.into(),
            html_url: format!("https://github.com/jvc56/MAGPIE/releases/tag/{tag}"),
            draft: false,
            prerelease: false,
            assets: assets
                .iter()
                .map(|name| ReleaseAsset {
                    name: (*name).into(),
                    browser_download_url: String::new(),
                    digest: None,
                })
                .collect(),
        }
    }

    #[test]
    fn finds_the_newest_release_with_this_platforms_package() {
        let releases = vec![
            // Newest, but its packages aren't uploaded yet.
            release("v0.3.0", &["magpie-0.3.0-linux-x86_64.tar.gz"]),
            release("v0.2.1", &["magpiedx-0.2.1-macos-universal.dmg"]),
            release("v0.2.0", &["magpiedx-0.2.0-linux-x86_64.deb"]),
            release("wasm-preview-v9.0.0", &["magpiedx-9.0.0-linux-x86_64.deb"]),
            release("v0.1.5", &["magpiedx-0.1.5-linux-x86_64.deb"]),
        ];
        let linux = newer_release(&releases, "0.1.5", AppPlatform::LinuxX86_64).unwrap();
        assert_eq!(linux.tag_name, "v0.2.0");
        let mac = newer_release(&releases, "0.1.5", AppPlatform::MacOs).unwrap();
        assert_eq!(mac.tag_name, "v0.2.1");
        assert!(newer_release(&releases, "0.2.1", AppPlatform::MacOs).is_none());
        assert!(newer_release(&releases, "0.1.5", AppPlatform::WindowsX86_64).is_none());
    }

    #[test]
    fn skips_drafts_and_prereleases() {
        let mut draft = release("v0.2.0", &["magpiedx-0.2.0-linux-x86_64.deb"]);
        draft.draft = true;
        let mut pre = release("v0.3.0", &["magpiedx-0.3.0-linux-x86_64.deb"]);
        pre.prerelease = true;
        assert!(newer_release(&[draft, pre], "0.1.5", AppPlatform::LinuxX86_64).is_none());
    }

    #[test]
    fn versions() {
        assert_eq!(parse_version("v0.1.5"), Some((0, 1, 5)));
        assert_eq!(parse_version("0.10.2"), Some((0, 10, 2)));
        assert!(parse_version("0.10.2") > parse_version("0.9.9"));
        assert_eq!(parse_version("wasm-preview-v0.1.0"), None);
        assert_eq!(parse_version("v1.2"), None);
    }
}
