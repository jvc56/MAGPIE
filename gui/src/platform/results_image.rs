//! Annotation mode's results image (desktop): the Engine tab shown's best
//! plays as a table, as SVG rasterized to a PNG or a JPEG
//! (board_image.rs's `save_svg`): a title, the columns' headings, then a
//! row a play, each with its lines of detail (plies, an endgame line, a
//! pre-endgame's draws) under it. It is laid out in units of a table about
//! 700 wide, then scaled to the width asked.

use super::board_image::{escaped, save_svg};
use super::{ResultsDetail, ResultsPicture};
use std::fmt::Write as _;
use std::path::Path;

/// The typeface: the system's sans serif, not the app's Inter, whose
/// faces it carries hold only a board's letters and digits.
const FONT_FAMILY: &str =
    "'Segoe UI', 'Helvetica Neue', Arial, 'Liberation Sans', Arimo, 'Noto Sans', 'DejaVu Sans', sans-serif";

/// The room round the table, between its columns, and its least width.
const PAD: f64 = 20.0;
const COLUMN_GAP: f64 = 22.0;
const LEAST_WIDTH: f64 = 480.0;
/// Font sizes, and the rows' heights.
const TITLE_SIZE: f64 = 20.0;
const HEAD_SIZE: f64 = 13.0;
const ROW_SIZE: f64 = 17.0;
const DETAIL_SIZE: f64 = 13.0;
const TITLE_HEIGHT: f64 = 34.0;
const HEAD_HEIGHT: f64 = 26.0;
const ROW_HEIGHT: f64 = 32.0;
const DETAIL_HEIGHT: f64 = 20.0;
/// A character's width at a font size of 1, wide enough for the widest
/// letters and digits, so columns never meet.
const CHARACTER: f64 = 0.62;
/// The height of the blank picture written with nothing to show.
const BLANK_HEIGHT: u32 = 40;

/// The theme's colors (assets/main.css): the background, a row's stripe,
/// the text, and the muted text.
struct Palette {
    panel: &'static str,
    stripe: &'static str,
    rule: &'static str,
    text: &'static str,
    muted: &'static str,
}

const DARK: Palette = Palette {
    panel: "#1c1f26",
    stripe: "#232732",
    rule: "#353b49",
    text: "#e6e8ee",
    muted: "#a3a9b7",
};

const LIGHT: Palette = Palette {
    panel: "#ffffff",
    stripe: "#f0f2f6",
    rule: "#d6dae2",
    text: "#1b1e24",
    muted: "#5b6270",
};

fn text_width(text: &str, size: f64) -> f64 {
    text.chars().count() as f64 * CHARACTER * size
}

/// A detail's cells as lines no wider than `room`: a grid's cells all on
/// one, a line's moves wrapped, a comma after each but the last.
fn wrapped(detail: &ResultsDetail, room: f64) -> Vec<String> {
    if detail.grid {
        return vec![String::new()];
    }
    let mut lines = Vec::new();
    let mut line = String::new();
    let count = detail.cells.len();
    for (index, cell) in detail.cells.iter().enumerate() {
        let piece = if index + 1 < count {
            format!("{cell},")
        } else {
            cell.clone()
        };
        let joined = if line.is_empty() {
            piece.clone()
        } else {
            format!("{line} {piece}")
        };
        if !line.is_empty() && text_width(&joined, DETAIL_SIZE) > room {
            lines.push(std::mem::take(&mut line));
            line = piece;
        } else {
            line = joined;
        }
    }
    if !line.is_empty() || lines.is_empty() {
        lines.push(line);
    }
    lines
}

/// The picture as an SVG document `width` pixels wide, and its height in
/// pixels.
pub fn results_svg(picture: &ResultsPicture, width: u32) -> (String, u32) {
    let palette = if picture.light { &LIGHT } else { &DARK };
    // Each column as wide as its widest cell or heading.
    let widths: Vec<f64> = picture
        .columns
        .iter()
        .enumerate()
        .map(|(column, (heading, _))| {
            let widest = picture
                .rows
                .iter()
                .filter_map(|row| row.cells.get(column))
                .map(|cell| text_width(cell, ROW_SIZE))
                .fold(text_width(heading, HEAD_SIZE), f64::max);
            widest + COLUMN_GAP
        })
        .collect();
    let table: f64 = widths.iter().sum::<f64>() - COLUMN_GAP;
    // The details start under the play, the second column (the first is
    // its rank), after a label as wide as the widest.
    let detail_x = PAD + widths.first().copied().unwrap_or(0.0);
    let details = || picture.rows.iter().flat_map(|row| row.details.iter());
    let label_width = details()
        .map(|detail| text_width(&detail.label, DETAIL_SIZE))
        .fold(0.0, f64::max)
        + 12.0;
    let grid_cell = details()
        .filter(|detail| detail.grid)
        .flat_map(|detail| detail.cells.iter())
        .map(|cell| text_width(cell, DETAIL_SIZE))
        .fold(0.0, f64::max)
        + 14.0;
    let grid_width = details()
        .filter(|detail| detail.grid)
        .map(|detail| detail.cells.len() as f64 * grid_cell)
        .fold(0.0, f64::max);
    let inner = table
        .max(text_width(&picture.title, TITLE_SIZE) * 0.9)
        .max(detail_x - PAD + label_width + grid_width)
        .max(LEAST_WIDTH);
    let total_width = inner + 2.0 * PAD;
    let line_room = (total_width - PAD - detail_x - label_width).max(160.0);

    // The rows, each with its details' lines, top to bottom.
    let mut body = String::new();
    let mut y = PAD + TITLE_HEIGHT;
    // The headings.
    let mut x = PAD;
    for ((heading, numeric), column_width) in picture.columns.iter().zip(&widths) {
        let (anchor, at) = if *numeric {
            ("end", x + column_width - COLUMN_GAP)
        } else {
            ("start", x)
        };
        let _ = write!(
            body,
            r##"<text x="{at:.1}" y="{:.1}" font-size="{HEAD_SIZE}" font-weight="600" fill="{}" text-anchor="{anchor}">{}</text>"##,
            y + HEAD_HEIGHT * 0.5 + 0.35 * HEAD_SIZE,
            palette.muted,
            escaped(heading)
        );
        x += column_width;
    }
    y += HEAD_HEIGHT;
    let _ = write!(
        body,
        r##"<rect x="{PAD}" y="{:.1}" width="{inner:.1}" height="1" fill="{}"/>"##,
        y - 1.0,
        palette.rule
    );
    for (row_index, row) in picture.rows.iter().enumerate() {
        let lines: Vec<(&ResultsDetail, Vec<String>)> = row
            .details
            .iter()
            .map(|detail| (detail, wrapped(detail, line_room)))
            .collect();
        let detail_lines: usize = lines.iter().map(|(_, lines)| lines.len()).sum();
        let height = ROW_HEIGHT
            + detail_lines as f64 * DETAIL_HEIGHT
            + if detail_lines > 0 { 6.0 } else { 0.0 };
        if row_index % 2 == 1 {
            let _ = write!(
                body,
                r##"<rect x="{}" y="{y:.1}" width="{:.1}" height="{height:.1}" rx="4" fill="{}"/>"##,
                PAD - 8.0,
                inner + 16.0,
                palette.stripe
            );
        }
        let mut x = PAD;
        for (column, column_width) in widths.iter().enumerate() {
            let cell = row.cells.get(column).map_or("", String::as_str);
            let numeric = picture
                .columns
                .get(column)
                .is_some_and(|(_, numeric)| *numeric);
            let (anchor, at) = if numeric {
                ("end", x + column_width - COLUMN_GAP)
            } else {
                ("start", x)
            };
            // The rank muted, the play bold.
            let (fill, weight) = match column {
                0 => (palette.muted, "400"),
                1 => (palette.text, "700"),
                _ => (palette.text, "400"),
            };
            let _ = write!(
                body,
                r##"<text x="{at:.1}" y="{:.1}" font-size="{ROW_SIZE}" font-weight="{weight}" fill="{fill}" text-anchor="{anchor}">{}</text>"##,
                y + ROW_HEIGHT * 0.5 + 0.35 * ROW_SIZE,
                escaped(cell)
            );
            x += column_width;
        }
        let mut line_y = y + ROW_HEIGHT;
        for (detail, wrapped) in lines {
            for (line_index, text) in wrapped.iter().enumerate() {
                let baseline = line_y + DETAIL_HEIGHT * 0.5 + 0.35 * DETAIL_SIZE;
                if line_index == 0 {
                    let _ = write!(
                        body,
                        r##"<text x="{detail_x:.1}" y="{baseline:.1}" font-size="{DETAIL_SIZE}" font-weight="600" fill="{}">{}</text>"##,
                        palette.muted,
                        escaped(&detail.label)
                    );
                }
                let start = detail_x + label_width;
                if detail.grid {
                    for (cell_index, cell) in detail.cells.iter().enumerate() {
                        let _ = write!(
                            body,
                            r##"<text x="{:.1}" y="{baseline:.1}" font-size="{DETAIL_SIZE}" fill="{}">{}</text>"##,
                            start + cell_index as f64 * grid_cell,
                            palette.text,
                            escaped(cell)
                        );
                    }
                } else {
                    let _ = write!(
                        body,
                        r##"<text x="{start:.1}" y="{baseline:.1}" font-size="{DETAIL_SIZE}" fill="{}">{}</text>"##,
                        palette.text,
                        escaped(text)
                    );
                }
                line_y += DETAIL_HEIGHT;
            }
        }
        y += height;
    }
    let total_height = y + PAD;
    let scale = f64::from(width) / total_width;
    let pixel_height = (total_height * scale).ceil().max(1.0) as u32;
    let mut svg = String::new();
    let _ = write!(
        svg,
        r##"<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{pixel_height}" viewBox="0 0 {total_width:.1} {:.1}" font-family="{FONT_FAMILY}">"##,
        f64::from(pixel_height) / scale
    );
    let _ = write!(
        svg,
        r##"<rect width="100%" height="100%" fill="{}"/>"##,
        palette.panel
    );
    let _ = write!(
        svg,
        r##"<text x="{PAD}" y="{:.1}" font-size="{TITLE_SIZE}" font-weight="700" fill="{}">{}</text>"##,
        PAD + TITLE_SIZE * 0.85,
        palette.text,
        escaped(&picture.title)
    );
    svg.push_str(&body);
    svg.push_str("</svg>");
    (svg, pixel_height)
}

/// Saves the results image to `path`, `width` pixels wide and as tall as
/// it needs; with nothing to show, a blank strip (clear in a PNG), so a
/// scene shows no results that are not the game's.
pub fn save_results_image(
    picture: Option<&ResultsPicture>,
    width: u32,
    path: &Path,
) -> Result<(), String> {
    let width = width.clamp(100, 8000);
    let (svg, height) = match picture {
        Some(picture) => results_svg(picture, width),
        None => (
            format!(
                r##"<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{BLANK_HEIGHT}"></svg>"##
            ),
            BLANK_HEIGHT,
        ),
    };
    save_svg(&svg, width, height.min(20000), path)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::platform::ResultsRow;
    use resvg::usvg;

    fn picture() -> ResultsPicture {
        ResultsPicture {
            title: "Sim · 2 plies · 4,000 iterations".into(),
            columns: vec![
                ("#".into(), true),
                ("Play".into(), false),
                ("Score".into(), true),
                ("Win %".into(), true),
            ],
            rows: vec![
                ResultsRow {
                    cells: vec!["1".into(), "8D RETAINS".into(), "66".into(), "61.2".into()],
                    details: vec![ResultsDetail {
                        label: "Score".into(),
                        cells: vec!["P1 31.0".into(), "P2 28.4".into()],
                        grid: true,
                    }],
                },
                ResultsRow {
                    cells: vec!["2".into(), "8G RETAINS".into(), "64".into(), "58.9".into()],
                    details: vec![ResultsDetail {
                        label: "Line".into(),
                        cells: (0..30).map(|turn| format!("{turn}A WORD")).collect(),
                        grid: false,
                    }],
                },
            ],
            light: false,
        }
    }

    #[test]
    fn the_results_are_drawn_with_their_plays_and_details() {
        let (svg, height) = results_svg(&picture(), 1000);
        assert!(svg.contains("8D RETAINS"));
        assert!(svg.contains("P2 28.4"));
        assert!(svg.contains("Sim · 2 plies"));
        assert!(height > 100);
        usvg::Tree::from_str(&svg, &usvg::Options::default(), &usvg::Resolvers::default())
            .expect("an SVG document");
    }

    #[test]
    fn a_long_line_wraps() {
        let detail = &picture().rows[1].details[0];
        let lines = wrapped(detail, 300.0);
        assert!(lines.len() > 1);
        assert!(lines[0].ends_with(','));
        assert_eq!(lines.join(" ").matches("WORD").count(), 30);
    }

    #[test]
    fn the_image_is_saved_or_a_blank_one() {
        let folder = std::env::temp_dir().join(format!("results-image-{}", std::process::id()));
        std::fs::create_dir_all(&folder).unwrap();
        let path = folder.join("results.png");
        save_results_image(Some(&picture()), 600, &path).unwrap();
        assert_eq!(image::open(&path).unwrap().width(), 600);
        save_results_image(None, 600, &path).unwrap();
        assert_eq!(image::open(&path).unwrap().height(), BLANK_HEIGHT);
        std::fs::remove_dir_all(&folder).unwrap();
    }
}
