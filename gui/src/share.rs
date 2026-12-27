//! Share links (D18): copy a link to the position shown or the whole game,
//! and open one, from the page's address, the desktop app's launch
//! argument, or pasted into the Share dialog.

use crate::state::AppState;
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::{
    read_shared_link, shareable_distribution, GameRecord, ShareKind, SharedLink,
};

/// The position's CGP with the rack shown for the player on turn, which may
/// be typed and not yet in the record (the CGP lists that player's rack
/// first).
fn with_rack(cgp: &str, rack: &str) -> String {
    let mut fields: Vec<String> = cgp.split_whitespace().map(str::to_string).collect();
    if rack.is_empty() || fields.len() < 2 {
        return cgp.to_string();
    }
    let other = fields[1]
        .split_once('/')
        .map_or("", |(_, other)| other)
        .to_string();
    fields[1] = format!("{rack}/{other}");
    fields.join(" ")
}

impl AppState {
    /// Whether the game shown can be shared: links know English tiles only.
    pub fn can_share(&self) -> bool {
        let record = self.record.read();
        let Some(record) = record.as_ref() else {
            return false;
        };
        self.lexica.read().iter().any(|lexicon| {
            lexicon.name == record.lexicon && shareable_distribution(&lexicon.distribution)
        })
    }

    /// A link to the position shown or the whole game. A running analysis
    /// stops first: the codecs generate moves.
    pub async fn make_share_link(self, kind: ShareKind) -> Result<String, String> {
        let engine = self.engine().ok_or(tr!("The engine isn't ready."))?;
        let record = self
            .record
            .read()
            .clone()
            .ok_or(tr!("There's no game to share."))?;
        if !self.can_share() {
            return Err(tr!(
                "Share links work for English lexica only, not {lexicon}.",
                lexicon = record.lexicon
            ));
        }
        // A link has the standard board, whose scores it gives.
        if let Some(layout) = &record.layout {
            return Err(tr!(
                "Share links are for the standard board only, not {layout}. Save the GCG to share the game.",
                layout = layout.name
            ));
        }
        self.stop_analysis();
        let text = match kind {
            ShareKind::Position => {
                let cgp = record
                    .positions
                    .get(*self.cursor.read())
                    .map(|position| position.cgp.clone())
                    .ok_or(tr!("There's no position to share."))?;
                with_rack(&cgp, &self.rack.read())
            }
            ShareKind::Game => record.gcg.clone(),
        };
        let link = engine
            .share_link(kind, &text, &record.lexicon)
            .await
            .map_err(|error| error.to_string())?;
        Ok(link.url())
    }

    /// Starts opening a pasted link, or says why it isn't one.
    pub fn open_link_text(self, text: &str) -> Result<(), String> {
        match read_shared_link(text)? {
            Some(link) => {
                self.open_shared_link(link, false);
                Ok(())
            }
            // i18n: xsp and xsg are the names of a share link's parts, as the link has them.
            None => Err(tr!("That isn't a MAGPIE share link: it has no xsp or xsg part.").into()),
        }
    }

    /// Opens the link the app was started with, if any; false when there is
    /// none, so the app restores its last game instead.
    pub fn open_startup_link(self) -> bool {
        let Some(text) = crate::platform::startup_link() else {
            return false;
        };
        match read_shared_link(&text) {
            Ok(Some(link)) => {
                self.open_shared_link(link, true);
                true
            }
            Ok(None) => false,
            Err(error) => {
                self.report(tr!("Couldn't open the shared link: {error}", error));
                false
            }
        }
    }

    /// Opens a position as a game starting there, or a game at its start.
    /// At startup, a link that fails falls back to the last game.
    fn open_shared_link(mut self, link: SharedLink, at_startup: bool) {
        let Some(engine) = self.engine() else { return };
        let settings = self.settings.read().clone();
        self.stop_analysis();
        self.busy.set(true);
        spawn_forever(async move {
            let opened = async {
                let text = engine.open_shared_link(&link).await?;
                let gcg = match link.kind {
                    ShareKind::Game => text,
                    ShareKind::Position => {
                        let lexicon = GameRecord::cgp_lexicon(&text)
                            .unwrap_or_else(|| settings.lexicon.clone());
                        let players = [settings.players[0].as_str(), settings.players[1].as_str()];
                        GameRecord::gcg_from_position(&text, &lexicon, players)
                    }
                };
                engine.import_gcg(&gcg, &settings.lexicon, None).await
            }
            .await;
            self.busy.set(false);
            match opened {
                Ok(record) => {
                    // The game left open last time, which the link takes
                    // the place of, stays in a tab of its own.
                    if at_startup {
                        if let Some(saved) = crate::persist::load_autosave() {
                            self.keep_unopened_game(saved);
                        }
                    }
                    self.end_live_work();
                    self.play.set(None);
                    self.show_new_record(record, 0);
                }
                Err(error) => {
                    self.report(tr!("Couldn't open the shared link: {error}", error));
                    if at_startup {
                        self.restore_or_new_game();
                    }
                }
            }
            if at_startup {
                // A reload restores the game as it is now, not the link.
                crate::platform::forget_startup_link();
            }
        });
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn puts_the_shown_rack_first() {
        let cgp = "15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 AB/CD 0/0 0 lex CSW24;";
        assert_eq!(
            with_rack(cgp, "EFG"),
            "15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 EFG/CD 0/0 0 lex CSW24;"
        );
        assert_eq!(with_rack(cgp, ""), cgp);
    }
}

impl AppState {
    /// Saves the game shown: over the file it was saved to last (desktop),
    /// else as a new file. The window's title says it is saved: its `*`
    /// goes.
    pub fn save_gcg(mut self) {
        let Some(record) = self.record.read().clone() else {
            return;
        };
        let Some(path) = self.saved_path.read().clone() else {
            self.save_gcg_as();
            return;
        };
        match crate::platform::write_text_file(&path, &record.gcg) {
            Ok(()) => self.saved_game.set(Some(record)),
            Err(error) => self.report(error),
        }
    }

    /// Saves the game shown as a new GCG file: a save dialog on desktop (in
    /// the folder used last), a download on the web. Save then writes to
    /// that file.
    pub fn save_gcg_as(mut self) {
        let Some(record) = self.record.read().clone() else {
            return;
        };
        let name = gcg_file_name(&record.players, crate::platform::now_ms());
        spawn_forever(async move {
            match crate::platform::save_text_file(&name, "gcg", record.gcg.clone()).await {
                Ok(Some(path)) => {
                    self.saved_path.set(Some(path));
                    self.saved_game.set(Some(record));
                }
                Ok(None) => {}
                Err(error) => self.report(error),
            }
        });
    }
}

/// A GCG file's name: the players' names and the date, as
/// `Alice-vs-Bob-2026-12-11.gcg`.
pub fn gcg_file_name(players: &[String], now_ms: f64) -> String {
    let names: Vec<String> = players
        .iter()
        .map(|player| {
            player
                .chars()
                .map(|c| if c.is_alphanumeric() { c } else { '-' })
                .collect::<String>()
                .trim_matches('-')
                .to_string()
        })
        .filter(|name| !name.is_empty())
        .collect();
    let (year, month, day) = civil_date((now_ms / 86_400_000.0).floor() as i64);
    let date = format!("{year:04}-{month:02}-{day:02}");
    if names.is_empty() {
        format!("game-{date}.gcg")
    } else {
        format!("{}-{date}.gcg", names.join("-vs-"))
    }
}

/// The year, month and day of a day counted from 1970-01-01 (Howard
/// Hinnant's civil_from_days).
fn civil_date(days: i64) -> (i64, u32, u32) {
    let shifted = days + 719_468;
    let era = shifted.div_euclid(146_097);
    let day_of_era = shifted.rem_euclid(146_097);
    let year_of_era =
        (day_of_era - day_of_era / 1460 + day_of_era / 36_524 - day_of_era / 146_096) / 365;
    let day_of_year = day_of_era - (365 * year_of_era + year_of_era / 4 - year_of_era / 100);
    let month_index = (5 * day_of_year + 2) / 153;
    let day = (day_of_year - (153 * month_index + 2) / 5 + 1) as u32;
    let month = if month_index < 10 {
        month_index + 3
    } else {
        month_index - 9
    } as u32;
    let year = year_of_era + era * 400 + i64::from(month <= 2);
    (year, month, day)
}

#[cfg(test)]
mod file_name_tests {
    use super::*;

    #[test]
    fn names_carry_the_players_and_the_date() {
        // 2026-12-11 00:00 UTC.
        let now = 1_796_947_200_000.0;
        assert_eq!(civil_date(0), (1970, 1, 1));
        assert_eq!(
            gcg_file_name(&["Alice B".into(), "Bob".into()], now),
            "Alice-B-vs-Bob-2026-12-11.gcg"
        );
        assert_eq!(gcg_file_name(&[], now), "game-2026-12-11.gcg");
    }
}
