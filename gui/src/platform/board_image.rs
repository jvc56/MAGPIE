//! Annotation mode's picture of the board (desktop): the board as the app
//! draws it (assets/main.css's `.board`), as SVG, rasterized to a PNG or a
//! JPEG. Sizes follow the stylesheet's, on a board 600 pixels wide, so the
//! picture looks as the app does at that width, scaled to the size asked.

use super::BoardPicture;
use crate::appearance::{channels, BlankMark, ColorSlot, PremiumStyle, TileStyle};
use crate::state::TileOwner;
use magpie_client::types::Bonus;
use resvg::{tiny_skia, usvg};
use std::fmt::Write as _;
use std::path::Path;
use std::sync::LazyLock;

/// The board's width, its gutter for the coordinates, and the room
/// between squares, as the stylesheet has them; the margin round it.
const BOARD_WIDTH: f64 = 600.0;
const GUTTER: f64 = 17.0;
const GAP: f64 = 1.0;
const MARGIN: f64 = 8.0;
/// Where a line of text's baseline is below the middle of its box, and
/// above its foot, in ems, for the stylesheet's `line-height: 1`.
const BASELINE_BELOW_MIDDLE: f64 = 0.364;
const BASELINE_ABOVE_FOOT: f64 = 0.136;

/// The app's own tile faces (assets/fonts), with the system's fonts for
/// any letter they lack.
static FONTS: LazyLock<usvg::FontdbResolver> = LazyLock::new(|| {
    usvg::FontdbResolver::new(|| {
        let mut database = usvg::fontdb::Database::new();
        database.load_system_fonts();
        for woff in [
            &include_bytes!("../../assets/fonts/inter-tiles-800.woff2")[..],
            &include_bytes!("../../assets/fonts/inter-values-600.woff2")[..],
            &include_bytes!("../../assets/fonts/inter-labels-600.woff2")[..],
        ] {
            if let Ok(font) = woff2_patched::decode::convert_woff2_to_ttf(&mut &woff[..]) {
                database.load_font_data(font);
            }
        }
        database
    })
});

/// The tiles' letters' and values' faces, by the family names their files
/// have: each weight is a family of its own there. As "Inter" only the
/// labels' face is found, which is lighter and has no digits.
const TILE_FAMILY: &str = "'Inter ExtraBold'";
const VALUE_FAMILY: &str = "'Inter SemiBold'";
const FONT_FAMILY: &str =
    "Inter, 'Helvetica Neue', Arial, 'Liberation Sans', Arimo, 'DejaVu Sans', sans-serif";

/// Text for an SVG document, its markup characters escaped.
pub(super) fn escaped(text: &str) -> String {
    text.replace('&', "&amp;")
        .replace('<', "&lt;")
        .replace('>', "&gt;")
        .replace('"', "&quot;")
}

/// The theme's colors the board uses, dark or light (assets/main.css).
struct Palette {
    panel: &'static str,
    muted: &'static str,
    /// Each bonus's fill and its label's color: none, TW, DW, TL, DL, QW,
    /// QL, and a brick's.
    squares: [(&'static str, &'static str); 8],
}

const DARK: Palette = Palette {
    panel: "#1c1f26",
    muted: "#a3a9b7",
    squares: [
        ("#262a34", "#a3a9b7"),
        ("#4a2a2f", "#ff9e9e"),
        ("#43283b", "#f0a6c6"),
        ("#22344f", "#93bbf5"),
        ("#213e4b", "#8ad0ea"),
        ("#4d3a1e", "#f2c27a"),
        ("#312b57", "#b9adff"),
        ("#0d0f13", "#a3a9b7"),
    ],
};

const LIGHT: Palette = Palette {
    panel: "#ffffff",
    muted: "#5b6270",
    squares: [
        ("#e3e6ec", "#5b6270"),
        ("#f6d9d9", "#8f2424"),
        ("#f2dbe5", "#7a2e4c"),
        ("#d9e4f5", "#1f4a88"),
        ("#d5e8ef", "#1f5368"),
        ("#f7e4c4", "#7a5310"),
        ("#e1dcf8", "#46389c"),
        ("#8b93a3", "#5b6270"),
    ],
};

/// The last move's tiles' face, which no color chosen changes.
const TILE_LAST: &str = "#f5c96a";
/// The tiles' values' color until the letters have one.
const TILE_VALUE: &str = "#4d3f24";

/// `first` mixed with `second`, `share` (0 to 1) of it `first`'s, in sRGB
/// as CSS's `color-mix(in srgb, …)` mixes them; `first` when either isn't
/// a color.
pub fn mix(first: &str, second: &str, share: f64) -> String {
    let (Some(from), Some(to)) = (channels(first), channels(second)) else {
        return first.to_string();
    };
    let share = share.clamp(0.0, 1.0);
    let mixed = [0, 1, 2].map(|index| from[index] * share + to[index] * (1.0 - share));
    format!(
        "#{:02x}{:02x}{:02x}",
        (mixed[0] * 255.0).round() as u8,
        (mixed[1] * 255.0).round() as u8,
        (mixed[2] * 255.0).round() as u8
    )
}

/// The board as an SVG document, `size` pixels square.
pub fn board_svg(picture: &BoardPicture, size: u32) -> String {
    let look = &picture.look;
    let palette = if look.light { &LIGHT } else { &DARK };
    let tile_family = look.tile_font.families().unwrap_or(TILE_FAMILY);
    let value_family = look.tile_font.families().unwrap_or(VALUE_FAMILY);
    let position = &picture.position;
    let dim = position.dim().max(1);
    let layout = &picture.layout;
    let gutter = if look.coordinates { GUTTER + GAP } else { 0.0 };
    let square = (BOARD_WIDTH - gutter - GAP * (dim as f64 - 1.0)) / dim as f64;
    let total = BOARD_WIDTH + 2.0 * MARGIN;
    // `cqi`: a hundredth of the board's width.
    let cqi = BOARD_WIDTH / 100.0;
    let label_size = (1.7 * cqi).max(7.0);
    let start_size = (2.6 * cqi).max(9.0);
    let text_scale = f64::from(look.tile_text_size.clamp(50, 200)) / 100.0;
    let tile_size = (3.9 * cqi).max(11.0) * text_scale;
    let value_size = (1.25 * cqi).max(6.0);
    let corner = (1.5 * cqi).max(6.0);

    let color = |slot: ColorSlot| look.color(slot).unwrap_or_default();
    let tile_face = color(ColorSlot::Tile);
    let tile_text = color(ColorSlot::TileText);
    let tile_value = look
        .colors
        .get(ColorSlot::TileText.key())
        .map_or(TILE_VALUE.to_string(), |_| tile_text.clone());
    let blank_text = color(ColorSlot::Blank);
    let blank_mark = color(ColorSlot::BlankMark);
    let border = look.color(ColorSlot::TileBorder);
    let owners = [color(ColorSlot::Player1), color(ColorSlot::Player2)];
    let raised = look.tile_style == TileStyle::Raised;

    let mut svg = String::new();
    let _ = write!(
        svg,
        r##"<svg xmlns="http://www.w3.org/2000/svg" width="{size}" height="{size}" viewBox="0 0 {total} {total}" font-family="{FONT_FAMILY}">"##
    );
    let _ = write!(
        svg,
        r##"<defs><clipPath id="tile"><rect width="{square}" height="{square}" rx="4"/></clipPath><linearGradient id="sheen" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#ffffff" stop-opacity="0.32"/><stop offset="0.55" stop-color="#ffffff" stop-opacity="0"/><stop offset="1" stop-color="#000000" stop-opacity="0.05"/></linearGradient><filter id="shadow" x="-20%" y="-20%" width="140%" height="140%"><feGaussianBlur stdDeviation="1"/></filter></defs>"##
    );
    let _ = write!(
        svg,
        r##"<rect width="{total}" height="{total}" fill="{}"/>"##,
        palette.panel
    );
    let origin = MARGIN + gutter;
    let at = |index: usize| origin + index as f64 * (square + GAP);

    if look.coordinates {
        let _ = write!(
            svg,
            r##"<g fill="{}" font-size="12" font-weight="600">"##,
            palette.muted
        );
        for col in 0..dim {
            let letter = crate::appearance::board_label(col, false, look.letter_rows);
            let _ = write!(
                svg,
                r##"<text x="{}" y="{}" text-anchor="middle">{letter}</text>"##,
                at(col) + square / 2.0,
                MARGIN + GUTTER - 3.0 - BASELINE_ABOVE_FOOT * 12.0
            );
        }
        for row in 0..dim {
            let _ = write!(
                svg,
                r##"<text x="{}" y="{}" text-anchor="end">{}</text>"##,
                MARGIN + GUTTER - 3.0,
                at(row) + square / 2.0 + BASELINE_BELOW_MIDDLE * 12.0,
                crate::appearance::board_label(row, true, look.letter_rows)
            );
        }
        svg.push_str("</g>");
    }

    for row in 0..dim {
        for col in 0..dim {
            let (x, y) = (at(col), at(row));
            let Some(tile) = position.tile(row, col) else {
                let bonus = if dim == layout.dim() {
                    layout.bonus(row, col)
                } else {
                    Bonus::None
                };
                let index = match bonus {
                    Bonus::None => 0,
                    Bonus::TripleWord => 1,
                    Bonus::DoubleWord => 2,
                    Bonus::TripleLetter => 3,
                    Bonus::DoubleLetter => 4,
                    Bonus::QuadrupleWord => 5,
                    Bonus::QuadrupleLetter => 6,
                    Bonus::Brick => 7,
                };
                let label = if dim == layout.dim() && (row, col) == layout.start {
                    "★"
                } else {
                    crate::board_layouts::bonus_label(bonus)
                };
                // Plain premium squares take the plain square's fill and
                // its muted label; a brick is no premium square.
                let plain = look.premium_style == PremiumStyle::Plain && bonus != Bonus::Brick;
                let (fill, text) = if plain {
                    palette.squares[0]
                } else {
                    palette.squares[index]
                };
                let _ = write!(
                    svg,
                    r##"<rect x="{x}" y="{y}" width="{square}" height="{square}" rx="3" fill="{fill}"/>"##
                );
                let label_size = if label == "★" {
                    start_size
                } else {
                    label_size
                };
                if label == "★" || (look.premium_labels && !label.is_empty()) {
                    let _ = write!(
                        svg,
                        r##"<text x="{}" y="{}" text-anchor="middle" font-size="{label_size}" font-weight="600" fill="{text}">{label}</text>"##,
                        x + square / 2.0,
                        y + square / 2.0 + BASELINE_BELOW_MIDDLE * label_size
                    );
                }
                continue;
            };

            let last = picture.last.contains(&(row, col));
            let owner = tile.owner.filter(|owner| *owner < 2);
            let marked = |mark: TileOwner| look.tile_owner == mark && owner.is_some();
            let owner_color = owner.map(|owner| owners[owner].clone()).unwrap_or_default();
            let mut face = if last {
                TILE_LAST.to_string()
            } else {
                tile_face.clone()
            };
            if marked(TileOwner::Tint) && !last {
                face = mix(&owner_color, "#ffffff", 0.4);
            } else if tile.blank && look.blank_mark == BlankMark::TintedTile {
                face = mix(&face, &blank_mark, 0.74);
            }
            // The owner's strip, band or ring replaces the tile's relief
            // and border, as their box shadows do in the app.
            let owner_inset =
                marked(TileOwner::Strip) || marked(TileOwner::Top) || marked(TileOwner::Ring);

            let _ = write!(svg, r##"<g transform="translate({x} {y})">"##);
            if raised {
                let _ = write!(
                    svg,
                    r##"<rect y="1" width="{square}" height="{square}" rx="4" fill="#000000" fill-opacity="0.45" filter="url(#shadow)"/>"##
                );
            }
            let _ = write!(
                svg,
                r##"<rect width="{square}" height="{square}" rx="4" fill="{face}"/>"##
            );
            if raised {
                let _ = write!(
                    svg,
                    r##"<rect width="{square}" height="{square}" rx="4" fill="url(#sheen)"/>"##
                );
            }
            svg.push_str(r##"<g clip-path="url(#tile)">"##);
            if owner_inset {
                if marked(TileOwner::Strip) {
                    let _ = write!(
                        svg,
                        r##"<rect y="{}" width="{square}" height="3" fill="{owner_color}"/>"##,
                        square - 3.0
                    );
                } else if marked(TileOwner::Top) {
                    let _ = write!(
                        svg,
                        r##"<rect width="{square}" height="3" fill="{owner_color}"/>"##
                    );
                } else {
                    let _ = write!(
                        svg,
                        r##"<rect x="1" y="1" width="{}" height="{}" rx="3" fill="none" stroke="{owner_color}" stroke-width="2"/>"##,
                        square - 2.0,
                        square - 2.0
                    );
                }
            } else {
                if raised {
                    let _ = write!(
                        svg,
                        r##"<rect y="{}" width="{square}" height="3" fill="#000000" fill-opacity="0.22"/><rect width="{square}" height="1" fill="#ffffff" fill-opacity="0.6"/>"##,
                        square - 3.0
                    );
                }
                if let Some(border) = border.as_ref() {
                    let _ = write!(
                        svg,
                        r##"<rect x="0.75" y="0.75" width="{}" height="{}" rx="3.25" fill="none" stroke="{border}" stroke-width="1.5"/>"##,
                        square - 1.5,
                        square - 1.5
                    );
                }
            }
            if marked(TileOwner::Corner) {
                let _ = write!(
                    svg,
                    r##"<path d="M0 0H{corner}L0 {corner}Z" fill="{owner_color}"/>"##
                );
            }
            svg.push_str("</g>");

            // The letter, centred above the tile's foot (below its band).
            let top = if marked(TileOwner::Top) { 2.0 } else { 0.0 };
            let middle = (top + square - 3.0) / 2.0;
            let letter = if tile.blank && look.blank_lowercase {
                tile.letter.to_lowercase()
            } else {
                tile.letter.to_uppercase()
            };
            let mut letter_size = tile_size;
            let mut letter_color = tile_text.clone();
            if tile.blank {
                let mark_scale = f64::from(look.blank_mark_width.clamp(25, 800)) / 100.0;
                match look.blank_mark {
                    BlankMark::ColorOnly => letter_color = blank_text.clone(),
                    BlankMark::ThinCircle | BlankMark::TintedDisc => {
                        letter_size = tile_size * 0.78;
                        letter_color = blank_text.clone();
                        let disc = look.blank_mark == BlankMark::TintedDisc;
                        let radius = letter_size * if disc { 1.5 } else { 1.45 } / 2.0;
                        if disc {
                            let _ = write!(
                                svg,
                                r##"<circle cx="{}" cy="{middle}" r="{radius}" fill="{blank_mark}" fill-opacity="0.22"/>"##,
                                square / 2.0
                            );
                        } else {
                            let stroke = (letter_size * 0.075 * mark_scale).max(1.0);
                            let _ = write!(
                                svg,
                                r##"<circle cx="{}" cy="{middle}" r="{}" fill="none" stroke="{blank_mark}" stroke-width="{stroke}"/>"##,
                                square / 2.0,
                                radius - stroke / 2.0
                            );
                        }
                    }
                    BlankMark::InsetSquare => {
                        let inset = (square * 0.09).round();
                        let stroke = (tile_size * 0.08 * mark_scale).round().max(1.0);
                        let _ = write!(
                            svg,
                            r##"<rect x="{}" y="{}" width="{}" height="{}" rx="3" fill="none" stroke="{blank_mark}" stroke-width="{stroke}"/>"##,
                            inset + stroke / 2.0,
                            inset + stroke / 2.0,
                            square - 2.0 * inset - stroke,
                            square - 2.0 * inset - stroke
                        );
                    }
                    BlankMark::TintedTile => {}
                }
            }
            let _ = write!(
                svg,
                r##"<text x="{}" y="{}" text-anchor="middle" font-family="{tile_family}, {FONT_FAMILY}" font-size="{letter_size}" font-weight="800" fill="{letter_color}">{}</text>"##,
                square / 2.0,
                middle + BASELINE_BELOW_MIDDLE * letter_size,
                escaped(&letter)
            );
            let score = picture
                .distribution
                .as_ref()
                .filter(|_| !tile.blank)
                .map(|distribution| distribution.tile_score(&tile.letter, false));
            if let Some(score) = score {
                let right = if marked(TileOwner::Ring) { 3.0 } else { 2.0 };
                let foot = if marked(TileOwner::Strip) { 5.0 } else { 3.0 };
                let _ = write!(
                    svg,
                    r##"<text x="{}" y="{}" text-anchor="end" font-family="{value_family}, {FONT_FAMILY}" font-size="{value_size}" font-weight="600" fill="{tile_value}">{score}</text>"##,
                    square - right,
                    square - foot - BASELINE_ABOVE_FOOT * value_size
                );
            }
            svg.push_str("</g>");
        }
    }
    svg.push_str("</svg>");
    svg
}

/// Saves the board picture to `path`, `size` pixels square: a JPEG when
/// its name ends `.jpg` or `.jpeg`, else a PNG.
pub fn save_board_image(picture: &BoardPicture, size: u32, path: &Path) -> Result<(), String> {
    let size = size.clamp(100, 8000);
    save_svg(&board_svg(picture, size), size, size, path)
}

/// Draws `svg`, `width` by `height` pixels, and saves it to `path`: a
/// JPEG when its name ends `.jpg` or `.jpeg`, else a PNG. It is written
/// beside the file and moved over it, so a scene reading it never gets
/// half a picture.
pub(super) fn save_svg(svg: &str, width: u32, height: u32, path: &Path) -> Result<(), String> {
    let failed = |error: &dyn std::fmt::Display| {
        tr!(
            "Couldn't write {file}: {error}",
            file = path.display(),
            error
        )
    };
    let resolvers = usvg::Resolvers {
        font: &*FONTS,
        ..usvg::Resolvers::default()
    };
    let tree = usvg::Tree::from_str(svg, &usvg::Options::default(), &resolvers)
        .map_err(|error| failed(&error))?;
    // i18n: why a picture couldn't be written: it is too big to make.
    let too_big = tr!("no room for it");
    let mut pixmap = tiny_skia::Pixmap::new(width, height).ok_or_else(|| failed(&too_big))?;
    resvg::render(
        &tree,
        tiny_skia::Transform::identity(),
        &mut pixmap.as_mut(),
    );
    let jpeg = path
        .extension()
        .map(|extension| extension.to_string_lossy().to_lowercase())
        .is_some_and(|extension| extension == "jpg" || extension == "jpeg");
    let bytes = if jpeg {
        // The picture is opaque, so its premultiplied pixels are its own.
        let rgb: Vec<u8> = pixmap
            .data()
            .as_chunks::<4>()
            .0
            .iter()
            .flat_map(|pixel| [pixel[0], pixel[1], pixel[2]])
            .collect();
        let mut bytes = Vec::new();
        image::codecs::jpeg::JpegEncoder::new_with_quality(&mut bytes, 92)
            .encode(&rgb, width, height, image::ExtendedColorType::Rgb8)
            .map_err(|error| failed(&error))?;
        bytes
    } else {
        pixmap.encode_png().map_err(|error| failed(&error))?
    };
    let mut partial = path.as_os_str().to_owned();
    partial.push(".part");
    std::fs::write(&partial, bytes).map_err(|error| failed(&error))?;
    std::fs::rename(&partial, path).map_err(|error| failed(&error))
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::appearance::BoardLook;
    use magpie_client::types::{Distribution, DistributionLetter, Position};

    fn picture(look: BoardLook) -> BoardPicture {
        let cgp = "15/15/15/15/15/15/15/5CAt7/15/15/15/15/15/15/15 AEINRST/ 0/0 0";
        let mut owners = vec![vec![-1i8; 15]; 15];
        owners[7][5] = 0;
        owners[7][6] = 1;
        let position = Position::from_cgp(cgp, 0, Some(&owners)).unwrap();
        let letter = |letter: &str, score: i32| DistributionLetter {
            letter: letter.into(),
            blank: letter.to_lowercase(),
            count: 1,
            score,
            vowel: false,
        };
        BoardPicture {
            position,
            layout: magpie_client::types::BoardLayout::standard(),
            last: vec![(7, 5), (7, 6)],
            distribution: Some(Distribution {
                name: "english".into(),
                letters: vec![letter("A", 1), letter("C", 3), letter("T", 1)],
            }),
            look,
        }
    }

    #[test]
    fn the_board_is_drawn_with_its_tiles_and_labels() {
        let svg = board_svg(
            &picture(BoardLook {
                premium_labels: true,
                premium_style: PremiumStyle::Filled,
                ..BoardLook::default()
            }),
            800,
        );
        assert!(svg.starts_with("<svg") && svg.ends_with("</svg>"));
        assert!(svg.contains(DARK.squares[1].0));
        assert!(svg.contains(r#"width="800""#));
        // C, A, and the blank t, in lower case, with values but the blank's.
        assert!(svg.contains(">C</text>") && svg.contains(">A</text>"));
        assert!(svg.contains(">t</text>"));
        assert!(svg.contains(">3</text>"));
        assert!(svg.contains(">TW</text>") && svg.contains(">O</text>"));
        assert!(svg.contains(TILE_LAST));
        let plain = board_svg(
            &picture(BoardLook {
                premium_labels: false,
                premium_style: PremiumStyle::Plain,
                coordinates: false,
                blank_lowercase: false,
                light: true,
                ..BoardLook::default()
            }),
            800,
        );
        assert!(!plain.contains(">TW</text>") && !plain.contains(">O</text>"));
        // Plain premium squares: no bonus's fill.
        assert!(!plain.contains(LIGHT.squares[1].0));
        assert!(plain.contains(">T</text>") && plain.contains(LIGHT.panel));
        usvg::Tree::from_str(
            &plain,
            &usvg::Options::default(),
            &usvg::Resolvers::default(),
        )
        .unwrap();
    }

    /// The font files `text` is drawn from, wherever the picture has it as
    /// a text of its own.
    fn faces_of(group: &usvg::Group, text: &str, faces: &mut Vec<Vec<u8>>) {
        use usvg::FontResolver;
        for node in group.children() {
            match node {
                usvg::Node::Group(inner) => faces_of(inner, text, faces),
                usvg::Node::Text(node)
                    if node.chunks().iter().any(|chunk| chunk.text() == text) =>
                {
                    let glyphs = node
                        .layouted()
                        .iter()
                        .flat_map(|span| &span.positioned_glyphs);
                    faces.extend(
                        glyphs.map(|glyph| FONTS.load(glyph.font).unwrap().as_bytes().to_vec()),
                    );
                }
                _ => {}
            }
        }
    }

    #[test]
    fn the_tiles_letters_and_values_are_in_the_apps_faces() {
        let svg = board_svg(&picture(BoardLook::default()), 800);
        let resolvers = usvg::Resolvers {
            font: &*FONTS,
            ..usvg::Resolvers::default()
        };
        let tree = usvg::Tree::from_str(&svg, &usvg::Options::default(), &resolvers).unwrap();
        let face =
            |woff: &[u8]| woff2_patched::decode::convert_woff2_to_ttf(&mut &woff[..]).unwrap();
        let tiles = face(include_bytes!("../../assets/fonts/inter-tiles-800.woff2"));
        let values = face(include_bytes!("../../assets/fonts/inter-values-600.woff2"));
        // C is column C's label too, which is not a tile: the first.
        for (text, skipped, expected) in [("C", 1, &tiles), ("t", 0, &tiles)] {
            let mut faces = Vec::new();
            faces_of(tree.root(), text, &mut faces);
            assert_eq!(faces.len(), skipped + 1, "{text}");
            assert!(
                &faces[skipped] == expected,
                "{text} is not in the tiles' face"
            );
        }
        // The C's 3, after row 3's label.
        let mut faces = Vec::new();
        faces_of(tree.root(), "3", &mut faces);
        assert_eq!(faces.len(), 2);
        assert!(faces[1] == values, "3 is not in the values' face");
    }

    #[test]
    fn lettered_rows_swap_the_labels() {
        let usual = board_svg(&picture(BoardLook::default()), 800);
        let swapped = board_svg(
            &picture(BoardLook {
                letter_rows: true,
                ..BoardLook::default()
            }),
            800,
        );
        // Column O's label across the top, and row 15's down the side; or
        // with lettered rows, column 15 and row O.
        assert!(usual.contains(r#"text-anchor="middle">O</text>"#));
        assert!(usual.contains(r#"text-anchor="end">15</text>"#));
        assert!(swapped.contains(r#"text-anchor="middle">15</text>"#));
        assert!(swapped.contains(r#"text-anchor="end">O</text>"#));
        assert!(!swapped.contains(r#"text-anchor="end">15</text>"#));
    }

    #[test]
    fn the_picture_is_saved_as_png_or_jpeg() {
        let folder =
            std::env::temp_dir().join(format!("magpie-board-image-{}", std::process::id()));
        std::fs::create_dir_all(&folder).unwrap();
        let png = folder.join("board.png");
        save_board_image(&picture(BoardLook::default()), 300, &png).unwrap();
        let decoded = image::open(&png).unwrap();
        assert_eq!((decoded.width(), decoded.height()), (300, 300));
        let jpeg = folder.join("board.jpg");
        save_board_image(&picture(BoardLook::default()), 200, &jpeg).unwrap();
        assert_eq!(image::open(&jpeg).unwrap().width(), 200);
        assert!(!folder.join("board.jpg.part").exists());
        std::fs::remove_dir_all(&folder).unwrap();
    }
}
