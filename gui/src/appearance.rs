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
    /// The circle, frame, disc or tint that marks a blank on the board.
    BlankMark,
    /// The ends of the heat map's color ramp: the coolest square shown,
    /// and the hottest.
    HeatLow,
    HeatHigh,
}

impl ColorSlot {
    pub const ALL: [ColorSlot; 10] = [
        ColorSlot::Accent,
        ColorSlot::Player1,
        ColorSlot::Player2,
        ColorSlot::Tile,
        ColorSlot::TileText,
        ColorSlot::TileBorder,
        ColorSlot::Blank,
        ColorSlot::BlankMark,
        ColorSlot::HeatLow,
        ColorSlot::HeatHigh,
    ];
    /// Those under Colors, under Tiles, and the heat map's.
    pub const APP: [ColorSlot; 3] = [ColorSlot::Accent, ColorSlot::Player1, ColorSlot::Player2];
    pub const TILES: [ColorSlot; 5] = [
        ColorSlot::Tile,
        ColorSlot::TileText,
        ColorSlot::TileBorder,
        ColorSlot::Blank,
        ColorSlot::BlankMark,
    ];
    pub const HEAT: [ColorSlot; 2] = [ColorSlot::HeatLow, ColorSlot::HeatHigh];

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
            ColorSlot::BlankMark => "blankMark",
            ColorSlot::HeatLow => "heatLow",
            ColorSlot::HeatHigh => "heatHigh",
        }
    }

    pub fn label(self) -> &'static str {
        match self {
            // i18n: The things whose colors Settings ▸ Appearance sets.
            ColorSlot::Accent => trc!("color setting", "Accent"),
            ColorSlot::Player1 => trc!("color setting", "Player 1"),
            ColorSlot::Player2 => trc!("color setting", "Player 2"),
            ColorSlot::Tile => trc!("color setting", "Tile"),
            ColorSlot::TileText => trc!("color setting", "Tile letters"),
            ColorSlot::TileBorder => trc!("color setting", "Tile border"),
            ColorSlot::Blank => trc!("color setting", "Blank letters"),
            ColorSlot::BlankMark => trc!("color setting", "Blank mark"),
            ColorSlot::HeatLow => trc!("color setting", "Heat map, low"),
            ColorSlot::HeatHigh => trc!("color setting", "Heat map, high"),
        }
    }

    pub fn about(self) -> &'static str {
        match self {
            ColorSlot::Accent => {
                tr!("The color of outlines, the tab shown, the selected row, buttons and links throughout the app")
            }
            ColorSlot::Player1 | ColorSlot::Player2 => {
                tr!("This player's color: their score box, their tiles in an endgame line or a threat, and the marks of who played each tile")
            }
            ColorSlot::Tile => tr!("The face of the tiles, on the board and the rack"),
            ColorSlot::TileText => tr!("The tiles' letters and values"),
            ColorSlot::TileBorder => tr!("A border around each tile; none at first"),
            ColorSlot::Blank => tr!("The letter of a blank on the board"),
            ColorSlot::BlankMark => {
                tr!("The circle, frame, disc or tint that marks a blank on the board")
            }
            ColorSlot::HeatLow => {
                tr!("The heat map's color for the squares the rollouts put tiles on least")
            }
            ColorSlot::HeatHigh => {
                tr!("The heat map's color for the square the rollouts put tiles on most")
            }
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
            ColorSlot::Blank | ColorSlot::BlankMark => "#b41a1a",
            ColorSlot::HeatLow => HEAT_LOW,
            ColorSlot::HeatHigh => HEAT_HIGH,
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
            ColorSlot::Blank => &["--blank-text", "--blank-letter"],
            ColorSlot::BlankMark => &["--blank-mark"],
            // The board blends between them square by square (heat_ramp).
            ColorSlot::HeatLow | ColorSlot::HeatHigh => &[],
        }
    }
}

/// The players' colors until others are chosen, as `main.css` has them:
/// blue for the first, green for the second.
pub const PLAYER_COLORS: [&str; 2] = ["#5b9bd5", "#3fa96b"];

/// The heat map's ramp until other ends are chosen: olive yellow to red.
pub const HEAT_LOW: &str = "#aaaa00";
pub const HEAT_HIGH: &str = "#ff0000";

/// The heat map's ends: those chosen, else olive yellow and red.
pub fn heat_ends(colors: &BTreeMap<String, String>) -> (String, String) {
    (
        chosen(colors, ColorSlot::HeatLow)
            .unwrap_or(HEAT_LOW)
            .to_string(),
        chosen(colors, ColorSlot::HeatHigh)
            .unwrap_or(HEAT_HIGH)
            .to_string(),
    )
}

/// The board's empty squares' fills, by bonus class (none, tw, dw, tl, dl,
/// qw, ql), in the dark theme and then the light: assets/main.css's
/// `--square`, `--tw`, `--dw`, `--tl`, `--dl`, `--qw` and `--ql`, which a
/// test holds these to. No tile heats a brick.
pub const SQUARE_FILLS: [(&str, [&str; 2]); 7] = [
    ("", ["#262a34", "#e3e6ec"]),
    ("tw", ["#4a2a2f", "#f6d9d9"]),
    ("dw", ["#43283b", "#f2dbe5"]),
    ("tl", ["#22344f", "#d9e4f5"]),
    ("dl", ["#213e4b", "#d5e8ef"]),
    ("qw", ["#4d3a1e", "#f7e4c4"]),
    ("ql", ["#312b57", "#e1dcf8"]),
];

/// How much of a heated square's color is the heat's: the rest is its own
/// fill, so a premium square stays a shade apart from a plain one (when
/// premium squares stay filled under the heat map).
pub const HEAT_SHARE: f64 = 0.75;

/// A heated square's colors, in the dark theme and then the light: the
/// heat laid over the square's own fill (by its classes, as `square tw`,
/// or the plain square's when premium squares are plain) at `HEAT_SHARE`,
/// and the black or white its label reads in on that.
pub fn heated_square(classes: &str, heat: &str, plain: bool) -> [(String, &'static str); 2] {
    let fills = SQUARE_FILLS
        .iter()
        .find(|(class, _)| {
            !plain && !class.is_empty() && classes.split_whitespace().any(|token| token == *class)
        })
        .map_or(SQUARE_FILLS[0].1, |(_, fills)| *fills);
    fills.map(|fill| {
        let blended = heat_ramp(fill, heat, HEAT_SHARE);
        let label = contrast_text(&blended);
        (blended, label)
    })
}

/// The color `level` (0 to 1) of the way from `low` to `high`, blended in
/// Oklab, so the middle stays as bright and as saturated as the ends.
pub fn heat_ramp(low: &str, high: &str, level: f64) -> String {
    let (Some(from), Some(to)) = (channels(low), channels(high)) else {
        return high.to_string();
    };
    let level = level.clamp(0.0, 1.0);
    let from = oklab(from);
    let to = oklab(to);
    let mixed = [0, 1, 2].map(|index| from[index] + (to[index] - from[index]) * level);
    let rgb = srgb(mixed);
    format!(
        "#{:02x}{:02x}{:02x}",
        (rgb[0] * 255.0).round() as u8,
        (rgb[1] * 255.0).round() as u8,
        (rgb[2] * 255.0).round() as u8
    )
}

/// An sRGB color (channels 0 to 1) in Oklab.
fn oklab(rgb: [f64; 3]) -> [f64; 3] {
    let linear = rgb.map(|value| {
        if value <= 0.04045 {
            value / 12.92
        } else {
            ((value + 0.055) / 1.055).powf(2.4)
        }
    });
    let [red, green, blue] = linear;
    let long = (0.412_221_470_8 * red + 0.536_332_536_3 * green + 0.051_445_992_9 * blue).cbrt();
    let medium = (0.211_903_498_2 * red + 0.680_699_545_1 * green + 0.107_396_956_6 * blue).cbrt();
    let short = (0.088_302_461_9 * red + 0.281_718_837_6 * green + 0.629_978_700_5 * blue).cbrt();
    [
        0.210_454_255_3 * long + 0.793_617_785_0 * medium - 0.004_072_046_8 * short,
        1.977_998_495_1 * long - 2.428_592_205_0 * medium + 0.450_593_709_9 * short,
        0.025_904_037_1 * long + 0.782_771_766_2 * medium - 0.808_675_766_0 * short,
    ]
}

/// An Oklab color in sRGB, channels clamped to 0 to 1.
fn srgb(lab: [f64; 3]) -> [f64; 3] {
    let [lightness, green_red, blue_yellow] = lab;
    let long = (lightness + 0.396_337_777_4 * green_red + 0.215_803_757_3 * blue_yellow).powi(3);
    let medium = (lightness - 0.105_561_345_8 * green_red - 0.063_854_172_8 * blue_yellow).powi(3);
    let short = (lightness - 0.089_484_177_5 * green_red - 1.291_485_548_0 * blue_yellow).powi(3);
    let linear = [
        4.076_741_662_1 * long - 3.307_711_591_3 * medium + 0.230_969_929_2 * short,
        -1.268_438_004_6 * long + 2.609_757_401_1 * medium - 0.341_319_396_5 * short,
        -0.004_196_086_3 * long - 0.703_418_614_7 * medium + 1.707_614_701_0 * short,
    ];
    linear.map(|value| {
        let value = value.clamp(0.0, 1.0);
        if value <= 0.003_130_8 {
            value * 12.92
        } else {
            1.055 * value.powf(1.0 / 2.4) - 0.055
        }
    })
}

/// How tiles are drawn, on the board and the rack.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum TileStyle {
    /// Raised, with a sheen: the look the app had at first.
    Raised,
    /// Flat: the default. Styles since dropped are flat.
    #[default]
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
            TileStyle::Raised => trc!("tile style", "Raised"),
            TileStyle::Flat => trc!("tile style", "Flat"),
        }
    }
}

/// How the board's empty premium squares look (Settings ▸ Appearance):
/// each filled with its bonus's color, or plain, as the other squares,
/// always or only while the heat map shows (then without their labels
/// too). Their labels are otherwise a setting of their own.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum PremiumStyle {
    /// Plain and unlabelled while the heat map shows, else filled.
    PlainUnderHeat,
    /// Each bonus's own fill, its label in a color to match: the default.
    #[default]
    Filled,
    /// The plain squares' fill, labels muted.
    Plain,
}

impl PremiumStyle {
    pub const ALL: [PremiumStyle; 3] = [
        PremiumStyle::Filled,
        PremiumStyle::PlainUnderHeat,
        PremiumStyle::Plain,
    ];
    /// The board image's choices: it has no heat map.
    pub const IMAGE: [PremiumStyle; 2] = [PremiumStyle::Filled, PremiumStyle::Plain];

    pub fn attribute(self) -> &'static str {
        match self {
            PremiumStyle::PlainUnderHeat => "underHeat",
            PremiumStyle::Filled => "filled",
            PremiumStyle::Plain => "plain",
        }
    }

    pub fn label(self) -> &'static str {
        match self {
            PremiumStyle::PlainUnderHeat => tr!("Plain, unlabelled, while the heat map shows"),
            PremiumStyle::Filled => tr!("Filled with their colors"),
            PremiumStyle::Plain => tr!("Plain, no color"),
        }
    }

    /// Whether premium squares are plain, with the heat map shown or not.
    pub fn plain(self, heat_shown: bool) -> bool {
        match self {
            PremiumStyle::PlainUnderHeat => heat_shown,
            PremiumStyle::Filled => false,
            PremiumStyle::Plain => true,
        }
    }

    /// Whether their labels are hidden whatever Label premium squares says.
    pub fn hides_labels(self, heat_shown: bool) -> bool {
        self == PremiumStyle::PlainUnderHeat && heat_shown
    }
}

/// How a blank on the board is marked: its letter in the blank letters'
/// color, and the mark in the blank mark's (both in Settings ▸ Appearance
/// ▸ Tiles).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum BlankMark {
    /// The letter's color alone.
    #[serde(rename = "none")]
    ColorOnly,
    /// The letter, a little smaller, in a hairline circle.
    #[serde(alias = "circle")]
    ThinCircle,
    /// A thin square frame just inside the tile's edge, the letter in the
    /// tiles' own color until the blank letters have one: the default.
    #[default]
    #[serde(alias = "box")]
    InsetSquare,
    /// A soft disc of the mark's color behind the letter.
    TintedDisc,
    /// The whole face tinted with the mark's color, the letter in the
    /// tiles' own likewise.
    TintedTile,
}

impl BlankMark {
    /// Whether a blank's letter is in the tiles' own color until the blank
    /// letters are given one: the mark tells the blank.
    pub fn keeps_tile_letters(self) -> bool {
        matches!(self, BlankMark::InsetSquare | BlankMark::TintedTile)
    }

    pub const ALL: [BlankMark; 5] = [
        BlankMark::ThinCircle,
        BlankMark::ColorOnly,
        BlankMark::InsetSquare,
        BlankMark::TintedDisc,
        BlankMark::TintedTile,
    ];

    pub fn attribute(self) -> &'static str {
        match self {
            BlankMark::ColorOnly => "none",
            BlankMark::ThinCircle => "circle",
            BlankMark::InsetSquare => "inset",
            BlankMark::TintedDisc => "disc",
            BlankMark::TintedTile => "tint",
        }
    }

    pub fn label(self) -> &'static str {
        match self {
            BlankMark::ColorOnly => trc!("blank mark", "Color only"),
            BlankMark::ThinCircle => trc!("blank mark", "Thin circle"),
            BlankMark::InsetSquare => trc!("blank mark", "Inset square"),
            BlankMark::TintedDisc => trc!("blank mark", "Tinted disc"),
            BlankMark::TintedTile => trc!("blank mark", "Tinted tile"),
        }
    }
}

/// The tiles' typeface, for their letters and their values.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum TileFont {
    /// The app's own faces, Inter, the same everywhere.
    #[default]
    Inter,
    Serif,
    Mono,
    /// The system's own typeface.
    System,
}

impl TileFont {
    pub const ALL: [TileFont; 4] = [
        TileFont::Inter,
        TileFont::Serif,
        TileFont::Mono,
        TileFont::System,
    ];

    pub fn attribute(self) -> &'static str {
        match self {
            TileFont::Inter => "inter",
            TileFont::Serif => "serif",
            TileFont::Mono => "mono",
            TileFont::System => "system",
        }
    }

    pub fn label(self) -> &'static str {
        match self {
            // i18n: Inter is a typeface's name.
            TileFont::Inter => trc!("font", "Inter (sans serif)"),
            TileFont::Serif => trc!("font", "Serif"),
            TileFont::Mono => trc!("font", "Monospaced"),
            TileFont::System => trc!("font", "The system's"),
        }
    }

    /// The families it takes, first to last, as CSS and SVG name them;
    /// `None` for the app's own faces.
    pub fn families(self) -> Option<&'static str> {
        match self {
            TileFont::Inter => None,
            TileFont::Serif => {
                Some("Georgia, 'Times New Roman', 'Liberation Serif', 'DejaVu Serif', serif")
            }
            TileFont::Mono => {
                Some("Menlo, Consolas, 'Liberation Mono', 'DejaVu Sans Mono', monospace")
            }
            TileFont::System => Some("system-ui, sans-serif"),
        }
    }
}

/// The unseen tiles' typeface.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum UnseenFont {
    /// Monospaced, so the rows' lengths compare at a glance.
    Mono,
    #[default]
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
            UnseenFont::Mono => trc!("font", "Monospaced"),
            UnseenFont::Sans => trc!("font", "Sans serif"),
            UnseenFont::Serif => trc!("font", "Serif"),
            UnseenFont::Tile => trc!("font", "Same as the tiles"),
        }
    }
}

/// How the unseen tiles show: their letters written out (EEEEEEE), each
/// letter with its count (E 7), or the whole tile set with the tiles seen
/// greyed out.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum UnseenView {
    #[default]
    Letters,
    Counts,
    TileSet,
}

impl UnseenView {
    pub const ALL: [UnseenView; 3] = [UnseenView::Letters, UnseenView::Counts, UnseenView::TileSet];

    pub fn attribute(self) -> &'static str {
        match self {
            UnseenView::Letters => "letters",
            UnseenView::Counts => "counts",
            UnseenView::TileSet => "set",
        }
    }

    pub fn label(self) -> &'static str {
        match self {
            // i18n: How the unseen tiles show; keep the examples' letters as they are.
            UnseenView::Letters => tr!("Letters (EEEEEEE)"),
            UnseenView::Counts => tr!("Counts (E 7)"),
            UnseenView::TileSet => tr!("The whole tile set"),
        }
    }
}

/// The label of the board's row (`is_row`) or column `index`, from 0:
/// rows numbered from 1 and columns lettered from A, or, with `letter_rows`
/// (Settings ▸ Appearance ▸ Label rows with letters), the other way round.
pub fn board_label(index: usize, is_row: bool, letter_rows: bool) -> String {
    if is_row != letter_rows {
        (index + 1).to_string()
    } else {
        char::from(b'A' + (index % 26) as u8).to_string()
    }
}

/// How the board looks in the picture annotation mode saves: the app's
/// own (`BoardLook::of`), or the image's own (Settings ▸ Annotation mode).
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(default, rename_all = "camelCase")]
pub struct BoardLook {
    pub light: bool,
    /// Whether empty premium squares say TW, DW, TL and DL.
    pub premium_labels: bool,
    pub premium_style: PremiumStyle,
    /// Whether the rows' numbers and the columns' letters are shown.
    pub coordinates: bool,
    /// Whether the rows are labeled with letters and the columns with
    /// numbers instead (`board_label`).
    pub letter_rows: bool,
    pub tile_style: TileStyle,
    pub tile_font: TileFont,
    /// The size of the tiles' letters, in percent of their first.
    pub tile_text_size: u32,
    pub blank_lowercase: bool,
    pub blank_mark: BlankMark,
    /// The thickness of a blank's inset square or circle, in percent.
    pub blank_mark_width: u32,
    pub tile_owner: crate::state::TileOwner,
    /// Colors of its own, by `ColorSlot::key`, as `#rrggbb`.
    pub colors: BTreeMap<String, String>,
}

impl Default for BoardLook {
    fn default() -> Self {
        BoardLook {
            light: false,
            premium_labels: true,
            premium_style: PremiumStyle::Filled,
            coordinates: true,
            letter_rows: false,
            tile_style: TileStyle::default(),
            tile_font: TileFont::default(),
            tile_text_size: 100,
            blank_lowercase: true,
            blank_mark: BlankMark::default(),
            blank_mark_width: 100,
            tile_owner: crate::state::TileOwner::None,
            colors: BTreeMap::new(),
        }
    }
}

impl BoardLook {
    /// The board as the app shows it, in the light theme or the dark.
    pub fn of(settings: &crate::state::Settings, light: bool) -> BoardLook {
        BoardLook {
            light,
            premium_labels: settings.premium_labels,
            // The picture has no heat map.
            premium_style: if settings.premium_style == PremiumStyle::Plain {
                PremiumStyle::Plain
            } else {
                PremiumStyle::Filled
            },
            coordinates: true,
            letter_rows: settings.letter_rows,
            tile_style: settings.tile_style,
            tile_font: settings.tile_font,
            tile_text_size: settings.tile_text_size,
            blank_lowercase: settings.blank_lowercase,
            blank_mark: settings.blank_mark,
            blank_mark_width: settings.blank_mark_width,
            tile_owner: settings.tile_owner,
            colors: settings.colors.clone(),
        }
    }

    /// The color for `slot`: the one chosen, else the theme's; `None` for
    /// a tile border none was chosen for.
    pub fn color(&self, slot: ColorSlot) -> Option<String> {
        match chosen(&self.colors, slot) {
            Some(color) => Some(color.to_string()),
            None if slot.none_by_default() => None,
            // The blank letters are the tiles' color where the mark alone
            // tells a blank.
            None if slot == ColorSlot::Blank && self.blank_mark.keeps_tile_letters() => {
                self.color(ColorSlot::TileText)
            }
            None => Some(slot.theme_default(self.light).to_string()),
        }
    }
}

/// A `#rrggbb` color's channels, 0 to 1.
pub(crate) fn channels(color: &str) -> Option<[f64; 3]> {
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

/// Gives the blank mark in `colors` a color of its own, as settings from
/// before the blank letters' and the mark's were apart showed it: the blank
/// letters' color, which the letters took only with some marks.
pub fn split_blank_colors(colors: &mut BTreeMap<String, String>, mark: BlankMark) {
    let Some(letters) = colors.get(ColorSlot::Blank.key()).cloned() else {
        return;
    };
    colors
        .entry(ColorSlot::BlankMark.key().to_string())
        .or_insert(letters);
    if mark.keeps_tile_letters() {
        colors.remove(ColorSlot::Blank.key());
    }
}

/// A color chosen for `slot`, if it is one.
fn chosen(colors: &BTreeMap<String, String>, slot: ColorSlot) -> Option<&str> {
    colors
        .get(slot.key())
        .map(String::as_str)
        .filter(|color| channels(color).is_some())
}

/// The style sheet for the colors and the tiles' typeface chosen: it
/// overrides the theme's variables on the root, so the menus, dialogs and
/// drag outlines take them too. Empty with none chosen.
pub fn custom_style(colors: &BTreeMap<String, String>, tile_font: TileFont) -> String {
    let mut variables = String::new();
    if let Some(families) = tile_font.families() {
        variables.push_str(&format!(
            "--tile-font: {families}; --value-font: {families};"
        ));
    }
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
    fn the_blank_letters_and_the_blank_mark_have_their_own_colors() {
        let colors = |pairs: &[(&str, &str)]| -> BTreeMap<String, String> {
            pairs
                .iter()
                .map(|(slot, color)| (slot.to_string(), color.to_string()))
                .collect()
        };
        for blank_mark in BlankMark::ALL {
            let mut look = BoardLook {
                blank_mark,
                colors: colors(&[("blank", "#0000ff")]),
                ..Default::default()
            };
            assert_eq!(look.color(ColorSlot::Blank).as_deref(), Some("#0000ff"));
            assert_eq!(look.color(ColorSlot::BlankMark).as_deref(), Some("#b41a1a"));
            look.colors = colors(&[("blankMark", "#00ff00")]);
            assert_eq!(look.color(ColorSlot::BlankMark).as_deref(), Some("#00ff00"));
            assert_ne!(look.color(ColorSlot::Blank).as_deref(), Some("#00ff00"));
        }
        // The stylesheet takes the letters' color with every mark.
        let style = custom_style(&colors(&[("blank", "#0000ff")]), TileFont::default());
        assert!(style.contains("--blank-letter: #0000ff;"));
        assert!(!style.contains("--blank-mark"));
        assert!(include_str!("../assets/main.css")
            .contains("color: var(--blank-letter, var(--tile-text));"));
        // Settings from before show blanks as they did.
        let mut inset = colors(&[("blank", "#0000ff")]);
        split_blank_colors(&mut inset, BlankMark::InsetSquare);
        assert_eq!(inset, colors(&[("blankMark", "#0000ff")]));
        let mut circle = colors(&[("blank", "#0000ff")]);
        split_blank_colors(&mut circle, BlankMark::ThinCircle);
        assert_eq!(
            circle,
            colors(&[("blank", "#0000ff"), ("blankMark", "#0000ff")])
        );
    }

    #[test]
    fn board_labels_letter_the_columns_or_the_rows() {
        // Row 8 (H8, the centre of a 15 by 15 board) and column H.
        assert_eq!(board_label(7, true, false), "8");
        assert_eq!(board_label(7, false, false), "H");
        assert_eq!(board_label(7, true, true), "H");
        assert_eq!(board_label(7, false, true), "8");
        assert_eq!(board_label(20, false, false), "U");
        assert_eq!(board_label(20, false, true), "21");
    }

    #[test]
    fn the_square_fills_are_the_stylesheets() {
        let css = include_str!("../assets/main.css");
        // The dark theme's block comes first, then the light theme's.
        for (theme, start) in [
            (0, ":root[data-theme=\"dark\"]"),
            (1, ":root[data-theme=\"light\"]"),
        ] {
            let block = &css[css.find(start).unwrap()..];
            let block = &block[..block.find('}').unwrap()];
            for (class, fills) in SQUARE_FILLS {
                let variable = if class.is_empty() {
                    "--square".to_string()
                } else {
                    format!("--{class}")
                };
                let line = block
                    .lines()
                    .find(|line| line.trim_start().starts_with(&format!("{variable}:")))
                    .unwrap();
                assert!(
                    line.contains(fills[theme]),
                    "{variable} in theme {theme}: {line}"
                );
            }
        }
    }

    #[test]
    fn a_heated_premium_square_keeps_a_shade_of_its_own() {
        let heat = "#f2d14b";
        let filled = false;
        let plain = heated_square("square", heat, filled);
        let triple = heated_square("square tw", heat, filled);
        assert_ne!(plain[0].0, triple[0].0);
        assert_ne!(plain[1].0, triple[1].0);
        // Mostly the heat's: bright yellow takes black labels.
        assert_eq!(triple[0].1, "#000000");
        assert_eq!(
            heated_square("square dw start", heat, filled)[1].0,
            heated_square("square dw", heat, filled)[1].0
        );
        // Plain premium squares heat as the plain squares do.
        assert_eq!(
            heated_square("square tw", heat, true),
            heated_square("square", heat, filled)
        );
    }

    #[test]
    fn the_heat_ramp_runs_from_low_to_high() {
        assert_eq!(heat_ramp(HEAT_LOW, HEAT_HIGH, 0.0), HEAT_LOW);
        assert_eq!(heat_ramp(HEAT_LOW, HEAT_HIGH, 1.0), HEAT_HIGH);
        assert_eq!(heat_ramp("#000000", "#ffffff", 2.0), "#ffffff");
        let middle = heat_ramp("#000000", "#ffffff", 0.5);
        assert!(middle.as_str() > "#555555" && middle.as_str() < "#777777");
        let mut colors = BTreeMap::new();
        colors.insert("heatHigh".to_string(), "#ff0000".to_string());
        assert_eq!(
            heat_ends(&colors),
            (HEAT_LOW.to_string(), "#ff0000".to_string())
        );
    }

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
        assert_eq!(custom_style(&colors, TileFont::Inter), "");
        colors.insert("tileBorder".to_string(), "#1d3557".to_string());
        colors.insert("accent".to_string(), "not a color".to_string());
        colors.insert("scoreOutline".to_string(), "#ffffff".to_string());
        assert_eq!(
            custom_style(&colors, TileFont::Inter),
            "html:root, html:root[data-theme] { --tile-border: #1d3557; }"
        );
        colors.insert("accent".to_string(), "#2f6fd6".to_string());
        let style = custom_style(&colors, TileFont::Inter);
        assert!(style.contains("--accent: #2f6fd6; --accent-text: #ffffff;"));
        assert!(style.contains("html:root[data-theme=\"light\"] { --selected: color-mix("));
        // The tiles' typeface, with no color chosen.
        let serif = custom_style(&BTreeMap::new(), TileFont::Serif);
        assert!(serif.starts_with("html:root, html:root[data-theme] { --tile-font: Georgia, "));
    }
}
