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

    fn sim_event(id: u64, event: &str, iterations: u64, stopped: bool) -> String {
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
        json!({"event": event, "id": id, "kind": "sim", "iterations": iterations, "seconds": iterations as f64 / 400.0, "plays": plays, "stopped": stopped, "valid": true}).to_string()
    }

    fn start_sim(&self, id: u64, iterations: u64) {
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
                        connection.handle_line(&Self::sim_event(id, "finished", done, true));
                        return;
                    }
                    done = (done + 100).min(target);
                    connection.handle_line(&Self::sim_event(id, "snapshot", done, false));
                }
                connection.handle_line(&Self::sim_event(id, "finished", done, false));
            });
        }
        #[cfg(target_arch = "wasm32")]
        {
            let _ = generation;
            self.connection
                .handle_line(&Self::sim_event(id, "finished", target, false));
        }
    }

    fn answer(&self, request: &Value) -> Option<String> {
        let id = request["id"].as_u64().unwrap_or(0);
        let body = match request["type"].as_str().unwrap_or("") {
            "hello" => json!({"protocol": magpie_types::PROTOCOL_VERSION, "version": "mock"}),
            "configure" | "pause" => json!({}),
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
            "cancelDownload" | "cancelWordmap" | "releaseTables" | "commandStop" => json!({}),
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
            ]}),
            "distribution" => json!({"name": "english", "letters": english_letters()}),
            "fetchGcg" => json!({"gcg": MOCK_GCG}),
            "gcgHeader" => json!({"lexicon": "CSW24", "lexiconFromHeader": true, "players": [
                {"nickname": "alice", "name": "Alice"}, {"nickname": "bob", "name": "Bob"}]}),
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
                self.start_sim(id, request["iterations"].as_u64().unwrap_or(0));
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
