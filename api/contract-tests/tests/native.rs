//! The contract suite against the native backend: the C engine in a child
//! process.

use futures::executor::block_on;
use magpie_client::types::{
    move_key, read_shared_link, AnalysisEvent, AnalysisRequest, BookDownload, ChallengeRule,
    EndgameParams, EngineError, GameAction, GameRecord, GenOpts, InferParams, MoveKind, PegParams,
    ShareKind, SharedLink, SimParams,
};
use magpie_client::{desktop_config, Engine};
use std::time::{Duration, Instant};

const GAME: &str = "#character-encoding UTF-8\n#lexicon CSW21\n#player1 alice Alice\n#player2 bob Bob\n>alice: AEINRST 8D RETAINS +66 66\n";

/// The repository, for its data/ and testdata/: `MAGPIE_CONTRACT_REPO` when
/// the suite runs away from where it was built (cross-built for Windows),
/// otherwise the one it was built in.
fn repo() -> String {
    std::env::var("MAGPIE_CONTRACT_REPO")
        .unwrap_or_else(|_| concat!(env!("CARGO_MANIFEST_DIR"), "/../..").into())
}

/// The engine process's executable, `MAGPIE_CONTRACT_ENGINE` likewise.
fn contract_engine() -> String {
    std::env::var("MAGPIE_CONTRACT_ENGINE")
        .unwrap_or_else(|_| env!("CARGO_BIN_EXE_contract-engine").into())
}

fn engine() -> Engine {
    let repo = repo();
    let mut config = desktop_config(vec![format!("{repo}/data")]);
    config.engine_executable = Some(contract_engine());
    config.budget.threads = 2;
    block_on(Engine::connect(config)).expect("the engine starts")
}

fn collect_until_final(
    events: async_channel::Receiver<AnalysisEvent>,
    limit: Duration,
) -> Vec<AnalysisEvent> {
    let deadline = Instant::now() + limit;
    let mut seen = Vec::new();
    while Instant::now() < deadline {
        match events.try_recv() {
            Ok(event) => {
                let last = event.is_final();
                seen.push(event);
                if last {
                    return seen;
                }
            }
            Err(_) => std::thread::sleep(Duration::from_millis(20)),
        }
    }
    panic!("no final event in {limit:?}: {seen:?}");
}

#[test]
fn lexica_and_distribution() {
    let engine = engine();
    let lexica = block_on(engine.lexica()).unwrap();
    assert!(lexica.iter().any(|lexicon| lexicon.name == "CSW21"));
    let distribution = block_on(engine.distribution("CSW21")).unwrap();
    assert_eq!(distribution.total_tiles(), 100);
    assert_eq!(distribution.tile_score("Q", false), 10);
    assert_eq!(distribution.tile_score("q", true), 0);
}

#[test]
fn import_commit_and_generate() {
    let engine = engine();
    let record = block_on(engine.import_gcg(GAME, "NWL23", None)).unwrap();
    assert_eq!(record.event_count(), 1);
    assert_eq!(record.players, ["Alice".to_string(), "Bob".to_string()]);
    let after = record.position(1).unwrap();
    assert_eq!(after.scores, [66, 0]);
    assert_eq!(after.on_turn, 1);
    assert_eq!(after.tile(7, 3).unwrap().letter, "R");

    let moves = block_on(engine.generate(
        &record,
        1,
        &GenOpts {
            rack: Some("DEIOSTU".into()),
            count: 10,
        },
    ))
    .unwrap();
    assert_eq!(moves.len(), 10);
    assert_eq!(moves[0].kind, MoveKind::Place);
    assert!(moves
        .windows(2)
        .all(|pair| pair[0].equity >= pair[1].equity));

    let update = block_on(engine.apply(
        &record,
        &GameAction::Commit {
            at: 1,
            rack: "DEIOSTU".into(),
            mv: moves[0].ucgi.clone(),
            note: "best".into(),
        },
    ))
    .unwrap();
    assert_eq!(update.record.event_count(), 2);
    assert_eq!(update.score, moves[0].score);
    assert_eq!(update.record.note(1), "best");

    let bad = block_on(engine.apply(
        &record,
        &GameAction::Commit {
            at: 1,
            rack: "DEIOSTU".into(),
            mv: "8A ZZZ".into(),
            note: String::new(),
        },
    ));
    assert!(matches!(bad, Err(EngineError::Engine(_))), "{bad:?}");
}

#[test]
fn unknown_lexicon_is_typed() {
    let engine = engine();
    let gcg = GAME.replace("CSW21", "FRA99");
    match block_on(engine.import_gcg(&gcg, "CSW21", None)) {
        Err(EngineError::UnsupportedLexicon { name, .. }) => assert_eq!(name, "FRA99"),
        other => panic!("{other:?}"),
    }
    let record = block_on(engine.import_gcg(&gcg, "CSW21", Some("CSW21"))).unwrap();
    assert_eq!(record.lexicon, "CSW21");
}

#[test]
fn sim_finishes_and_stops() {
    let engine = engine();
    let record = block_on(engine.import_gcg(GAME, "CSW21", None)).unwrap();
    let request = |iterations, seed| {
        AnalysisRequest::Sim(SimParams {
            plies: 2,
            iterations,
            num_plays: 5,
            seed,
            rack: Some("DEIOSTU".into()),
            ..SimParams::default()
        })
    };
    let handle = engine.analyze(&record, 1, &request(300, 1));
    let events = collect_until_final(handle.events(), Duration::from_secs(120));
    match events.last().unwrap() {
        AnalysisEvent::Finished(result) => {
            assert_eq!(result.snapshot.plays.len(), 5);
            assert!(result.snapshot.iterations >= 300);
        }
        other => panic!("{other:?}"),
    }

    // A second analysis replaces a running one, which ends as stopped.
    let long = engine.analyze(&record, 1, &request(100_000_000, 2));
    std::thread::sleep(Duration::from_millis(300));
    let short = engine.analyze(&record, 1, &request(100, 3));
    let long_events = collect_until_final(long.events(), Duration::from_secs(60));
    assert!(
        matches!(long_events.last(), Some(AnalysisEvent::Stopped(_))),
        "{long_events:?}"
    );
    let short_events = collect_until_final(short.events(), Duration::from_secs(120));
    assert!(
        matches!(short_events.last(), Some(AnalysisEvent::Finished(_))),
        "{short_events:?}"
    );

    let stopped = engine.analyze(&record, 1, &request(100_000_000, 4));
    std::thread::sleep(Duration::from_millis(300));
    stopped.stop();
    let stopped_events = collect_until_final(stopped.events(), Duration::from_secs(60));
    assert!(
        matches!(stopped_events.last(), Some(AnalysisEvent::Stopped(_))),
        "{stopped_events:?}"
    );
}

#[test]
fn endgame_solves() {
    let engine = engine();
    let repo = repo();
    let gcg = std::fs::read_to_string(format!("{repo}/testdata/gcgs/success.gcg")).unwrap();
    let record = block_on(engine.import_gcg(&gcg, "CSW21", None)).unwrap();
    // After 22 events the bag is empty: Tim, with ACEHLRT, against an F.
    let handle = engine.analyze(
        &record,
        22,
        &AnalysisRequest::Endgame(EndgameParams {
            plies: 4,
            lines: 3,
            ..EndgameParams::default()
        }),
    );
    let events = collect_until_final(handle.events(), Duration::from_secs(60));
    let Some(AnalysisEvent::Finished(result)) = events.last() else {
        panic!("the endgame didn't finish: {events:?}");
    };
    let endgame = result.snapshot.endgame.as_ref().expect("endgame results");
    assert_eq!(endgame.depth, 4);
    assert_eq!(endgame.status, "finished");
    assert_eq!(endgame.lines.len(), 3);
    let best = &endgame.lines[0];
    assert_eq!(best.value, 22);
    assert_eq!(best.moves[0].player, 0);
    assert!(best.moves.iter().any(|mv| mv.opponent_rack.is_some()));
}

/// In review, the move played stays a candidate: a sim keeps it however it
/// ranks, and an endgame values it in the same solve.
#[test]
fn review_keeps_the_played_move() {
    let engine = engine();
    let repo = repo();
    let gcg = std::fs::read_to_string(format!("{repo}/testdata/gcgs/success.gcg")).unwrap();
    let record = block_on(engine.import_gcg(&gcg, "CSW21", None)).unwrap();
    // The first play through a tile on the board.
    let events = record.events();
    let at = (0..events.len())
        .find(|at| events[*at].description.contains('.') && record.played_move(*at).is_some())
        .expect("a play through a tile");
    let played = record.played_move(at).unwrap();
    assert!(!played.contains('.'), "{played}");
    let position = record.position(at).unwrap();
    let key = move_key(&position, &played).expect("the played move reads");
    let handle = engine.analyze(
        &record,
        at,
        &AnalysisRequest::Sim(SimParams {
            iterations: 100,
            num_plays: 3,
            seed: 1,
            inference: Some(false),
            played: Some(played.clone()),
            ..SimParams::default()
        }),
    );
    let events = collect_until_final(handle.events(), Duration::from_secs(120));
    let Some(AnalysisEvent::Finished(result)) = events.last() else {
        panic!("the sim didn't finish: {events:?}");
    };
    assert!(
        result
            .snapshot
            .plays
            .iter()
            .any(|play| play.mv.key() == key),
        "{played} is not among {:?}",
        result
            .snapshot
            .plays
            .iter()
            .map(|play| &play.mv.text)
            .collect::<Vec<_>>()
    );

    // Tim's RELATCH was a phony, taken off; then Josh goes out with his F.
    assert_eq!(record.played_move(22), None);
    let played = record.played_move(24).expect("event 24 is a play");
    let key = move_key(&record.position(24).unwrap(), &played).unwrap();
    let handle = engine.analyze(
        &record,
        24,
        &AnalysisRequest::Endgame(EndgameParams {
            plies: 4,
            lines: 1,
            played: Some(played),
            ..EndgameParams::default()
        }),
    );
    let events = collect_until_final(handle.events(), Duration::from_secs(60));
    let Some(AnalysisEvent::Finished(result)) = events.last() else {
        panic!("the endgame didn't finish: {events:?}");
    };
    let endgame = result.snapshot.endgame.as_ref().expect("endgame results");
    let line = endgame.played.as_ref().expect("the played move's line");
    assert_eq!(line.moves[0].mv.key(), key);
    assert!(line.value <= endgame.lines[0].value);
}

/// A killed engine process fails what was waiting on it, and the next
/// request starts a new one; the game lives in the caller's record.
#[cfg(unix)]
#[test]
fn engine_restarts_after_a_crash() {
    let engine = engine();
    let record = block_on(engine.import_gcg(GAME, "CSW21", None)).unwrap();
    let analysis = engine.analyze(
        &record,
        1,
        &AnalysisRequest::Sim(SimParams {
            plies: 2,
            num_plays: 5,
            seed: 1,
            rack: Some("DEIOSTU".into()),
            ..SimParams::default()
        }),
    );
    let events = analysis.events();
    std::thread::sleep(Duration::from_millis(500));
    let first = engine.engine_process_id().expect("the engine runs");
    let killed = std::process::Command::new("kill")
        .args(["-9", &first.to_string()])
        .status()
        .unwrap();
    assert!(killed.success());
    let seen = collect_until_final(events, Duration::from_secs(10));
    match seen.last() {
        Some(AnalysisEvent::Failed(error)) => {
            assert_eq!(error, &EngineError::Disconnected.to_string())
        }
        other => panic!("expected Failed, got {other:?}"),
    }
    let opts = GenOpts {
        rack: Some("DEIOSTU".into()),
        ..GenOpts::default()
    };
    let moves = block_on(engine.generate(&record, 1, &opts)).unwrap();
    assert!(!moves.is_empty());
    let second = engine.engine_process_id().expect("a new engine runs");
    assert_ne!(first, second);
}

#[test]
fn pre_endgame_solves() {
    let engine = engine();
    let gcg = std::fs::read_to_string(format!("{}/testdata/gcgs/success.gcg", repo())).unwrap();
    let record = block_on(engine.import_gcg(&gcg, "CSW21", None)).unwrap();
    // After 21 events one tile is in the bag, and Josh has EMNORST.
    let handle = engine.analyze(
        &record,
        21,
        &AnalysisRequest::Peg(PegParams {
            seconds: 3,
            ..PegParams::default()
        }),
    );
    let events = collect_until_final(handle.events(), Duration::from_secs(60));
    let Some(AnalysisEvent::Finished(result)) = events.last() else {
        panic!("{events:?}");
    };
    let peg = result.snapshot.peg.as_ref().expect("a pre-endgame status");
    assert!(peg.done);
    assert!(!peg.plays.is_empty());
    let best = &peg.plays[0];
    assert!(best.win_pct.is_some_and(|win| (0.0..=100.0).contains(&win)));
    // The draw outcomes of the best play the solve got to, which on a busy
    // machine may not be the best play: one tile in the bag, so each row
    // draws one.
    let outcomes = peg
        .plays
        .iter()
        .find_map(|play| block_on(engine.peg_outcomes(&play.mv.text)).unwrap())
        .expect("a play's outcomes");
    assert!(!outcomes.rows.is_empty());
    assert!(outcomes.rows.iter().all(|row| row.weight > 0));
    assert_eq!(block_on(engine.peg_outcomes("8A ZZZ")).unwrap(), None);
}

#[test]
fn inference_reads_the_last_play() {
    let engine = engine();
    let gcg = std::fs::read_to_string(format!("{}/testdata/gcgs/success.gcg", repo())).unwrap();
    let record = block_on(engine.import_gcg(&gcg, "CSW21", None)).unwrap();
    // The first event is Tim's 8D WAITE for 24.
    let handle = engine.analyze(&record, 1, &AnalysisRequest::Infer(InferParams {}));
    let events = collect_until_final(handle.events(), Duration::from_secs(60));
    let Some(AnalysisEvent::Finished(result)) = events.last() else {
        panic!("{events:?}");
    };
    let inference = result.snapshot.inference.as_ref().expect("an inference");
    assert_eq!(inference.played, "AEITW");
    assert_eq!(inference.score, 24);
    assert!(inference.racks > 0);
    assert!(!inference.leaves.is_empty());
    let total: f64 = inference.leaves.iter().map(|leave| leave.pct).sum();
    assert!(total <= 100.0 + 1e-6, "{total}");
    assert!(inference
        .letters
        .iter()
        .all(|odds| (0.0..=100.0).contains(&odds.pct)));
}

/// Untimed play against the engine (D16): a deal, a human move, and the
/// computer's reply chosen by a sim without inference, all live.
#[test]
fn live_game_plays_turns() {
    let engine = engine();
    let record = block_on(engine.new_game("CSW21", ["Me", "MAGPIE"])).unwrap();
    let dealt = block_on(engine.apply(&record, &GameAction::Deal { first: 0, seed: 7 }))
        .unwrap()
        .record;
    let start = dealt.position(dealt.event_count()).unwrap();
    assert_eq!(start.racks[0].len(), 7);
    assert_eq!(
        start.racks[1].len(),
        7,
        "the last position holds both racks"
    );
    // The GCG names only the rack of the player on turn.
    assert!(dealt.gcg.contains("#rack1 "));
    assert!(!dealt.gcg.contains("#rack2 "));
    let exchange = format!("ex {}", start.racks[0][..2].concat());
    let after_human = block_on(engine.apply(
        &dealt,
        &GameAction::LiveMove {
            player: 0,
            mv: exchange,
            rule: ChallengeRule::Single,
            seed: 8,
        },
    ))
    .unwrap()
    .record;
    assert_eq!(after_human.event_count(), 1);
    let turn = after_human.position(1).unwrap();
    assert_eq!(turn.on_turn, 1);
    assert!(after_human.gcg.contains("#rack2 "));
    // The computer's move: a short sim, no inference, then played live.
    let handle = engine.analyze(
        &after_human,
        1,
        &AnalysisRequest::Sim(SimParams {
            plies: 2,
            iterations: 200,
            num_plays: 5,
            seed: 3,
            inference: Some(false),
            ..SimParams::default()
        }),
    );
    let events = collect_until_final(handle.events(), Duration::from_secs(60));
    let Some(AnalysisEvent::Finished(result)) = events.last() else {
        panic!("{events:?}");
    };
    let best = result.snapshot.plays[0].mv.ucgi.clone();
    let after_computer = block_on(engine.apply(
        &after_human,
        &GameAction::LiveMove {
            player: 1,
            mv: best,
            rule: ChallengeRule::Single,
            seed: 9,
        },
    ))
    .unwrap()
    .record;
    assert_eq!(after_computer.event_count(), 2);
    assert_eq!(after_computer.position(2).unwrap().on_turn, 0);
    // A challenge of a valid play: the computer's move stands.
    let challenged = block_on(engine.apply(
        &after_computer,
        &GameAction::LiveChallenge {
            player: 0,
            rule: ChallengeRule::Single,
        },
    ))
    .unwrap()
    .record;
    assert!(challenged.event_count() >= 2);
}

#[test]
fn share_links_round_trip() {
    let repo = repo();
    if !std::path::Path::new(&format!("{repo}/data/xs/english-v1/CSW24.kwg")).is_file() {
        eprintln!("skipped: data/xs/english-v1 is missing");
        return;
    }
    let engine = engine();
    let gcg = std::fs::read_to_string(format!("{repo}/testdata/gcgs/success.gcg")).unwrap();
    let record = block_on(engine.import_gcg(&gcg, "CSW24", Some("CSW24"))).unwrap();
    // A game: the same events come back.
    let link = block_on(engine.share_link(ShareKind::Game, &record.gcg, "CSW24")).unwrap();
    assert_eq!(read_shared_link(&link.url()), Ok(Some(link.clone())));
    let shared = block_on(engine.open_shared_link(&link)).unwrap();
    let reopened = block_on(engine.import_gcg(&shared, "CSW24", None)).unwrap();
    assert_eq!(reopened.positions.len(), record.positions.len());
    assert_eq!(
        reopened.positions.last().unwrap().cgp,
        record.positions.last().unwrap().cgp
    );
    // A position, with one rack unknown: the board, racks and scores.
    let cgp = &record.positions[10].cgp;
    let link = block_on(engine.share_link(ShareKind::Position, cgp, "CSW24")).unwrap();
    let shared = block_on(engine.open_shared_link(&link)).unwrap();
    let fields = |text: &str| {
        text.split_whitespace()
            .take(3)
            .collect::<Vec<_>>()
            .join(" ")
    };
    assert_eq!(fields(&shared), fields(cgp), "{cgp} came back as {shared}");
    // It opens as a game that starts there.
    let start = GameRecord::gcg_from_position(&shared, "CSW24", ["Ann", "Bob"]);
    let opened = block_on(engine.import_gcg(&start, "CSW24", None))
        .unwrap_or_else(|error| panic!("{start}: {error}"));
    assert_eq!(opened.event_count(), 0);
    assert_eq!(fields(&opened.positions[0].cgp), fields(cgp), "{start}");
    assert!(block_on(engine.open_shared_link(&SharedLink {
        kind: ShareKind::Game,
        token: "AAAAAAAAAAAAAAAA".into(),
    }))
    .is_err());
}

/// Downloads a lexicon's files from the pinned MAGPIE-DATA commit into an
/// empty data folder, and plays from them. Needs the network, so it runs
/// only when asked: `cargo test -p contract-tests -- --ignored downloads`.
#[test]
#[ignore]
fn downloads_a_lexicon() {
    let manifest: magpie_client::types::DataManifest =
        serde_json::from_str(include_str!("../../../gui/data-manifest.json")).unwrap();
    let folder = std::env::temp_dir().join(format!("magpie-download-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&folder);
    let mut config = desktop_config(vec![folder.to_string_lossy().into_owned()]);
    config.engine_executable = Some(contract_engine());
    let engine = block_on(Engine::connect(config)).expect("the engine starts");
    assert!(block_on(engine.lexica()).unwrap().is_empty());
    block_on(engine.download(&manifest.base_url, manifest.files_for("OSW1"))).unwrap();
    let deadline = Instant::now() + Duration::from_secs(300);
    let status = loop {
        let status = block_on(engine.download_status()).unwrap().unwrap();
        if status.finished || Instant::now() > deadline {
            break status;
        }
        std::thread::sleep(Duration::from_millis(200));
    };
    assert_eq!(status.download_error, None, "{status:?}");
    assert_eq!(status.files_done, status.files);
    let lexica = block_on(engine.lexica()).unwrap();
    assert!(
        lexica.iter().any(|lexicon| lexicon.name == "OSW1"),
        "{lexica:?}"
    );
    let record = block_on(engine.import_gcg(GAME, "OSW1", Some("OSW1"))).unwrap();
    let moves = block_on(engine.generate(
        &record,
        1,
        &GenOpts {
            rack: Some("AEEGLNR".into()),
            count: 3,
        },
    ))
    .unwrap();
    assert!(!moves.is_empty());
    // Again: every file is there, so nothing is fetched.
    block_on(engine.download(&manifest.base_url, manifest.files_for("OSW1"))).unwrap();
    let _ = std::fs::remove_dir_all(&folder);
}

/// Builds a word map into an empty data folder ahead of the repository's,
/// where the lexica then report it, and cancels a second build.
#[test]
fn builds_a_word_map() {
    let repo = repo();
    let folder = std::env::temp_dir().join(format!("magpie-wordmap-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&folder);
    std::fs::create_dir_all(&folder).unwrap();
    let mut config = desktop_config(vec![
        folder.to_string_lossy().into_owned(),
        format!("{repo}/data"),
    ]);
    config.engine_executable = Some(contract_engine());
    config.budget.threads = 2;
    let engine = block_on(Engine::connect(config)).expect("the engine starts");
    let wait = || {
        let deadline = Instant::now() + Duration::from_secs(240);
        loop {
            let status = block_on(engine.wordmap_status()).unwrap().unwrap();
            if status.finished || Instant::now() > deadline {
                return status;
            }
            std::thread::sleep(Duration::from_millis(100));
        }
    };
    block_on(engine.build_wordmap("OSW1")).unwrap();
    let status = wait();
    assert_eq!(status.build_error, None, "{status:?}");
    assert!(folder.join("lexica/OSW1.wmp").is_file());
    let lexica = block_on(engine.lexica()).unwrap();
    assert!(lexica
        .iter()
        .any(|lexicon| lexicon.name == "OSW1" && lexicon.has_wordmap));
    block_on(engine.build_wordmap("OSW2")).unwrap();
    block_on(engine.cancel_wordmap()).unwrap();
    let status = wait();
    assert!(status.build_error.is_some(), "{status:?}");
    assert!(!folder.join("lexica/OSW2.wmp").exists());
    // A rack info table needs the word map first.
    block_on(engine.build_rack_info_table("OSW3")).unwrap();
    let status = wait();
    assert_eq!(status.table, "rit");
    assert!(
        status
            .build_error
            .as_deref()
            .is_some_and(|error| error.contains("word map first")),
        "{status:?}"
    );
    let _ = std::fs::remove_dir_all(&folder);
}

/// Serves `body` to every GET on a local port until the test ends, and
/// returns the base URL.
fn serve(body: &'static [u8]) -> String {
    use std::io::{Read, Write};
    let listener = std::net::TcpListener::bind("127.0.0.1:0").unwrap();
    let port = listener.local_addr().unwrap().port();
    std::thread::spawn(move || {
        for stream in listener.incoming() {
            let Ok(mut stream) = stream else { continue };
            let mut request = Vec::new();
            let mut buffer = [0u8; 1024];
            while !request.windows(4).any(|window| window == b"\r\n\r\n") {
                match stream.read(&mut buffer) {
                    Ok(0) | Err(_) => break,
                    Ok(read) => request.extend_from_slice(&buffer[..read]),
                }
            }
            let header = format!(
                "HTTP/1.1 200 OK\r\nContent-Length: {}\r\nContent-Type: application/gzip\r\nConnection: close\r\n\r\n",
                body.len()
            );
            let _ = stream.write_all(header.as_bytes());
            let _ = stream.write_all(body);
        }
    });
    format!("http://127.0.0.1:{port}")
}

/// Downloads a gzipped opening book from a local server into the first
/// data folder, where the lexica then report it; and refuses one whose
/// checksum is wrong, leaving nothing behind (D20).
#[test]
fn downloads_an_opening_book() {
    const GZ: &[u8] = include_bytes!("book.obk.gz");
    const GZ_SHA256: &str = "512c5ea33089c4b82ac8107570966c1494365e1c91d66b7c0df6caec4e9a65ed";
    const SHA256: &str = "06d1e7aacf1af269bc62a34e6375afa5ca54e7dc8f5da0a2e9adb062a84b5442";
    let url = format!("{}/CSW21.obk.gz", serve(GZ));
    let repo = repo();
    let folder = std::env::temp_dir().join(format!("magpie-book-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&folder);
    std::fs::create_dir_all(&folder).unwrap();
    let mut config = desktop_config(vec![
        folder.to_string_lossy().into_owned(),
        format!("{repo}/data"),
    ]);
    config.engine_executable = Some(contract_engine());
    config.budget.threads = 2;
    let engine = block_on(Engine::connect(config)).expect("the engine starts");
    let has_book = || {
        block_on(engine.lexica())
            .unwrap()
            .iter()
            .any(|lexicon| lexicon.name == "CSW21" && lexicon.has_opening_book)
    };
    let download = |gz_sha256: &str| {
        block_on(engine.download_book(BookDownload {
            url: url.clone(),
            gz_sha256: gz_sha256.into(),
            sha256: SHA256.into(),
            lexicon: "CSW21".into(),
            bytes: GZ.len() as u64,
        }))
        .unwrap();
        let deadline = Instant::now() + Duration::from_secs(60);
        loop {
            let status = block_on(engine.download_status()).unwrap().unwrap();
            if status.finished || Instant::now() > deadline {
                break status;
            }
            std::thread::sleep(Duration::from_millis(50));
        }
    };
    assert!(!has_book());
    let book = folder.join("books").join("CSW21.obk");

    let refused = download(&"0".repeat(64));
    assert!(refused.finished, "{refused:?}");
    assert!(refused.download_error.is_some(), "{refused:?}");
    assert!(!book.exists());
    let leftovers: Vec<_> = std::fs::read_dir(folder.join("books"))
        .map(|entries| entries.flatten().map(|entry| entry.file_name()).collect())
        .unwrap_or_default();
    assert!(leftovers.is_empty(), "{leftovers:?}");

    let status = download(GZ_SHA256);
    assert_eq!(status.download_error, None, "{status:?}");
    assert_eq!(status.bytes_done, GZ.len() as u64, "{status:?}");
    let expected: Vec<u8> = (0..400)
        .flat_map(|line| format!("opening book line {line}\n").into_bytes())
        .collect();
    assert_eq!(std::fs::read(&book).unwrap(), expected);
    assert!(has_book());
    let _ = std::fs::remove_dir_all(&folder);
}

/// Fetches a release list from a local server and finds the newer release
/// with this platform's package (D37); a list that isn't JSON is an error.
#[test]
fn checks_for_a_newer_release() {
    use magpie_client::types::release::{newer_release, AppPlatform};
    let engine = engine();
    let platform = AppPlatform::LinuxX86_64;
    let listing = format!(
        r#"[{{"tag_name":"v99.0.0","html_url":"https://example.org/v99","assets":[{{"name":"{}"}}]}},
            {{"tag_name":"v100.0.0","assets":[]}}]"#,
        platform.asset_name("99.0.0")
    );
    let listing: &'static str = Box::leak(listing.into_boxed_str());
    let check = |url: String| {
        block_on(engine.check_releases(&url)).unwrap();
        let deadline = Instant::now() + Duration::from_secs(30);
        loop {
            let status = block_on(engine.release_check_status()).unwrap().unwrap();
            if status.finished || Instant::now() > deadline {
                break status;
            }
            std::thread::sleep(Duration::from_millis(50));
        }
    };
    let status = check(serve(listing.as_bytes()));
    assert_eq!(status.check_error, None, "{status:?}");
    let releases = status.releases.unwrap();
    let version = block_on(engine.engine_version()).unwrap();
    let newer = newer_release(&releases, &version, platform).unwrap();
    assert_eq!(newer.tag_name, "v99.0.0");
    assert_eq!(newer.html_url, "https://example.org/v99");

    let refused = check(serve(b"<html>rate limited</html>"));
    assert!(refused.check_error.is_some(), "{refused:?}");
    assert!(refused.releases.is_none());
}
