//! The Load box's preview: which game a cross-tables or Woogles id or link,
//! or a GCG's URL, is, looked up as it is typed or pasted and shown under
//! the box before it loads (components/toolbar.rs). The lookup downloads
//! the game's GCG as Load does, so Load then opens that text instead of
//! downloading it again; a cross-tables game also gets its players' full
//! names, event, round and date from cross-tables' own API.

/// Where a typed game comes from, by the rules the command line's `load`
/// reads it by (get_gcg.c, the web worker's fetchGcg), and cross-tables'
/// game pages: only the sources that are downloaded get a preview.
#[derive(Clone, Debug, PartialEq)]
pub enum RemoteSource {
    /// A cross-tables annotated game, by its number.
    CrossTables(u64),
    /// A woogles.io game, by its id.
    Woogles(String),
    /// Any other URL, of a GCG file.
    Url(String),
}

impl RemoteSource {
    /// The cross-tables annotated game whose details a preview shows: a
    /// cross-tables game's, or the one cross-tables' own GCG link
    /// (xt-firebase's annotatedGcg?id=N) downloads.
    pub fn cross_tables_id(&self) -> Option<u64> {
        match self {
            RemoteSource::CrossTables(id) => Some(*id),
            RemoteSource::Url(url)
                if url.contains("xt-firebase.cloudfunctions.net/annotatedGcg") =>
            {
                number_after(url, "id=")
            }
            _ => None,
        }
    }
}

/// The shortest bare id taken for a Woogles game's: theirs are 10 letters
/// and digits, and a shorter word typed on the way to a path or a link
/// isn't worth a lookup.
const WOOGLES_ID_MIN_LEN: usize = 8;

/// Where `text` would be downloaded from by Load, or `None` for a path, a
/// CGP, a share link or anything else read where it is.
pub fn remote_source(text: &str) -> Option<RemoteSource> {
    let text = text.trim();
    // A MAGPIE share link opens where it is.
    if text.is_empty() || matches!(magpie_client::types::read_shared_link(text), Ok(Some(_))) {
        return None;
    }
    if text.bytes().all(|byte| byte.is_ascii_digit()) {
        return text
            .parse()
            .ok()
            .filter(|id| *id > 0)
            .map(RemoteSource::CrossTables);
    }
    if let Some((id, _)) = cross_tables_page(text) {
        return Some(RemoteSource::CrossTables(id));
    }
    if text.contains("cross-tables.com/annotated.php?u=") {
        return number_after(text, "annotated.php?u=").map(RemoteSource::CrossTables);
    }
    if let Some(at) = text.find("woogles.io/game/") {
        let id: String = text[at + "woogles.io/game/".len()..]
            .chars()
            .take_while(char::is_ascii_alphanumeric)
            .collect();
        return (!id.is_empty()).then_some(RemoteSource::Woogles(id));
    }
    if let Some(rest) = without_scheme(text) {
        // A link still being typed has no host yet.
        return rest
            .contains('.')
            .then(|| RemoteSource::Url(text.to_string()));
    }
    (text.len() >= WOOGLES_ID_MIN_LEN && text.bytes().all(|byte| byte.is_ascii_alphanumeric()))
        .then(|| RemoteSource::Woogles(text.to_string()))
}

/// What Load fetches for `text`, and the position it opens at (before
/// that event; `None`, its end). A cross-tables game page's link
/// (cross-tables.com/annotated/N) is fetched as its game's number, as
/// the engine takes it, and its #M opens after the game's first M events,
/// as the page counts them: each GCG line that starts with ">", plays,
/// exchanges, passes, challenges and the end's rack points alike.
/// Anything else is fetched as it is typed.
pub fn load_target(text: &str) -> (String, Option<usize>) {
    let text = text.trim();
    match cross_tables_page(text) {
        Some((id, at)) => (id.to_string(), at),
        None => (text.to_string(), None),
    }
}

/// A cross-tables game page's game and #N:
/// [http[s]://][www.]cross-tables.com/annotated/N[/][?...][#M]. A classic
/// game's page (?classic=1) is another game numbered alike, which Load
/// can't download, so it isn't one.
fn cross_tables_page(text: &str) -> Option<(u64, Option<usize>)> {
    let rest = without_scheme(text).unwrap_or(text);
    let rest = rest.strip_prefix("www.").unwrap_or(rest);
    let rest = rest.strip_prefix("cross-tables.com/annotated/")?;
    let digits: String = rest.chars().take_while(char::is_ascii_digit).collect();
    let id = digits.parse().ok().filter(|id| *id > 0)?;
    let rest = &rest[digits.len()..];
    let (before_hash, hash) = rest.split_once('#').unwrap_or((rest, ""));
    let before_hash = before_hash.strip_prefix('/').unwrap_or(before_hash);
    if !(before_hash.is_empty() || before_hash.starts_with('?'))
        || before_hash.contains("classic=1")
    {
        return None;
    }
    Some((id, hash.parse().ok()))
}

/// What follows `http://` or `https://`, in any case.
fn without_scheme(text: &str) -> Option<&str> {
    let lower = text.get(..8).unwrap_or(text).to_ascii_lowercase();
    if lower.starts_with("https://") {
        Some(&text[8..])
    } else if lower.starts_with("http://") {
        Some(&text[7..])
    } else {
        None
    }
}

/// The positive number right after `key` in `text`.
fn number_after(text: &str, key: &str) -> Option<u64> {
    let at = text.find(key)? + key.len();
    let digits: String = text[at..]
        .chars()
        .take_while(char::is_ascii_digit)
        .collect();
    digits.parse().ok().filter(|id| *id > 0)
}

/// The game a preview shows: its players, final (or latest) scores, and
/// where and when it was played when the source says.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct GameSummary {
    pub players: [String; 2],
    pub scores: Option<[i32; 2]>,
    pub lexicon: Option<String>,
    pub event: Option<String>,
    pub round: Option<u32>,
    pub date: Option<String>,
    /// Where it comes from, when the details don't say: "Woogles", a
    /// GCG's site.
    pub site: Option<String>,
}

impl GameSummary {
    /// The players, scores and lexicon a GCG's text gives: each `#player`
    /// line's full name (its nickname when it has none), and each player's
    /// last cumulative score.
    pub fn from_gcg(text: &str) -> Self {
        let mut summary = GameSummary::default();
        let mut nicknames = [String::new(), String::new()];
        let mut scores: [Option<i32>; 2] = [None, None];
        for line in text.lines() {
            let line = line.trim();
            for (index, header) in ["#player1 ", "#player2 "].iter().enumerate() {
                if let Some(rest) = line.strip_prefix(header) {
                    let rest = rest.trim();
                    let (nickname, name) =
                        rest.split_once(char::is_whitespace).unwrap_or((rest, ""));
                    nicknames[index] = nickname.to_string();
                    summary.players[index] = if name.trim().is_empty() {
                        nickname.to_string()
                    } else {
                        name.trim().to_string()
                    };
                }
            }
            // A GCG's own title names its event ("Chorlton Invitational -
            // Round 7 - 2026-10-31"), when no site says better.
            if let Some(title) = line.strip_prefix("#title ") {
                summary.event = Some(title.trim().to_string()).filter(|title| !title.is_empty());
            }
            if let Some(lexicon) = line.strip_prefix("#lexicon ") {
                summary.lexicon =
                    Some(lexicon.trim().to_string()).filter(|lexicon| !lexicon.is_empty());
            }
            // ">nick: RACK POS WORD +score total": the total is the event's
            // last number, for plays, exchanges and end-of-game points alike.
            if let Some(event) = line.strip_prefix('>') {
                let Some((nickname, rest)) = event.split_once(':') else {
                    continue;
                };
                let Some(index) = nicknames.iter().position(|known| known == nickname.trim())
                else {
                    continue;
                };
                if let Some(total) = rest
                    .split_whitespace()
                    .last()
                    .and_then(|word| word.parse().ok())
                {
                    scores[index] = Some(total);
                }
            }
        }
        if let [Some(first), Some(second)] = scores {
            summary.scores = Some([first, second]);
        }
        summary
    }

    /// Adds what cross-tables' API says of an annotated game
    /// (api.cross-tables.com/annotated.php): the players' full names, the
    /// tournament, its round and day, or a self-posted game's date. Its
    /// `error` is the game not being there.
    pub fn add_cross_tables(&mut self, json: &str) -> Result<(), String> {
        let value: serde_json::Value =
            serde_json::from_str(json).map_err(|_| "cross-tables sent no details".to_string())?;
        if let Some(error) = value.get("error").and_then(|error| error.as_str()) {
            return Err(error.trim_start_matches("error: ").to_string());
        }
        let text = |key: &str| {
            value
                .get(key)
                .and_then(|field| field.as_str())
                .map(str::trim)
                .filter(|field| !field.is_empty())
                .map(str::to_string)
        };
        for (index, key) in ["player1name", "player2name"].iter().enumerate() {
            if let Some(name) = text(key) {
                self.players[index] = name;
            }
        }
        // What cross-tables doesn't know, the GCG may.
        if let Some(event) = text("tourneyname") {
            self.event = Some(event);
        }
        self.round = text("round")
            .and_then(|round| round.parse().ok())
            .filter(|round| *round > 0);
        self.date = text("tourneytimestamp")
            .and_then(|seconds| seconds.parse::<i64>().ok())
            .map(|seconds| date_of_day(seconds.div_euclid(86_400)))
            .or_else(|| text("selfdate").and_then(|date| iso_date(&date)));
        if self.lexicon.is_none() {
            self.lexicon = text("lexicon");
        }
        Ok(())
    }

    /// "Joshua Castellano vs. Austin Shin".
    pub fn title(&self) -> String {
        let name = |index: usize| {
            if self.players[index].is_empty() {
                format!("Player {}", index + 1)
            } else {
                self.players[index].clone()
            }
        };
        format!("{} vs. {}", name(0), name(1))
    }

    /// "35th National Championship Finals · Round 4 · Jul 22, 2026 · CSW24
    /// · 509–487": what's known of it besides the players.
    pub fn details(&self) -> String {
        let mut parts = Vec::new();
        parts.extend(self.event.clone());
        parts.extend(self.round.map(|round| format!("Round {round}")));
        parts.extend(self.date.clone());
        if self.event.is_none() {
            parts.extend(self.site.clone());
        }
        parts.extend(self.lexicon.clone());
        parts.extend(
            self.scores
                .map(|[first, second]| format!("{first}–{second}")),
        );
        parts.join(" · ")
    }
}

/// Where a URL's GCG comes from, for a preview that has no event: its
/// host, without "www.".
pub fn site_of(source: &RemoteSource) -> Option<String> {
    match source {
        RemoteSource::CrossTables(_) => Some("cross-tables".into()),
        RemoteSource::Woogles(_) => Some("Woogles".into()),
        RemoteSource::Url(_) if source.cross_tables_id().is_some() => Some("cross-tables".into()),
        RemoteSource::Url(url) => {
            let rest = url.split_once("//").map_or(url.as_str(), |(_, rest)| rest);
            let host = rest.split(['/', '?', '#']).next().unwrap_or(rest);
            let host = host.strip_prefix("www.").unwrap_or(host);
            (!host.is_empty()).then(|| host.to_string())
        }
    }
}

/// cross-tables' API for an annotated game's details. It lets any site
/// read it, so the web build asks it too.
pub fn cross_tables_details_url(id: u64) -> String {
    format!("https://api.cross-tables.com/annotated.php?annotatedid={id}")
}

const MONTHS: [&str; 12] = [
    "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec",
];

/// "Jul 22, 2026" for a day counted from 1 January 1970 (UTC).
fn date_of_day(day: i64) -> String {
    // Howard Hinnant's civil_from_days.
    let z = day + 719_468;
    let era = z.div_euclid(146_097);
    let day_of_era = z - era * 146_097;
    let year_of_era =
        (day_of_era - day_of_era / 1460 + day_of_era / 36_524 - day_of_era / 146_096) / 365;
    let day_of_year = day_of_era - (365 * year_of_era + year_of_era / 4 - year_of_era / 100);
    let shifted_month = (5 * day_of_year + 2) / 153;
    let day_of_month = day_of_year - (153 * shifted_month + 2) / 5 + 1;
    let month = if shifted_month < 10 {
        shifted_month + 3
    } else {
        shifted_month - 9
    };
    let year = year_of_era + era * 400 + i64::from(month <= 2);
    format!("{} {day_of_month}, {year}", MONTHS[(month - 1) as usize])
}

/// "Jul 22, 2026" for "2026-07-22"; `None` for cross-tables' "0000-00-00".
fn iso_date(date: &str) -> Option<String> {
    let mut parts = date.split('-').map(|part| part.parse::<u32>().ok());
    let (Some(Some(year)), Some(Some(month)), Some(Some(day))) =
        (parts.next(), parts.next(), parts.next())
    else {
        return None;
    };
    (year > 0 && (1..=12).contains(&month) && (1..=31).contains(&day))
        .then(|| format!("{} {day}, {year}", MONTHS[(month - 1) as usize]))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn remote_sources_are_read_as_load_reads_them() {
        assert_eq!(
            remote_source(" 61241 "),
            Some(RemoteSource::CrossTables(61241))
        );
        assert_eq!(remote_source("0"), None);
        assert_eq!(
            remote_source("https://www.cross-tables.com/annotated.php?u=61241#12"),
            Some(RemoteSource::CrossTables(61241))
        );
        assert_eq!(
            remote_source("https://woogles.io/game/ebqzNXZoR5?turn=3"),
            Some(RemoteSource::Woogles("ebqzNXZoR5".into()))
        );
        assert_eq!(
            remote_source("ebqzNXZoR5"),
            Some(RemoteSource::Woogles("ebqzNXZoR5".into()))
        );
        // Too short for a Woogles id: a word on the way to something else.
        assert_eq!(remote_source("ebqz"), None);
        assert_eq!(
            remote_source("https://example.com/game.gcg"),
            Some(RemoteSource::Url("https://example.com/game.gcg".into()))
        );
        assert_eq!(remote_source("https://exa"), None);
        assert_eq!(remote_source("/Users/someone/game.gcg"), None);
        assert_eq!(remote_source("15/15/15 ABC/ 0/0 0 -lex CSW24"), None);
    }

    #[test]
    fn cross_tables_game_pages_load_their_game_at_their_event() {
        for link in [
            "https://www.cross-tables.com/annotated/62879#28",
            "http://www.cross-tables.com/annotated/62879#28",
            "https://cross-tables.com/annotated/62879#28",
            "www.cross-tables.com/annotated/62879#28",
            "cross-tables.com/annotated/62879/#28",
            " https://www.cross-tables.com/annotated/62879?tab=notes#28 ",
        ] {
            assert_eq!(load_target(link), ("62879".to_string(), Some(28)), "{link}");
            assert_eq!(
                remote_source(link),
                Some(RemoteSource::CrossTables(62879)),
                "{link}"
            );
        }
        assert_eq!(
            load_target("https://www.cross-tables.com/annotated/62879"),
            ("62879".to_string(), None)
        );
        assert_eq!(
            load_target("https://www.cross-tables.com/annotated/62879#0"),
            ("62879".to_string(), Some(0))
        );
        // A classic game is numbered apart; neither it nor a page that
        // isn't a game's is read as one.
        for other in [
            "https://www.cross-tables.com/annotated/62879?classic=1#3",
            "https://www.cross-tables.com/annotated/62879x",
            "https://www.cross-tables.com/annotated/",
        ] {
            assert_eq!(load_target(other).1, None, "{other}");
            assert_ne!(
                remote_source(other),
                Some(RemoteSource::CrossTables(62879)),
                "{other}"
            );
        }
        // Other links are loaded as they are typed.
        assert_eq!(load_target(" 62879 "), ("62879".to_string(), None));
        let firebase = "https://us-central1-xt-firebase.cloudfunctions.net/annotatedGcg?id=62879";
        assert_eq!(load_target(firebase), (firebase.to_string(), None));
        assert_eq!(
            remote_source(firebase),
            Some(RemoteSource::Url(firebase.into()))
        );
        assert_eq!(
            remote_source(firebase).and_then(|source| source.cross_tables_id()),
            Some(62879)
        );
        assert_eq!(
            site_of(&RemoteSource::Url(firebase.into())).as_deref(),
            Some("cross-tables")
        );
    }

    #[test]
    fn a_gcg_gives_its_players_lexicon_and_last_scores() {
        let gcg = "#character-encoding UTF-8\n#lexicon CSW24\n#player1 Josh Joshua Castellano\n#player2 Austin Austin\n>Josh: ADNOTWX 8G WOX +26 26\n>Austin: AAEHIMU 9H HUIA +23 23\n>Josh: NTT 15G T.NT +4 505\n>Josh: (EU) +4 509\n";
        let summary = GameSummary::from_gcg(gcg);
        assert_eq!(
            summary.players,
            ["Joshua Castellano".to_string(), "Austin".to_string()]
        );
        assert_eq!(summary.lexicon.as_deref(), Some("CSW24"));
        assert_eq!(summary.scores, Some([509, 23]));
        assert_eq!(summary.title(), "Joshua Castellano vs. Austin");
    }

    #[test]
    fn cross_tables_details_name_the_event_round_and_day() {
        let mut summary = GameSummary::from_gcg("#player1 Josh Josh\n#player2 Austin Austin\n");
        summary
            .add_cross_tables(
                r#"{"lexicon":"CSW24","player1name":"Joshua Castellano","player2name":"Austin Shin",
                   "tourneyname":"35th National Championship Finals","round":"4",
                   "tourneytimestamp":"1784696400","selfdate":"0000-00-00"}"#,
            )
            .unwrap();
        assert_eq!(summary.title(), "Joshua Castellano vs. Austin Shin");
        assert_eq!(
            summary.details(),
            "35th National Championship Finals · Round 4 · Jul 22, 2026 · CSW24"
        );
        let mut posted = GameSummary::default();
        posted
            .add_cross_tables(
                r#"{"player1name":"A","player2name":"B","round":"0","selfdate":"2025-03-09"}"#,
            )
            .unwrap();
        assert_eq!(posted.details(), "Mar 9, 2025");
        assert_eq!(
            GameSummary::default()
                .add_cross_tables(r#"{"error": "error: no annotated game with id=70000"}"#),
            Err("no annotated game with id=70000".into())
        );
    }

    #[test]
    fn a_gcgs_title_names_its_event_when_cross_tables_has_none() {
        // Game 62879's header and cross-tables' details for it.
        let mut summary = GameSummary::from_gcg(
            "#title Chorlton Invitational - Round 7 - 2026-10-31\n#lexicon CSW24\n#player1 Natalie_Zolty Natalie Zolty\n#player2 Jason_Carney Jason Carney\n>Natalie_Zolty: IPU H7 PIU +10 10\n>Jason_Carney: ?NNO K13 NON +15 445\n>Natalie_Zolty: (?) +0 428\n",
        );
        summary
            .add_cross_tables(
                r#"{"player1name":"Natalie Zolty","player2name":"Jason Carney","tourneyname":null,
                   "round":"0","tourneytimestamp":null,"selfdate":"0000-00-00","lexicon":"CSW24"}"#,
            )
            .unwrap();
        assert_eq!(summary.title(), "Natalie Zolty vs. Jason Carney");
        assert_eq!(
            summary.details(),
            "Chorlton Invitational - Round 7 - 2026-10-31 · CSW24 · 428–445"
        );
    }

    #[test]
    fn days_become_dates() {
        assert_eq!(date_of_day(0), "Jan 1, 1970");
        assert_eq!(date_of_day(20_656), "Jul 22, 2026");
        assert_eq!(date_of_day(11_016), "Feb 29, 2000");
        assert_eq!(iso_date("0000-00-00"), None);
    }

    #[test]
    fn a_url_preview_names_its_site() {
        assert_eq!(
            site_of(&RemoteSource::Url("https://www.example.org/x/y.gcg".into())).as_deref(),
            Some("example.org")
        );
    }
}
