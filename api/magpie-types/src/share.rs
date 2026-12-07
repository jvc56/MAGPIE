//! Share links (D18, D43): a position (`xsp`) or a game (`xsg`) packed into
//! one query parameter. The engine's XS codecs make and read the token; this
//! module only finds it in a link and builds links, as
//! `wasmentry/xs-links.mjs` does.

/// The site the links the GUI makes point at (D55). A link is recognised by
/// its parameter on any host, so links to other hosts open too.
pub const SHARE_SITE: &str = "https://magpiedioxus.birdtest.org/";

/// The longest token accepted, as `wasmentry` accepts.
pub const MAX_SHARE_TOKEN: usize = 65536;

/// The shortest token a codec makes.
const MIN_SHARE_TOKEN: usize = 10;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ShareKind {
    Position,
    Game,
}

impl ShareKind {
    /// The query parameter that carries this kind's token.
    pub fn parameter(self) -> &'static str {
        match self {
            ShareKind::Position => "xsp",
            ShareKind::Game => "xsg",
        }
    }

    fn from_parameter(name: &str) -> Option<ShareKind> {
        match name {
            "xsp" => Some(ShareKind::Position),
            "xsg" => Some(ShareKind::Game),
            _ => None,
        }
    }
}

/// A share link's content: what it holds and its token.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct SharedLink {
    pub kind: ShareKind,
    pub token: String,
}

impl SharedLink {
    /// The link, on the GUI's site.
    pub fn url(&self) -> String {
        format!("{SHARE_SITE}?{}={}", self.kind.parameter(), self.token)
    }
}

/// Whether a token has a codec's alphabet and a plausible length.
pub fn valid_share_token(token: &str) -> bool {
    (MIN_SHARE_TOKEN..=MAX_SHARE_TOKEN).contains(&token.len())
        && token
            .bytes()
            .all(|byte| byte.is_ascii_alphanumeric() || byte == b'-' || byte == b'_')
}

/// The share link in a URL or query string, if it has one. More than one
/// position or game, or a damaged token, is an error to show.
pub fn read_shared_link(text: &str) -> Result<Option<SharedLink>, String> {
    let text = text.trim();
    let query = match text.split_once('?') {
        Some((_, query)) => query,
        None => text,
    };
    let query = query.split('#').next().unwrap_or_default();
    let mut found = Vec::new();
    for pair in query.split('&') {
        let (name, value) = pair.split_once('=').unwrap_or((pair, ""));
        if let Some(kind) = ShareKind::from_parameter(name) {
            found.push(SharedLink {
                kind,
                token: value.to_string(),
            });
        }
    }
    match found.len() {
        0 => Ok(None),
        1 => {
            let link = found.remove(0);
            if valid_share_token(&link.token) {
                Ok(Some(link))
            } else {
                Err("This shared link is incomplete, damaged, or too long.".into())
            }
        }
        _ => Err("Use a link containing just one position or game.".into()),
    }
}

/// Whether a letter distribution's games can be shared: the codecs know
/// English tiles only.
pub fn shareable_distribution(distribution: &str) -> bool {
    distribution == "english"
}

/// The XS profile a link of this lexicon's games is ranked by: NWL23 for the
/// North American lists, CSW24 for the rest.
pub fn share_profile(lexicon: &str) -> u32 {
    let american = ["NWL", "TWL", "OSPD", "America"]
        .iter()
        .any(|prefix| lexicon.starts_with(prefix));
    if american {
        2
    } else {
        1
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const TOKEN: &str = "AbCdEf012_-xyz";

    #[test]
    fn reads_a_link_on_any_host() {
        for text in [
            format!("https://magpie.birdtest.org/wasmentry/?xsp={TOKEN}"),
            format!("{SHARE_SITE}?xsp={TOKEN}#top"),
            format!("?lang=en&xsp={TOKEN}"),
            format!("xsp={TOKEN}"),
        ] {
            assert_eq!(
                read_shared_link(&text),
                Ok(Some(SharedLink {
                    kind: ShareKind::Position,
                    token: TOKEN.into()
                })),
                "{text}"
            );
        }
        let game = read_shared_link(&format!("https://example.com/?xsg={TOKEN}"))
            .unwrap()
            .unwrap();
        assert_eq!(game.kind, ShareKind::Game);
        assert_eq!(game.url(), format!("{SHARE_SITE}?xsg={TOKEN}"));
    }

    #[test]
    fn refuses_damaged_or_doubled_links() {
        assert_eq!(read_shared_link("https://example.com/?lang=en"), Ok(None));
        assert!(read_shared_link("?xsp=short").is_err());
        assert!(read_shared_link(&format!("?xsp={TOKEN}%20")).is_err());
        assert!(read_shared_link(&format!("?xsp={TOKEN}&xsg={TOKEN}")).is_err());
    }

    #[test]
    fn picks_the_profile_by_lexicon() {
        assert_eq!(share_profile("NWL23"), 2);
        assert_eq!(share_profile("TWL06"), 2);
        assert_eq!(share_profile("CSW24"), 1);
        assert_eq!(share_profile("CSW21"), 1);
    }
}
