//! Appearance choices beyond the theme: colors of your own, and how tiles
//! are drawn. The accent color replaces the theme's `--accent` (and
//! `--accent-text`, black or white, whichever reads better on it); the score
//! box outline sets `--custom-score-outline`, which `main.css` falls back
//! from to the accent. The players' colors replace `--owner-0` and
//! `--owner-1`, which their tiles' fills are tints of. A tile style is a class on the app that swaps the
//! tile variables.

use serde::{Deserialize, Serialize};
use std::collections::BTreeMap;

/// A part of the app that can have a color of its own.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ColorSlot {
    /// The outline of the score box of the player to move, and their score.
    ScoreOutline,
    /// The accent everywhere else: outlines, the tab shown, buttons, links.
    Accent,
    /// Each player's color: their tiles in an endgame line or a threat, and
    /// Who played each tile's marks.
    Player1,
    Player2,
}

impl ColorSlot {
    pub const ALL: [ColorSlot; 4] = [
        ColorSlot::ScoreOutline,
        ColorSlot::Accent,
        ColorSlot::Player1,
        ColorSlot::Player2,
    ];

    /// Its key in `Settings::colors`.
    pub fn key(self) -> &'static str {
        match self {
            ColorSlot::ScoreOutline => "scoreOutline",
            ColorSlot::Accent => "accent",
            ColorSlot::Player1 => "player1",
            ColorSlot::Player2 => "player2",
        }
    }

    pub fn label(self) -> &'static str {
        match self {
            ColorSlot::ScoreOutline => "Score box outline",
            ColorSlot::Accent => "Accent (everything else)",
            ColorSlot::Player1 => "Player 1",
            ColorSlot::Player2 => "Player 2",
        }
    }

    pub fn about(self) -> &'static str {
        match self {
            ColorSlot::ScoreOutline => {
                "The outline of the score box of the player to move, and their score"
            }
            ColorSlot::Accent => {
                "The color of outlines, the tab shown, the selected row, buttons and links throughout the app"
            }
            ColorSlot::Player1 | ColorSlot::Player2 => {
                "This player's color: their tiles in an endgame line or a threat, and the marks of Who played each tile"
            }
        }
    }

    /// The theme's own color, shown in the picker until one is chosen.
    pub fn theme_default(self, light: bool) -> &'static str {
        match self {
            ColorSlot::Player1 => PLAYER_COLORS[0],
            ColorSlot::Player2 => PLAYER_COLORS[1],
            _ if light => "#1f5fbf",
            _ => "#4f8fea",
        }
    }
}

/// The players' colors until others are chosen, as `main.css` has them:
/// blue for the first, green for the second.
pub const PLAYER_COLORS: [&str; 2] = ["#5b9bd5", "#3fa96b"];

impl ColorSlot {
    /// The variable a player's color sets.
    fn owner_variable(self) -> Option<&'static str> {
        match self {
            ColorSlot::Player1 => Some("--owner-0"),
            ColorSlot::Player2 => Some("--owner-1"),
            _ => None,
        }
    }
}

/// How tiles are drawn, on the board and the rack.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum TileStyle {
    /// Raised, with a sheen: the look the app has always had.
    #[default]
    Raised,
    Flat,
    Outlined,
    /// Dark tiles with light letters.
    HighContrast,
}

impl TileStyle {
    pub const ALL: [TileStyle; 4] = [
        TileStyle::Raised,
        TileStyle::Flat,
        TileStyle::Outlined,
        TileStyle::HighContrast,
    ];

    /// The class it gives the app.
    pub fn attribute(self) -> &'static str {
        match self {
            TileStyle::Raised => "raised",
            TileStyle::Flat => "flat",
            TileStyle::Outlined => "outlined",
            TileStyle::HighContrast => "contrast",
        }
    }

    pub fn label(self) -> &'static str {
        match self {
            TileStyle::Raised => "Raised",
            TileStyle::Flat => "Flat",
            TileStyle::Outlined => "Outlined",
            TileStyle::HighContrast => "High contrast",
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
    if let Some(color) = chosen(colors, ColorSlot::ScoreOutline) {
        variables.push_str(&format!("--custom-score-outline: {color};"));
    }
    for slot in [ColorSlot::Player1, ColorSlot::Player2] {
        if let (Some(color), Some(variable)) = (chosen(colors, slot), slot.owner_variable()) {
            variables.push_str(&format!("{variable}: {color};"));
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
        colors.insert("scoreOutline".to_string(), "#1d3557".to_string());
        colors.insert("accent".to_string(), "not a color".to_string());
        colors.insert("commitButton".to_string(), "#ffffff".to_string());
        assert_eq!(
            custom_style(&colors),
            "html:root, html:root[data-theme] { --custom-score-outline: #1d3557; }"
        );
        colors.insert("accent".to_string(), "#2f6fd6".to_string());
        let style = custom_style(&colors);
        assert!(style.contains("--accent: #2f6fd6; --accent-text: #ffffff;"));
        assert!(style.contains("html:root[data-theme=\"light\"] { --selected: color-mix("));
    }
}
