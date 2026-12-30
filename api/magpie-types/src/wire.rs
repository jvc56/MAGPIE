//! The engine protocol's messages, as JSON (the C dispatcher,
//! `src/impl/engine_dispatch.h`). A request carries an `id` and a `type`; its
//! reply carries the same id, and its fields or an `error`. Analyses report
//! through events with the id of the request that started them.
//!
//! Over a pipe (the desktop engine process), each message is one line.

use crate::analysis::{
    AnalysisEvent, AnalysisResult, AnalysisSnapshot, ChallengeVerdict, ChooseReport, ChosenMove,
    EndgameLine, EndgameStatus, Inference, PegPlay, PegStatus, PegWorking, SimPlay,
};
use crate::error::EngineError;
use crate::game::{GameRecord, GameUpdate, PositionSnapshot};
use crate::moves::Move;
use crate::position::BoardLayout;
use serde::{Deserialize, Serialize};
use serde_json::Value;

/// The engine-mode argument the desktop app starts its engine process with
/// (D24). A first line on stdin, [`EngineHandshake`], must follow.
pub const ENGINE_PROCESS_ARGUMENT: &str = "--magpie-engine-process";

/// The first line the app writes to its engine process.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct EngineHandshake {
    pub magpie_engine: u32,
    /// The engine's data paths, joined as the engine reads them.
    pub data_paths: String,
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(tag = "type", rename_all = "camelCase")]
// Each is made, written and dropped, one at a time.
#[allow(clippy::large_enum_variant)]
pub enum Request {
    Hello,
    #[serde(rename_all = "camelCase")]
    Configure {
        wmp: String,
        threads: u32,
        inference: bool,
        census: bool,
        book: bool,
        late_game_wordmap: bool,
        /// `-poolshift`'s value: "exact", or a weight.
        pool_shift: String,
    },
    Lexica,
    /// The board layouts in the data.
    Layouts,
    /// Writes a board layout of the user's: `text` is the layout file's.
    SaveLayout {
        name: String,
        text: String,
    },
    DeleteLayout {
        name: String,
    },
    Distribution {
        lexicon: String,
    },
    /// The on-turn player's chance of winning by the win percentage table
    /// of the lexicon's distribution, ahead by `spread` and by `spread` +
    /// `change`, with those tiles in the bag and on the racks.
    #[serde(rename_all = "camelCase")]
    WinPct {
        lexicon: String,
        spread: i32,
        change: i32,
        bag: u32,
        on_turn_rack: u32,
        off_turn_rack: u32,
    },
    #[serde(rename_all = "camelCase")]
    Game {
        action: String,
        gcg: String,
        lexicon: String,
        event_index: usize,
        rack: String,
        #[serde(rename = "move")]
        mv: String,
        note: String,
        cgp: String,
        seed: u32,
        player: u32,
        challenge_rule: i32,
    },
    #[serde(rename_all = "camelCase")]
    GcgHeader {
        gcg: String,
        fallback_lexicon: String,
    },
    /// A game's GCG from where the command line's `load` takes one: a
    /// cross-tables or woogles.io game id or URL, a GCG's URL, or a file.
    /// Desktop only: the web engine makes no downloads.
    FetchGcg {
        source: String,
    },
    #[serde(rename_all = "camelCase")]
    Generate {
        gcg: String,
        lexicon: String,
        event_index: usize,
        rack: String,
        count: u32,
        /// A typed move, phony or not, to reply about as `typed`, or
        /// `typedError` when it isn't one.
        #[serde(rename = "move", default, skip_serializing_if = "Option::is_none")]
        typed: Option<String>,
    },
    /// The opponent's highest-scoring plays from the tiles the player on
    /// turn can't see.
    #[serde(rename_all = "camelCase")]
    Threats {
        gcg: String,
        lexicon: String,
        event_index: usize,
        rack: String,
        count: u32,
        /// A play of the player on turn's, phony or not, to find the
        /// threats after, replied as `after`.
        #[serde(rename = "move", default, skip_serializing_if = "Option::is_none")]
        after: Option<String>,
    },
    #[serde(rename_all = "camelCase")]
    Analyze {
        kind: String,
        gcg: String,
        lexicon: String,
        event_index: usize,
        rack: String,
        plies: u32,
        num_plays: u32,
        /// An endgame's: how many best lines.
        lines: u32,
        iterations: u64,
        seconds: u64,
        seed: u64,
        /// A sim's: whether to infer first; the engine's setting when absent.
        #[serde(skip_serializing_if = "Option::is_none")]
        inference: Option<bool>,
        /// A sim's: whether `seconds` counts the inference before it.
        #[serde(skip_serializing_if = "std::ops::Not::not")]
        time_limit_includes_inference: bool,
        /// A sim's: whether to keep its plays' heat maps.
        #[serde(skip_serializing_if = "std::ops::Not::not")]
        heat_map: bool,
        /// The move played here, in review.
        #[serde(skip_serializing_if = "Option::is_none")]
        played: Option<String>,
        /// A sim's or pre-endgame solve's: the tiles seen on the opponent's
        /// rack, in place of the ones the record knows from their phonies.
        #[serde(skip_serializing_if = "Option::is_none")]
        opponent_rack: Option<String>,
        /// A sim's own candidates, and moves it never prunes.
        #[serde(skip_serializing_if = "Vec::is_empty")]
        moves: Vec<String>,
        #[serde(skip_serializing_if = "Vec::is_empty")]
        keep: Vec<String>,
        /// A sim's: how some candidates are simmed besides being played.
        #[serde(skip_serializing_if = "Vec::is_empty")]
        adjustments: Vec<crate::SimAdjustment>,
        /// A pre-endgame solve's: keep draw outcomes, and resume.
        #[serde(skip_serializing_if = "Option::is_none")]
        outcomes: Option<bool>,
        #[serde(skip_serializing_if = "std::ops::Not::not")]
        resume: bool,
        /// A pre-endgame solve's: rank the plays by mean spread.
        #[serde(skip_serializing_if = "std::ops::Not::not")]
        spread: bool,
        /// Each player's score, the first player's first, set in place of
        /// the position's: what the analysis says for other scores.
        #[serde(default, skip_serializing_if = "Option::is_none")]
        scores: Option<[i32; 2]>,
        /// A challenge decision's: the play announced, in the engine's
        /// notation.
        #[serde(rename = "move", default, skip_serializing_if = "Option::is_none")]
        announced: Option<String>,
        /// A chosen play's: the chooser's clock, in seconds.
        #[serde(default, skip_serializing_if = "Option::is_none")]
        clock_used: Option<f64>,
        #[serde(default, skip_serializing_if = "Option::is_none")]
        clock_total: Option<f64>,
        #[serde(default, skip_serializing_if = "Option::is_none")]
        clock_increment: Option<u64>,
        /// Without one, its pre-endgame and endgame solves' seconds.
        #[serde(default, skip_serializing_if = "Option::is_none")]
        peg_seconds: Option<u64>,
        #[serde(default, skip_serializing_if = "Option::is_none")]
        endgame_seconds: Option<u64>,
        /// More MAGPIE settings (`EngineOptions`).
        #[serde(skip_serializing_if = "crate::EngineOptions::is_empty")]
        options: crate::EngineOptions,
    },
    /// A sim play's heat maps, by the play's `ucgi`.
    HeatMap {
        #[serde(rename = "move")]
        mv: String,
    },
    /// One move's draw outcomes in the last pre-endgame solve.
    PegOutcomes {
        #[serde(rename = "move")]
        mv: String,
    },
    /// The endgame at `cgp` solved exactly within `seconds`, on an engine
    /// handle of its own: the rest of a pre-endgame line.
    SolveLine {
        lexicon: String,
        cgp: String,
        /// The board's layout, when it isn't the standard one.
        #[serde(skip_serializing_if = "Option::is_none")]
        layout: Option<String>,
        seconds: u32,
    },
    /// The words of `lexicon` that `letters` (`?` a blank) spell, by
    /// `mode` (`anagrams` or `subanagrams`), each with its hooks.
    Words {
        lexicon: String,
        letters: String,
        mode: String,
    },
    /// Downloads data files into the engine's first data folder.
    #[serde(rename_all = "camelCase")]
    Download {
        #[serde(skip_serializing_if = "String::is_empty")]
        base_url: String,
        #[serde(skip_serializing_if = "Vec::is_empty")]
        files: Vec<crate::DataFile>,
        #[serde(skip_serializing_if = "Option::is_none")]
        book: Option<crate::BookDownload>,
    },
    DownloadStatus,
    CancelDownload,
    /// Builds a lexicon's word map into the engine's data folder.
    BuildWordmap {
        lexicon: String,
    },
    WordmapStatus,
    CancelWordmap,
    /// Has the analysis let go of its lexicon's tables, so their files can
    /// be deleted and their space freed.
    ReleaseTables,
    /// Builds a lexicon from a word list (a word a line) at `source`, in
    /// `distribution`'s language, playing with `leaves`' leaves.
    ImportLexicon {
        name: String,
        distribution: String,
        source: String,
        leaves: String,
    },
    /// Fetches the release list at `url` for the update check (D37).
    CheckReleases {
        url: String,
    },
    ReleaseCheckStatus,
    /// Fetches MAGPIE-DATA's data manifest at `url` (the latest release's).
    FetchManifest {
        url: String,
    },
    ManifestStatus,
    /// A share link's token from a CGP or GCG (`encodePosition`,
    /// `encodeGame`), or back (`decodePosition`, `decodeGame`).
    Xs {
        operation: String,
        text: String,
        profile: u32,
    },
    /// Runs a command line as the command line program runs it, on an
    /// engine handle of its own; in the background with `background`.
    Command {
        line: String,
        #[serde(skip_serializing_if = "std::ops::Not::not")]
        background: bool,
    },
    CommandStatus,
    CommandStop,
    /// Runs birdtest's tasks in the background, with the contribute settings
    /// file at `settings`.
    ContributeStart {
        settings: String,
    },
    /// How that run stands. `seen` is the id of the work followed last (0
    /// for none yet), once the next to start is to be followed in its place.
    ContributeStatus {
        #[serde(skip_serializing_if = "Option::is_none")]
        seen: Option<u64>,
    },
    ContributeStop,
    Stop,
    Pause {
        paused: bool,
    },
}

impl Request {
    /// The request as one line of JSON with its id.
    pub fn to_line(&self, id: u64) -> String {
        let mut value = serde_json::to_value(self).expect("requests serialize");
        if let Value::Object(fields) = &mut value {
            fields.insert("id".into(), Value::from(id));
        }
        value.to_string()
    }
}

/// A message from the engine: a reply to request `id`, or an event.
#[derive(Clone, Debug, PartialEq)]
pub enum Incoming {
    Reply { id: u64, body: Value },
    Event { id: u64, event: Box<WireEvent> },
}

impl Incoming {
    pub fn parse(line: &str) -> Result<Incoming, EngineError> {
        let body: Value =
            serde_json::from_str(line).map_err(|error| EngineError::Protocol(error.to_string()))?;
        let id = body.get("id").and_then(Value::as_u64).unwrap_or(0);
        if body.get("event").is_some() {
            let event: WireEvent = serde_json::from_value(body)
                .map_err(|error| EngineError::Protocol(error.to_string()))?;
            return Ok(Incoming::Event {
                id,
                event: Box::new(event),
            });
        }
        Ok(Incoming::Reply { id, body })
    }
}

/// The body of a reply, or its error.
pub fn reply_result(body: Value) -> Result<Value, EngineError> {
    match body.get("error") {
        Some(error) => Err(EngineError::Engine(
            error.as_str().unwrap_or("The engine failed.").to_string(),
        )),
        None => Ok(body),
    }
}

/// A typed field of a reply.
pub fn reply_field<T: for<'de> Deserialize<'de>>(
    body: &Value,
    field: &str,
) -> Result<T, EngineError> {
    let value = body
        .get(field)
        .ok_or_else(|| EngineError::Protocol(format!("the reply has no {field}")))?;
    serde_json::from_value(value.clone()).map_err(|error| EngineError::Protocol(error.to_string()))
}

#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct WireEvent {
    pub event: String,
    #[serde(default)]
    pub kind: String,
    #[serde(default)]
    pub iterations: u64,
    #[serde(default)]
    pub seconds: f64,
    /// A sim's or a pre-endgame solve's plays, read by `kind`.
    #[serde(default)]
    pub plays: Vec<Value>,
    #[serde(default)]
    pub depth: i32,
    #[serde(default)]
    pub stage: i32,
    #[serde(default)]
    pub completed: u32,
    #[serde(default)]
    pub total: u32,
    #[serde(default)]
    pub done: bool,
    #[serde(default)]
    pub inference: Option<Inference>,
    #[serde(default)]
    pub inference_seconds: Option<f64>,
    #[serde(default)]
    pub from_book: bool,
    #[serde(default)]
    pub status: String,
    #[serde(default)]
    pub elapsed: f64,
    #[serde(default)]
    pub working: Option<PegWorking>,
    #[serde(default)]
    pub lines: Vec<EndgameLine>,
    #[serde(default)]
    pub played: Option<EndgameLine>,
    /// A play chooser's play, and the seconds it budgeted.
    #[serde(default)]
    pub chosen: Option<Move>,
    #[serde(default)]
    pub budget: f64,
    #[serde(default)]
    pub report: ChooseReport,
    /// A challenge decision's verdict.
    #[serde(default)]
    pub phony: Option<bool>,
    #[serde(default)]
    pub challenge: Option<bool>,
    #[serde(default)]
    pub stopped: bool,
    #[serde(default)]
    pub valid: bool,
    #[serde(default)]
    pub error: Option<String>,
}

impl WireEvent {
    pub fn into_analysis_event(self) -> AnalysisEvent {
        fn read_plays<T: for<'de> Deserialize<'de>>(plays: Vec<Value>) -> Result<Vec<T>, String> {
            plays
                .into_iter()
                .map(serde_json::from_value)
                .collect::<Result<_, _>>()
                .map_err(|error| error.to_string())
        }
        let endgame = (self.kind == "endgame").then_some(EndgameStatus {
            depth: self.depth,
            status: self.status,
            elapsed: self.elapsed,
            lines: self.lines,
            played: self.played,
        });
        let (plays, peg) = if self.kind == "peg" {
            match read_plays::<PegPlay>(self.plays) {
                Ok(plays) => (
                    Vec::new(),
                    Some(PegStatus {
                        stage: self.stage,
                        depth: self.depth,
                        completed: self.completed,
                        total: self.total,
                        done: self.done,
                        plays,
                        working: self.working,
                    }),
                ),
                Err(error) => return AnalysisEvent::Failed(error),
            }
        } else {
            match read_plays::<SimPlay>(self.plays) {
                Ok(plays) => (plays, None),
                Err(error) => return AnalysisEvent::Failed(error),
            }
        };
        let snapshot = AnalysisSnapshot {
            iterations: self.iterations,
            seconds: self.seconds,
            plays,
            endgame,
            peg,
            inference: self.inference,
            inference_seconds: self.inference_seconds,
            from_book: self.from_book,
            chosen: self.chosen.map(|mv| ChosenMove {
                mv,
                budget: self.budget,
                report: self.report,
            }),
            verdict: self.phony.map(|phony| ChallengeVerdict {
                phony,
                challenge: self.challenge.unwrap_or(false),
            }),
        };
        match self.event.as_str() {
            "snapshot" => AnalysisEvent::Snapshot(snapshot),
            "paused" => AnalysisEvent::Paused,
            "resumed" => AnalysisEvent::Resumed,
            "finished" => {
                if let Some(error) = self.error {
                    return AnalysisEvent::Failed(error);
                }
                // Results the engine marks invalid (a stop during inference)
                // are never shown as sim results (§5.3).
                let result =
                    (self.valid && !snapshot.is_empty()).then_some(AnalysisResult { snapshot });
                if self.stopped {
                    AnalysisEvent::Stopped(result)
                } else {
                    match result {
                        Some(result) => AnalysisEvent::Finished(result),
                        None => AnalysisEvent::Failed("The analysis found no moves.".into()),
                    }
                }
            }
            other => AnalysisEvent::Failed(format!("unknown event {other}")),
        }
    }
}

/// The game context's answer to a game action, which carries its own error.
#[derive(Clone, Debug, Deserialize)]
struct WireGameResult {
    #[serde(default)]
    error: Option<String>,
    #[serde(default)]
    warning: String,
    #[serde(default)]
    score: i32,
    #[serde(default)]
    gcg: String,
    #[serde(default)]
    players: Vec<String>,
    #[serde(default)]
    ended: bool,
    #[serde(default, rename = "playedOut")]
    played_out: bool,
    #[serde(default)]
    positions: Vec<PositionSnapshot>,
    #[serde(default)]
    layout: Option<BoardLayout>,
}

/// Reads a game reply's `result` into the updated record.
pub fn game_update(body: &Value, lexicon: &str) -> Result<GameUpdate, EngineError> {
    let result: WireGameResult = reply_field(body, "result")?;
    if let Some(error) = result.error {
        return Err(EngineError::Engine(error));
    }
    let mut players = result.players.into_iter();
    let record = GameRecord {
        lexicon: lexicon.to_string(),
        gcg: result.gcg,
        players: [
            players.next().unwrap_or_default(),
            players.next().unwrap_or_default(),
        ],
        ended: result.ended,
        played_out: result.played_out,
        positions: result.positions,
        layout: result.layout,
    };
    Ok(GameUpdate {
        record,
        warning: result.warning,
        score: result.score,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn requests_carry_type_and_id() {
        let line = Request::Distribution {
            lexicon: "CSW24".into(),
        }
        .to_line(7);
        let value: Value = serde_json::from_str(&line).unwrap();
        assert_eq!(value["type"], "distribution");
        assert_eq!(value["id"], 7);
        assert_eq!(value["lexicon"], "CSW24");
        let line = Request::GcgHeader {
            gcg: String::new(),
            fallback_lexicon: "NWL23".into(),
        }
        .to_line(1);
        assert!(line.contains("\"type\":\"gcgHeader\""));
        assert!(line.contains("\"fallbackLexicon\":\"NWL23\""));
    }

    #[test]
    fn parses_events() {
        let line = r#"{"event":"finished","id":3,"kind":"sim","iterations":10,"seconds":0.5,"plays":[{"move":"8D QI","ucgi":"8d QI","type":"place","score":22,"equity":30.5,"leave":"E","row":7,"col":3,"dir":"h","tiles":["Q","I"],"winPct":51.0,"winPctError":1.0,"simEquity":20.0,"simEquityError":2.0,"rollouts":10}],"stopped":true,"valid":true}"#;
        let Incoming::Event { id, event } = Incoming::parse(line).unwrap() else {
            panic!("not an event");
        };
        assert_eq!(id, 3);
        match event.into_analysis_event() {
            AnalysisEvent::Stopped(Some(result)) => {
                assert_eq!(
                    result.snapshot.plays[0].mv.placed_tiles(),
                    vec![(7, 3, "Q"), (7, 4, "I")]
                );
            }
            other => panic!("{other:?}"),
        }
        let invalid =
            r#"{"event":"finished","id":3,"kind":"sim","plays":[],"stopped":true,"valid":false}"#;
        let Incoming::Event { event, .. } = Incoming::parse(invalid).unwrap() else {
            panic!("not an event");
        };
        assert_eq!(event.into_analysis_event(), AnalysisEvent::Stopped(None));
    }
}
