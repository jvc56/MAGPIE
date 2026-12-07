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
        let engine = self.engine().ok_or("The engine isn't ready.")?;
        let record = self
            .record
            .read()
            .clone()
            .ok_or("There's no game to share.")?;
        if !self.can_share() {
            return Err(format!(
                "Share links work for English lexica only, not {}.",
                record.lexicon
            ));
        }
        self.stop_analysis();
        let text = match kind {
            ShareKind::Position => {
                let cgp = record
                    .positions
                    .get(*self.cursor.read())
                    .map(|position| position.cgp.clone())
                    .ok_or("There's no position to share.")?;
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
            None => Err("That isn't a MAGPIE share link: it has no xsp or xsg part.".into()),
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
                self.report(format!("Couldn't open the shared link: {error}"));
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
                    self.play.set(None);
                    self.show_new_record(record, 0);
                    self.message.set(Some(match link.kind {
                        ShareKind::Position => "Shared position opened.".into(),
                        ShareKind::Game => "Shared game opened.".into(),
                    }));
                }
                Err(error) => {
                    self.report(format!("Couldn't open the shared link: {error}"));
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
