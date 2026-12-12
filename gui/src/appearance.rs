//! Appearance choices beyond the theme: colors of your own, and how tiles
//! are drawn. The accent color replaces the theme's `--accent` (and
//! `--accent-text`, black or white, whichever reads better on it). The
//! players' colors replace `--owner-0` and `--owner-1`, which their tiles'
//! fills and their score boxes are tints of. The tiles' colors replace
//! `--tile`, `--tile-text` (and `--tile-value`), `--blank-text`, and
//! `--tile-border`, which has none until one is chosen. A tile style is a
//! class on the app that swaps the tile variables; how blanks look, and
//! the tiles' sizes, are classes and variables on it too.

use serde::{Deserialize, Serialize};
use std::collections::BTreeMap;

/// A part of the app that can have a color of its own.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ColorSlot {
    /// The accent everywhere: outlines, the tab shown, buttons, links.
    Accent,
    /// Each player's color: their score box, their tiles in an endgame line
    /// or a threat, and Who played each tile's marks.
    Player1,
    Player2,
    /// The tiles' face, their letters (and values), their border, and the
    /// letters of blanks on the board.
    Tile,
    TileText,
    TileBorder,
    Blank,
}

impl ColorSlot {
    pub const ALL: [ColorSlot; 7] = [
        ColorSlot::Accent,
        ColorSlot::Player1,
        ColorSlot::Player2,
        ColorSlot::Tile,
        ColorSlot::TileText,
        ColorSlot::TileBorder,
        ColorSlot::Blank,
    ];
    /// Those under Colors, and those under Tiles.
    pub const APP: [ColorSlot; 3] = [ColorSlot::Accent, ColorSlot::Player1, ColorSlot::Player2];
    pub const TILES: [ColorSlot; 4] = [
        ColorSlot::Tile,
        ColorSlot::TileText,
        ColorSlot::TileBorder,
        ColorSlot::Blank,
    ];

    /// Its key in `Settings::colors`.
    pub fn key(self) -> &'static str {
        match self {
            ColorSlot::Accent => "accent",
            ColorSlot::Player1 => "player1",
            ColorSlot::Player2 => "player2",
            ColorSlot::Tile => "tile",
            ColorSlot::TileText => "tileText",
            ColorSlot::TileBorder => "tileBorder",
            ColorSlot::Blank => "blank",
        }
    }

    pub fn label(self) -> &'static str {
        match self {
            ColorSlot::Accent => "Accent",
            ColorSlot::Player1 => "Player 1",
            ColorSlot::Player2 => "Player 2",
            ColorSlot::Tile => "Tile",
            ColorSlot::TileText => "Tile letters",
            ColorSlot::TileBorder => "Tile border",
            ColorSlot::Blank => "Blank letters",
        }
    }

    pub fn about(self) -> &'static str {
        match self {
            ColorSlot::Accent => {
                "The color of outlines, the tab shown, the selected row, buttons and links throughout the app"
            }
            ColorSlot::Player1 | ColorSlot::Player2 => {
                "This player's color: their score box, their tiles in an endgame line or a threat, and the marks of Who played each tile"
            }
            ColorSlot::Tile => "The face of the tiles, on the board and the rack",
            ColorSlot::TileText => "The tiles' letters and values",
            ColorSlot::TileBorder => "A border around each tile; none at first",
            ColorSlot::Blank => "The letter of a blank on the board",
        }
    }

    /// The theme's own color, shown in the picker until one is chosen.
    pub fn theme_default(self, light: bool) -> &'static str {
        match self {
            ColorSlot::Player1 => PLAYER_COLORS[0],
            ColorSlot::Player2 => PLAYER_COLORS[1],
            ColorSlot::Tile => "#efe3c8",
            ColorSlot::TileText => "#14110c",
            ColorSlot::TileBorder => "#000000",
            ColorSlot::Blank => "#b4441a",
            ColorSlot::Accent if light => "#1f5fbf",
            ColorSlot::Accent => "#4f8fea",
        }
    }

    /// Whether it has no color until one is chosen (the tile border).
    pub fn none_by_default(self) -> bool {
        self == ColorSlot::TileBorder
    }

    /// The variables a color chosen for it sets (but the accent's).
    fn variables(self) -> &'static [&'static str] {
        match self {
            ColorSlot::Accent => &[],
            ColorSlot::Player1 => &["--owner-0"],
            ColorSlot::Player2 => &["--owner-1"],
            ColorSlot::Tile => &["--tile"],
            ColorSlot::TileText => &["--tile-text", "--tile-value"],
            ColorSlot::TileBorder => &["--tile-border"],
            ColorSlot::Blank => &["--blank-text"],
        }
    }
}

/// The players' colors until others are chosen, as `main.css` has them:
/// blue for the first, green for the second.
pub const PLAYER_COLORS: [&str; 2] = ["#5b9bd5", "#3fa96b"];

/// How tiles are drawn, on the board and the rack.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum TileStyle {
    /// Raised, with a sheen: the look the app has always had.
    #[default]
    Raised,
    /// Styles since dropped are flat.
    #[serde(alias = "outlined", alias = "highContrast")]
    Flat,
}

impl TileStyle {
    pub const ALL: [TileStyle; 2] = [TileStyle::Raised, TileStyle::Flat];

    /// The class it gives the app.
    pub fn attribute(self) -> &'static str {
        match self {
            TileStyle::Raised => "raised",
            TileStyle::Flat => "flat",
        }
    }

    pub fn label(self) -> &'static str {
        match self {
            TileStyle::Raised => "Raised",
            TileStyle::Flat => "Flat",
        }
    }
}

/// How a blank on the board is marked, beyond its color.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum BlankMark {
    #[default]
    None,
    /// Its letter in a square.
    Box,
    /// Its letter in a circle.
    Circle,
}

impl BlankMark {
    pub const ALL: [BlankMark; 3] = [BlankMark::None, BlankMark::Box, BlankMark::Circle];

    pub fn attribute(self) -> &'static str {
        match self {
            BlankMark::None => "none",
            BlankMark::Box => "box",
            BlankMark::Circle => "circle",
        }
    }

    pub fn label(self) -> &'static str {
        match self {
            BlankMark::None => "Color only",
            BlankMark::Box => "In a square",
            BlankMark::Circle => "In a circle",
        }
    }
}

/// The unseen tiles' typeface.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum UnseenFont {
    /// Monospaced, so the rows' lengths compare at a glance.
    #[default]
    Mono,
    Sans,
    Serif,
    /// The tiles' own letters.
    Tile,
}

impl UnseenFont {
    pub const ALL: [UnseenFont; 4] = [
        UnseenFont::Mono,
        UnseenFont::Sans,
        UnseenFont::Serif,
        UnseenFont::Tile,
    ];

    pub fn attribute(self) -> &'static str {
        match self {
            UnseenFont::Mono => "mono",
            UnseenFont::Sans => "sans",
            UnseenFont::Serif => "serif",
            UnseenFont::Tile => "tile",
        }
    }

    pub fn label(self) -> &'static str {
        match self {
            UnseenFont::Mono => "Monospaced",
            UnseenFont::Sans => "Sans serif",
            UnseenFont::Serif => "Serif",
            UnseenFont::Tile => "As the tiles' letters",
        }
    }
}

/// A `#rrggbb` color's channels, 0 to 1.
fn channels(color: &str) -> Option<[f64; 3]> {
    let hex = color.trim().strip_prefix('#')?;
    if hex.len() != 6 || !hex.chars().all(|c| c.is_ascii_hexdigit()) {
        return None;
    }
    let channel = |at: usize| {
        u8::from_str_radix(&hex[at..at + 2], 16)
            .ok()
            .map(|value| f64::from(value) / 255.0)
    };
    Some([channel(0)?, channel(2)?, channel(4)?])
}

/// The text color that reads better on `color`: black or white, by WCAG
/// contrast.
pub fn contrast_text(color: &str) -> &'static str {
    let Some(rgb) = channels(color) else {
        return "#000000";
    };
    let linear = |value: f64| {
        if value <= 0.03928 {
            value / 12.92
        } else {
            ((value + 0.055) / 1.055).powf(2.4)
        }
    };
    let luminance = 0.2126 * linear(rgb[0]) + 0.7152 * linear(rgb[1]) + 0.0722 * linear(rgb[2]);
    // Contrast against black, (L + 0.05) / 0.05, against white's,
    // 1.05 / (L + 0.05).
    if (luminance + 0.05) / 0.05 >= 1.05 / (luminance + 0.05) {
        "#000000"
    } else {
        "#ffffff"
    }
}

/// A color chosen for `slot`, if it is one.
fn chosen(colors: &BTreeMap<String, String>, slot: ColorSlot) -> Option<&str> {
    colors
        .get(slot.key())
        .map(String::as_str)
        .filter(|color| channels(color).is_some())
}

/// The style sheet for the colors chosen: it overrides the theme's
/// variables on the root, so the menus, dialogs and drag outlines take them
/// too. Empty with none chosen.
pub fn custom_style(colors: &BTreeMap<String, String>) -> String {
    let mut variables = String::new();
    let mut light = String::new();
    if let Some(color) = chosen(colors, ColorSlot::Accent) {
        variables.push_str(&format!(
            "--accent: {color}; --accent-text: {};",
            contrast_text(color)
        ));
        // The light theme's selected rows are a tint of its accent.
        light = format!("--selected: color-mix(in srgb, {color} 20%, #ffffff);");
    }
    for slot in ColorSlot::ALL {
        if let Some(color) = chosen(colors, slot) {
            for variable in slot.variables() {
                variables.push_str(&format!("{variable}: {color};"));
            }
        }
    }
    if variables.is_empty() {
        return String::new();
    }
    // Above the theme's `:root[data-theme=…]` rules.
    let mut style = format!("html:root, html:root[data-theme] {{ {variables} }}");
    if !light.is_empty() {
        style.push_str(&format!(
            " html:root[data-theme=\"light\"] {{ {light} }} @media (prefers-color-scheme: light) {{ html:root[data-theme=\"system\"] {{ {light} }} }}"
        ));
    }
    style
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn text_contrasts_with_its_color() {
        assert_eq!(contrast_text("#ffffff"), "#000000");
        assert_eq!(contrast_text("#f5c96a"), "#000000");
        assert_eq!(contrast_text("#1d3557"), "#ffffff");
        assert_eq!(contrast_text("#2f6fd6"), "#ffffff");
        assert_eq!(contrast_text("blue"), "#000000");
    }

    #[test]
    fn only_colors_chosen_are_set() {
        let mut colors = BTreeMap::new();
        assert_eq!(custom_style(&colors), "");
        colors.insert("tileBorder".to_string(), "#1d3557".to_string());
        colors.insert("accent".to_string(), "not a color".to_string());
        colors.insert("scoreOutline".to_string(), "#ffffff".to_string());
        assert_eq!(
            custom_style(&colors),
            "html:root, html:root[data-theme] { --tile-border: #1d3557; }"
        );
        colors.insert("accent".to_string(), "#2f6fd6".to_string());
        let style = custom_style(&colors);
        assert!(style.contains("--accent: #2f6fd6; --accent-text: #ffffff;"));
        assert!(style.contains("html:root[data-theme=\"light\"] { --selected: color-mix("));
    }
}
