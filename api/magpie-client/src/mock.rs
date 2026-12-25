//! A canned engine for UI work (§7.3): it answers every request in-process
//! with fixed data, and streams made-up sim snapshots.

use crate::connection::{Connection, Transport};
use serde_json::{json, Value};
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::Arc;

const MOCK_GCG: &str = "#character-encoding UTF-8\n#lexicon CSW24\n#player1 alice Alice\n#player2 bob Bob\n>alice: AEINRST 8D RETAINS +66 66\n>bob: DEIOSTU 9C OUTSIDE +66 66\n";

fn empty_row() -> String {
    "15".into()
}

fn mock_positions() -> Value {
    let mut rows: Vec<String> = (0..15).map(|_| empty_row()).collect();
    let owners_empty = vec![vec![-1i8; 15]; 15];
    let start = json!({"cgp": format!("{} AEINRST/ 0/0 0", rows.join("/")), "onTurn": 0, "owners": owners_empty, "note": ""});
    rows[7] = "3RETAINS5".into();
    let mut owners_one = owners_empty.clone();
    for col in 3..10 {
        owners_one[7][col] = 0;
    }
    let first = json!({"cgp": format!("{} DEIOSTU/ 0/66 0", rows.join("/")), "onTurn": 1, "owners": owners_one, "note": "A good start."});
    rows[8] = "2OUTSIDE6".into();
    let mut owners_two = owners_one.clone();
    for col in 2..9 {
        owners_two[8][col] = 1;
    }
    let second = json!({"cgp": format!("{} EGLNORT/ 66/66 0", rows.join("/")), "onTurn": 0, "owners": owners_two, "note": ""});
    json!([start, first, second])
}

/// A game with a phony taken back, for the Infer tab's phony cases: Bob
/// plays GOATI (event 1), which stands until it is taken back (event 2), so
/// he holds A G I O T; TAXI (event 4) plays three of them, Alice passes
/// (event 5), and GO (event 6) plays the last two. Opened from a link or a
/// file whose text names GOATI.
const PHONY_GCG: &str = "#character-encoding UTF-8\n#lexicon NWL23\n#player1 alice Alice\n#player2 bob Bob\n>alice: AELNRST 8H ANT +6 6\n>bob: AGIOTXY 9D GOATI +9 9\n>bob: AGIOTXY -- -9 0\n>alice: EELRSUW I6 RU.E +6 12\n>bob: AGIOTXY K5 TAXI +26 26\n>alice: DEILSWZ - +0 12\n>bob: DEGNOOY L4 GO +8 34\n";

/// Two games the real engine (with -ibelief) inferred at a few turns,
/// replayed: an NWL23 game between MAGPIE and Zeroberry whose FUTE (event
/// 7) is taken back (event 8), whose U stays on Zeroberry's rack through
/// TITFE (event 10) until UNWIELD (event 12); and a CSW21 game, which has
/// no belief network. `mock_replay.json` holds each game as the engine
/// imported it and its inferences, by `<event index>:<ibelief>`, from the
/// engine's JSON harness.
const REPLAY: &str = include_str!("mock_replay.json");

/// The replayed game a request's GCG is, by a line of it.
fn replayed_game(gcg: &str) -> Option<Value> {
    let key = if gcg.contains("zeroberry: DEFITTU 14A FUTE") {
        "nwl"
    } else if gcg.contains("Tim: AEITW 8D WAITE") && gcg.contains("RELATCH") {
        "csw"
    } else {
        return None;
    };
    serde_json::from_str::<Value>(REPLAY)
        .ok()
        .map(|mut games| games[key].take())
}

/// A replayed game's inference at `event_index`: `Some(None)` when the
/// engine made none there, and `None` for a turn not replayed or another
/// game.
fn replayed_inference(gcg: &str, event_index: usize, belief: bool) -> Option<Option<Value>> {
    let mut game = replayed_game(gcg)?;
    let inference = game["inferences"]
        .as_object_mut()?
        .remove(&format!("{event_index}:{belief}"))?;
    Some((!inference.is_null()).then_some(inference))
}

/// Whether a request's game is the phony game.
fn is_phony_game(gcg: &str) -> bool {
    gcg.contains("GOATI")
}

/// A board as the mock builds it: each square's letter and who put it there.
struct MockBoard {
    squares: Vec<Vec<Option<(char, i8)>>>,
}

impl MockBoard {
    fn new() -> MockBoard {
        MockBoard {
            squares: vec![vec![None; 15]; 15],
        }
    }

    /// Places `letters` from (`row`, `col`), counted from 0, across or
    /// down; a `.` is a square already played through.
    fn place(&mut self, row: usize, col: usize, down: bool, letters: &str, player: i8) {
        for (offset, letter) in letters.chars().enumerate() {
            let (r, c) = if down {
                (row + offset, col)
            } else {
                (row, col + offset)
            };
            if letter != '.' {
                self.squares[r][c] = Some((letter, player));
            }
        }
    }

    fn take_off(&mut self, row: usize, col: usize, down: bool, length: usize) {
        for offset in 0..length {
            let (r, c) = if down {
                (row + offset, col)
            } else {
                (row, col + offset)
            };
            self.squares[r][c] = None;
        }
    }

    fn cgp_rows(&self) -> String {
        self.squares
            .iter()
            .map(|row| {
                let mut text = String::new();
                let mut empty = 0;
                for square in row {
                    match square {
                        Some((letter, _)) => {
                            if empty > 0 {
                                text.push_str(&empty.to_string());
                                empty = 0;
                            }
                            text.push(*letter);
                        }
                        None => empty += 1,
                    }
                }
                if empty > 0 {
                    text.push_str(&empty.to_string());
                }
                text
            })
            .collect::<Vec<_>>()
            .join("/")
    }

    fn owners(&self) -> Vec<Vec<i8>> {
        self.squares
            .iter()
            .map(|row| {
                row.iter()
                    .map(|square| square.map_or(-1, |(_, owner)| owner))
                    .collect()
            })
            .collect()
    }

    /// The position: the rack and score of the player on turn first, as
    /// the engine's snapshots have them.
    #[allow(clippy::too_many_arguments)]
    fn snapshot(
        &self,
        on_turn: usize,
        rack: &str,
        scores: [i32; 2],
        zero_turns: u32,
        known: [&str; 2],
        phonies: &str,
    ) -> Value {
        let (mine, theirs) = (scores[on_turn], scores[1 - on_turn]);
        json!({"cgp": format!("{} {rack}/ {mine}/{theirs} {zero_turns}", self.cgp_rows()),
               "onTurn": on_turn, "owners": self.owners(), "note": "",
               "known": known, "phonies": phonies})
    }
}

fn phony_positions() -> Value {
    let mut board = MockBoard::new();
    let mut positions = vec![board.snapshot(0, "AELNRST", [0, 0], 0, ["", ""], "")];
    board.place(7, 7, false, "ANT", 0);
    positions.push(board.snapshot(1, "AGIOTXY", [6, 0], 0, ["", ""], ""));
    board.place(8, 3, false, "GOATI", 1);
    positions.push(board.snapshot(0, "EELRSUW", [6, 9], 0, ["", ""], "GOATI"));
    board.take_off(8, 3, false, 5);
    positions.push(board.snapshot(0, "EELRSUW", [6, 0], 1, ["", "AGIOT"], ""));
    board.place(5, 8, true, "RU.E", 0);
    positions.push(board.snapshot(1, "AGIOTXY", [12, 0], 0, ["", "AGIOT"], ""));
    board.place(4, 10, true, "TAXI", 1);
    positions.push(board.snapshot(0, "DEILSWZ", [12, 26], 0, ["", "GO"], ""));
    positions.push(board.snapshot(1, "DEGNOOY", [12, 26], 1, ["", "GO"], ""));
    board.place(3, 11, true, "GO", 1);
    positions.push(board.snapshot(0, "DEILSWZ", [12, 34], 0, ["", ""], ""));
    Value::Array(positions)
}

/// What the mock infers at `event_index` of a game, with the belief
/// network on or off, in the shapes the engine sends: the phony game's
/// cases (unchallenged, right after it is taken back, some of its tiles
/// still held, played out), and a plain play otherwise. A replayed game's
/// are the engine's own ([`replayed_inference`]).
fn mock_inference(gcg: &str, lexicon: &str, event_index: usize, belief: bool) -> Option<Value> {
    if let Some(replayed) = replayed_inference(gcg, event_index, belief) {
        return replayed;
    }
    // The belief network has weights for NWL23 alone.
    let fallback =
        (belief && lexicon != "NWL23").then(|| format!("there is no belief network for {lexicon}"));
    let belief = belief && fallback.is_none();
    let source = if belief { "belief" } else { "magpie" };
    let leaves: &[(&str, f64, f64)];
    let (played, score, known) = if !is_phony_game(gcg) {
        leaves = &[("EGR", 14.0, 4.1), ("ERT", 11.0, 6.0), ("EGT", 8.0, 2.2)];
        ("DEIOSTU", 66, "")
    } else {
        match event_index {
            // GOATI on the board, unchallenged.
            2 if belief => {
                leaves = &[("XY", 21.0, -3.0), ("EX", 9.0, 9.4), ("SX", 6.0, 14.0)];
                ("AGIOT", 9, "")
            }
            2 => {
                leaves = &[("ER", 12.0, 7.2), ("EE", 6.0, 1.0), ("RS", 5.0, 13.0)];
                ("AGIOT", 9, "")
            }
            // Right after it is taken back, as the engine has it: the
            // network has no guess there, and MAGPIE's own says so, its
            // racks the five tiles shown and a random draw of the rest.
            3 if belief => {
                let mut inference = mock_inference_value(
                    "",
                    0,
                    "AGIOT",
                    &[
                        ("AEGIOTU", 0.9, 0.0),
                        ("AEGIIOT", 0.7, 0.0),
                        ("ADGIOTU", 0.7, 0.0),
                        ("AEEGIOT", 0.6, 0.0),
                    ],
                    "magpie",
                );
                inference["fallback"] = json!(
                    "the move is a phony taken off: its tiles are known and the rest of the rack a random draw"
                );
                return Some(inference);
            }
            // With it off, MAGPIE's own infers from the phony's placement,
            // as if it had stood.
            3 => {
                leaves = &[("EX", 11.0, 9.4), ("XY", 8.0, -3.0), ("SX", 6.0, 14.0)];
                ("AGIOT", 9, "")
            }
            // After TAXI: G and O still held.
            5 if belief => {
                leaves = &[
                    ("GOY", 31.0, -6.5),
                    ("EGO", 7.5, -1.2),
                    ("GOV", 4.0, -14.0),
                    ("GOW", 3.8, -9.0),
                ];
                ("AITX", 26, "GO")
            }
            5 => {
                leaves = &[("GOY", 18.0, -6.5), ("EGO", 12.0, -1.2), ("GOS", 9.0, 6.0)];
                ("AITX", 26, "GO")
            }
            // Alice's pass.
            6 => {
                return Some(mock_inference_value(
                    "",
                    0,
                    "",
                    &[("DEILSWZ", 2.0, 0.0), ("DEILSWW", 1.0, 0.0)],
                    "magpie",
                ));
            }
            4 => {
                leaves = &[("ELSW", 9.0, 6.2), ("ELSS", 6.0, 13.5), ("EELS", 5.0, 9.0)];
                ("EUR", 6, "")
            }
            7 => {
                leaves = &[("DEENY", 11.0, 4.0), ("DENOY", 7.0, 2.5)];
                ("GO", 8, "")
            }
            _ => {
                leaves = &[("ELRS", 13.0, 11.5), ("ELRT", 6.0, 6.1), ("EELR", 4.0, 3.2)];
                ("ANT", 6, "")
            }
        }
    };
    let mut inference = mock_inference_value(played, score, known, leaves, source);
    if let Some(fallback) = fallback {
        inference["fallback"] = json!(fallback);
    }
    Some(inference)
}

/// An inference's JSON from its likeliest leaves (or whole racks, with
/// tiles known), each with its chance and value: each letter's chance of
/// being among them, against a random draw's of as many tiles.
fn mock_inference_value(
    played: &str,
    score: i32,
    known: &str,
    leaves: &[(&str, f64, f64)],
    source: &str,
) -> Value {
    let total: f64 = leaves.iter().map(|(_, pct, _)| pct).sum::<f64>().max(1.0);
    let size = leaves.first().map_or(0, |(leave, _, _)| leave.len());
    let unseen = 86.0;
    let letters: Vec<Value> = english_letters()
        .as_array()
        .into_iter()
        .flatten()
        .filter_map(|letter| {
            let name = letter["letter"].as_str()?.to_string();
            let count = letter["count"].as_f64()?;
            let held = known.contains(name.as_str());
            let share: f64 = leaves
                .iter()
                .filter(|(leave, _, _)| leave.contains(name.as_str()))
                .map(|(_, pct, _)| pct)
                .sum();
            // A random draw of `size` from the unseen tiles misses it with
            // (1 - count/unseen)^size, near enough.
            let random = 100.0 * (1.0 - (1.0 - count / unseen).powi(size as i32));
            let pct = if held {
                100.0
            } else {
                (100.0 * share / total).min(99.0) * 0.7 + random * 0.3
            };
            Some(
                json!({"letter": name, "pct": pct, "randomPct": if held { 100.0 } else { random }}),
            )
        })
        .collect();
    let leaves_json: Vec<Value> = leaves
        .iter()
        .map(|(leave, pct, equity)| {
            json!({"leave": leave, "pct": pct, "draws": (pct * 40.0) as u64, "equity": equity})
        })
        .collect();
    let mean_value = leaves
        .iter()
        .map(|(_, pct, value)| pct * value)
        .sum::<f64>()
        / total;
    let whole_rack = played.is_empty();
    json!({
        "played": played,
        "exchanged": 0,
        "score": score,
        "racks": if source == "belief" { 65536 } else { 2480 },
        "leaves": leaves_json,
        "letters": letters,
        "source": source,
        "known": known,
        "summary": {
            "temperature": if source == "belief" { 0.0 } else { 1.5 },
            "margin": 0.0,
            "telegraphedBits": if source == "belief" { None } else { Some(3.4) },
            "kept": {
                "count": size,
                "letters": [],
                "leaveValue": if whole_rack { None } else { Some(mean_value) },
                "leaveValueRandom": if whole_rack { None } else { Some(2.1) },
                "faceValue": 1.6 * size as f64,
                "faceValueRandom": 1.9 * size as f64,
                "vowels": 0.35 * size as f64,
                "vowelsRandom": 0.41 * size as f64
            },
            "bag": {"tiles": 79, "tileValue": 0.4, "faceValue": 1.9, "vowelPct": 41.0},
            "fullBag": {"tiles": 100, "tileValue": 0.0, "faceValue": 1.87, "vowelPct": 42.0}
        }
    })
}

fn mock_move(
    text: &str,
    row: u8,
    col: u8,
    dir: &str,
    tiles: &[&str],
    score: i32,
    equity: f64,
    leave: &str,
) -> Value {
    json!({"move": text, "ucgi": text.to_lowercase(), "type": "place", "score": score, "equity": equity, "leave": leave, "row": row, "col": col, "dir": dir, "tiles": tiles})
}

fn mock_moves() -> Vec<Value> {
    vec![
        mock_move(
            "10B LONGER",
            9,
            1,
            "h",
            &["L", "O", "N", "G", "E", "R"],
            26,
            30.1,
            "T",
        ),
        mock_move(
            "J6 TOR(N)",
            5,
            9,
            "v",
            &["T", "O", "R", ""],
            14,
            22.8,
            "EGLN",
        ),
        mock_move(
            "10A GOLTER",
            9,
            0,
            "h",
            &["G", "O", "L", "T", "E", "R"],
            24,
            21.4,
            "N",
        ),
        json!({"move": "exch GLN", "ucgi": "ex.GLN", "type": "exchange", "score": 0, "equity": 12.0, "leave": "EORT", "tiles": ["G", "L", "N"]}),
    ]
}

fn reply(id: u64, mut body: Value) -> String {
    body["id"] = json!(id);
    body.to_string()
}

pub(crate) struct MockTransport {
    connection: Connection,
    /// Bumped by every analyze and stop, so a running mock sim knows it has
    /// been superseded.
    generation: Arc<AtomicU64>,
}

impl MockTransport {
    pub(crate) fn new(connection: Connection) -> MockTransport {
        MockTransport {
            connection,
            generation: Arc::new(AtomicU64::new(0)),
        }
    }

    fn sim_event(
        id: u64,
        event: &str,
        iterations: u64,
        stopped: bool,
        inference: Option<&Value>,
    ) -> String {
        let plays: Vec<Value> = mock_moves()
            .into_iter()
            .enumerate()
            .map(|(rank, mut play)| {
                let spread = iterations as f64 / 1000.0;
                play["winPct"] = json!(62.0 - rank as f64 * 4.5 + spread.min(1.0));
                play["winPctError"] = json!(3.0 / (1.0 + iterations as f64 / 200.0));
                play["simEquity"] = json!(18.0 - rank as f64 * 3.0);
                play["simEquityError"] = json!(1.5);
                play["utility"] = json!(60.0 - rank as f64 * 4.0);
                play["utilityError"] = json!(2.0 / (1.0 + iterations as f64 / 200.0));
                play["rollouts"] = json!(iterations / 4);
                play["plies"] = json!([
                    {"score": 34.0 - rank as f64, "bingo": 12.0},
                    {"score": 30.0 + rank as f64, "bingo": 9.0 + rank as f64}
                ]);
                play
            })
            .collect();
        let mut body = json!({"event": event, "id": id, "kind": "sim", "iterations": iterations, "seconds": iterations as f64 / 400.0, "plays": plays, "stopped": stopped, "valid": true});
        if let Some(inference) = inference {
            body["inference"] = inference.clone();
            body["inferenceSeconds"] = json!(0.3);
        }
        body.to_string()
    }

    /// An inference's one event: its result, or none where it skips.
    fn infer_event(id: u64, inference: Option<&Value>) -> String {
        let mut body = json!({"event": "finished", "id": id, "kind": "infer", "seconds": 0.3, "stopped": false, "valid": true});
        if let Some(inference) = inference {
            body["inference"] = inference.clone();
        }
        body.to_string()
    }

    fn start_infer(&self, id: u64, inference: Option<Value>) {
        self.generation.fetch_add(1, Ordering::SeqCst);
        #[cfg(not(target_arch = "wasm32"))]
        {
            let connection = self.connection.clone();
            std::thread::spawn(move || {
                std::thread::sleep(std::time::Duration::from_millis(300));
                connection.handle_line(&Self::infer_event(id, inference.as_ref()));
            });
        }
        #[cfg(target_arch = "wasm32")]
        self.connection
            .handle_line(&Self::infer_event(id, inference.as_ref()));
    }

    fn start_sim(&self, id: u64, iterations: u64, inference: Option<Value>) {
        let generation = self.generation.fetch_add(1, Ordering::SeqCst) + 1;
        let target = if iterations == 0 {
            2000
        } else {
            iterations.min(4000)
        };
        #[cfg(not(target_arch = "wasm32"))]
        {
            let connection = self.connection.clone();
            let current = Arc::clone(&self.generation);
            std::thread::spawn(move || {
                let mut done = 0;
                while done < target {
                    std::thread::sleep(std::time::Duration::from_millis(200));
                    if current.load(Ordering::SeqCst) != generation {
                        connection.handle_line(&Self::sim_event(
                            id,
                            "finished",
                            done,
                            true,
                            inference.as_ref(),
                        ));
                        return;
                    }
                    done = (done + 100).min(target);
                    connection.handle_line(&Self::sim_event(
                        id,
                        "snapshot",
                        done,
                        false,
                        inference.as_ref(),
                    ));
                }
                connection.handle_line(&Self::sim_event(
                    id,
                    "finished",
                    done,
                    false,
                    inference.as_ref(),
                ));
            });
        }
        #[cfg(target_arch = "wasm32")]
        {
            let _ = generation;
            self.connection.handle_line(&Self::sim_event(
                id,
                "finished",
                target,
                false,
                inference.as_ref(),
            ));
        }
    }

    fn answer(&self, request: &Value) -> Option<String> {
        let id = request["id"].as_u64().unwrap_or(0);
        let body = match request["type"].as_str().unwrap_or("") {
            "hello" => json!({"protocol": magpie_types::PROTOCOL_VERSION, "version": "mock"}),
            "configure" | "pause" => json!({}),
            "layouts" => json!({"layouts": []}),
            "saveLayout" | "deleteLayout" => json!({}),
            "pegOutcomes" => json!({"outcomes": null}),
            // A logistic curve in the spread, a point worth more as the bag
            // empties.
            "winPct" => {
                let bag = request["bag"].as_f64().unwrap_or(0.0);
                let scale = 20.0 + bag;
                let win = |spread: f64| 100.0 / (1.0 + (-spread / scale).exp());
                let spread = request["spread"].as_f64().unwrap_or(0.0);
                let change = request["change"].as_f64().unwrap_or(0.0);
                json!({"winPct": win(spread), "changedWinPct": win(spread + change)})
            }
            "heatMap" => json!({"heatMap": null}),
            "download" => json!({"started": true}),
            "downloadStatus" => {
                json!({"filesDone": 0, "files": 0, "bytesDone": 0, "bytes": 0, "finished": true})
            }
            "cancelDownload" | "cancelWordmap" | "releaseTables" | "commandStop"
            | "contributeStart" | "contributeStop" => json!({}),
            "contributeStatus" => json!({"running": false, "completed": 0}),
            "command" if request["background"].as_bool() == Some(true) => json!({"started": true}),
            "command" => json!({"output": ""}),
            "commandStatus" => json!({"running": false, "status": "", "output": ""}),
            "buildWordmap" | "checkReleases" => json!({"started": true}),
            "releaseCheckStatus" => json!({"finished": true, "releases": []}),
            "fetchManifest" => json!({"started": true}),
            "manifestStatus" => {
                json!({"finished": true, "fetchError": "The mock engine fetches nothing."})
            }
            "wordmapStatus" => {
                json!({"lexicon": "CSW24", "stage": 4, "completed": 1, "total": 1, "finished": true})
            }
            "xs" => json!({"error": "The mock engine makes no share links."}),
            "lexica" => json!({"lexica": [
                {"name": "CSW24", "distribution": "english", "hasWordmap": true, "wordmapSupported": true},
                {"name": "NWL23", "distribution": "english", "hasWordmap": false, "wordmapSupported": true},
                {"name": "CSW21", "distribution": "english", "hasWordmap": false, "wordmapSupported": true},
            ]}),
            "distribution" => json!({"name": "english", "letters": english_letters()}),
            // A link or file naming "phony" opens the phony game.
            "fetchGcg" if request["source"].as_str().unwrap_or("").contains("phony") => {
                json!({"gcg": PHONY_GCG})
            }
            "fetchGcg" => json!({"gcg": MOCK_GCG}),
            "gcgHeader" => {
                let gcg = request["gcg"].as_str().unwrap_or("");
                match replayed_game(gcg) {
                    Some(game) => {
                        let names = game["players"].as_array().cloned().unwrap_or_default();
                        let players: Vec<Value> = names
                            .iter()
                            .map(|name| {
                                let name = name.as_str().unwrap_or("");
                                json!({"nickname": name.split(' ').next().unwrap_or(name).to_lowercase(), "name": name})
                            })
                            .collect();
                        json!({"lexicon": game["lexicon"], "lexiconFromHeader": true, "players": players})
                    }
                    None => {
                        let lexicon = if is_phony_game(gcg) { "NWL23" } else { "CSW24" };
                        json!({"lexicon": lexicon, "lexiconFromHeader": true, "players": [
                        {"nickname": "alice", "name": "Alice"}, {"nickname": "bob", "name": "Bob"}]})
                    }
                }
            }
            "game" if replayed_game(request["gcg"].as_str().unwrap_or("")).is_some() => {
                let game = replayed_game(request["gcg"].as_str().unwrap_or("")).unwrap_or_default();
                let index = game["positions"]
                    .as_array()
                    .map_or(0, |positions| positions.len() - 1);
                json!({"result": {"index": index, "warning": "", "score": 0, "gcg": game["gcg"],
                "players": game["players"], "ended": false, "positions": game["positions"]}})
            }
            "game" if is_phony_game(request["gcg"].as_str().unwrap_or("")) => {
                json!({"result": {"index": 7, "warning": "", "score": 0, "gcg": PHONY_GCG,
                "players": ["Alice", "Bob"], "ended": false, "positions": phony_positions()}})
            }
            "game" => json!({"result": {"index": 2, "warning": "", "score": 0, "gcg": MOCK_GCG,
                "players": ["Alice", "Bob"], "ended": false, "positions": mock_positions()}}),
            "generate" => match request["move"].as_str() {
                // The typed move is taken to be the best one, and no phony.
                Some(_) => {
                    let mut typed = mock_moves()[0].clone();
                    typed["phonies"] = json!([]);
                    json!({"rack": "EGLNORT", "moves": mock_moves(), "typed": typed})
                }
                None => json!({"rack": "EGLNORT", "moves": mock_moves()}),
            },
            "threats" => json!({"moves": mock_moves()}),
            "analyze" => {
                let inference = mock_inference(
                    request["gcg"].as_str().unwrap_or(""),
                    request["lexicon"].as_str().unwrap_or(""),
                    request["eventIndex"].as_u64().unwrap_or(0) as usize,
                    request["options"]["ibelief"].as_str() == Some("true"),
                );
                match request["kind"].as_str() {
                    Some("infer") => self.start_infer(id, inference),
                    _ => {
                        // A sim infers first when asked to.
                        let inference =
                            inference.filter(|_| request["inference"].as_bool() == Some(true));
                        self.start_sim(id, request["iterations"].as_u64().unwrap_or(0), inference)
                    }
                }
                json!({"started": true})
            }
            "stop" => {
                self.generation.fetch_add(1, Ordering::SeqCst);
                json!({"stopping": true})
            }
            other => json!({"error": format!("the mock engine doesn't know {other}")}),
        };
        Some(reply(id, body))
    }
}

fn english_letters() -> Value {
    const LETTERS: [(&str, u32, i32); 27] = [
        ("?", 2, 0),
        ("A", 9, 1),
        ("B", 2, 3),
        ("C", 2, 3),
        ("D", 4, 2),
        ("E", 12, 1),
        ("F", 2, 4),
        ("G", 3, 2),
        ("H", 2, 4),
        ("I", 9, 1),
        ("J", 1, 8),
        ("K", 1, 5),
        ("L", 4, 1),
        ("M", 2, 3),
        ("N", 6, 1),
        ("O", 8, 1),
        ("P", 2, 3),
        ("Q", 1, 10),
        ("R", 6, 1),
        ("S", 4, 1),
        ("T", 6, 1),
        ("U", 4, 1),
        ("V", 2, 4),
        ("W", 2, 4),
        ("X", 1, 8),
        ("Y", 2, 4),
        ("Z", 1, 10),
    ];
    LETTERS
        .iter()
        .map(|(letter, count, score)| {
            json!({"letter": letter,
                   "blank": if *letter == "?" { String::new() } else { letter.to_lowercase() },
                   "count": count, "score": score,
                   "vowel": matches!(*letter, "A" | "E" | "I" | "O" | "U")})
        })
        .collect()
}

impl Transport for MockTransport {
    fn send_line(&self, line: String) -> bool {
        let Ok(request) = serde_json::from_str::<Value>(&line) else {
            return false;
        };
        if let Some(answer) = self.answer(&request) {
            self.connection.handle_line(&answer);
        }
        true
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use magpie_types::{GameRecord, Inference, InferenceSource};

    fn phony_record() -> GameRecord {
        serde_json::from_value(json!({"lexicon": "NWL23", "gcg": PHONY_GCG,
            "players": ["Alice", "Bob"], "ended": false, "positions": phony_positions()}))
        .unwrap()
    }

    fn inferred(event_index: usize, belief: bool) -> Option<Inference> {
        mock_inference(PHONY_GCG, "NWL23", event_index, belief)
            .map(|value| serde_json::from_value(value).unwrap())
    }

    #[test]
    fn the_phony_game_reads_and_knows_the_tiles_its_phony_showed() {
        let record = phony_record();
        assert_eq!(record.event_count(), 7);
        for at in 0..=record.event_count() {
            record.position(at).unwrap();
        }
        assert!(record.formed_phony(1));
        assert_eq!(record.phony_tiles_held(2, 1), None);
        assert_eq!(
            record.phony_tiles_held(3, 1).unwrap().tiles,
            ["A", "G", "I", "O", "T"]
        );
        assert_eq!(record.phony_tiles_held(5, 1).unwrap().tiles, ["G", "O"]);
        assert_eq!(record.phony_tiles_held(7, 1), None);
    }

    #[test]
    fn each_phony_case_has_its_inference() {
        // Unchallenged: either inference reads it.
        assert!(inferred(2, true).unwrap().by_belief());
        assert_eq!(
            inferred(2, false).unwrap().source,
            Some(InferenceSource::Magpie)
        );
        // Right after it is taken back: MAGPIE's whole racks, the known
        // tiles and a random rest, saying why with the belief on; from the
        // phony's placement with it off.
        let taken_back = inferred(3, true).unwrap();
        assert_eq!(taken_back.known, "AGIOT");
        assert!(taken_back.fallback.is_some() && !taken_back.by_belief());
        assert!(taken_back
            .leaves
            .iter()
            .all(|leave| leave.leave.len() == 7 && leave.leave.contains('G')));
        let off = inferred(3, false).unwrap();
        assert_eq!((off.played.as_str(), off.known.as_str()), ("AGIOT", ""));
        // Later: the tiles kept, the known ones among them, either way.
        let later = inferred(5, true).unwrap();
        assert!(later.by_belief());
        assert_eq!(later.known, "GO");
        assert!(later.leaves.iter().all(|leave| leave.leave.contains("GO")));
        assert_eq!(inferred(5, false).unwrap().known, "GO");
        // Played out: nothing known.
        assert!(inferred(7, true).unwrap().known.is_empty());
        // Another lexicon has no belief network.
        let csw: Inference =
            serde_json::from_value(mock_inference(PHONY_GCG, "CSW24", 4, true).unwrap()).unwrap();
        assert_eq!(csw.source, Some(InferenceSource::Magpie));
        assert!(csw.fallback.unwrap().contains("CSW24"));
    }

    #[test]
    fn the_replayed_games_read_with_the_engines_own_inferences() {
        let games: Value = serde_json::from_str(REPLAY).unwrap();
        for key in ["nwl", "csw"] {
            let game = &games[key];
            let record: GameRecord = serde_json::from_value(json!({
                "lexicon": game["lexicon"], "gcg": game["gcg"], "players": game["players"],
                "ended": false, "positions": game["positions"]}))
            .unwrap();
            assert!(replayed_game(&record.gcg).is_some(), "{key}");
            for (_, inference) in game["inferences"].as_object().unwrap() {
                let _: Inference = serde_json::from_value(inference.clone()).unwrap();
            }
        }
        let nwl = games["nwl"]["gcg"].as_str().unwrap();
        // Right after FUTE is taken back, the network has no guess.
        let returned: Inference =
            serde_json::from_value(mock_inference(nwl, "NWL23", 9, true).unwrap()).unwrap();
        assert_eq!(returned.known, "EFTU");
        assert!(returned.fallback.is_some());
        let later: Inference =
            serde_json::from_value(mock_inference(nwl, "NWL23", 11, true).unwrap()).unwrap();
        assert!(later.by_belief());
        assert_eq!(later.known, "U");
        let csw = games["csw"]["gcg"].as_str().unwrap();
        let fallback: Inference =
            serde_json::from_value(mock_inference(csw, "CSW21", 1, true).unwrap()).unwrap();
        assert!(fallback.fallback.unwrap().contains("CSW21"));
    }
}
