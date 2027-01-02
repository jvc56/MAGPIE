//! The typed-API suite every engine backend must pass (MAGPIE_GUI_PLAN.md
//! §8, §11): one body per test, run against the native engine by
//! tests/native.rs and in the browser by tests/web.rs. Each takes the
//! engine, the [`Platform`]'s clock where it waits, and the fixture game
//! testdata/gcgs/success.gcg where it needs one.

use magpie_client::types::{
    move_key, read_shared_link, AnalysisEvent, AnalysisRequest, BoardLayout, Bonus,
    ChallengeParams, ChallengeRule, ChooseClock, ChooseParams, ChosenMove, Direction,
    EndgameParams, EngineError, EngineOptions, GameAction, GameRecord, GenOpts, InferParams,
    InferenceSource, LayoutInfo, Move, MoveKind, PegParams, ShareKind, SharedLink, SimParams,
};
use magpie_client::Engine;
use std::future::Future;

/// A game of one move, in a lexicon every backend has.
pub const GAME: &str = "#character-encoding UTF-8\n#lexicon CSW21\n#player1 alice Alice\n#player2 bob Bob\n>alice: AEINRST 8D RETAINS +66 66\n";

/// What waiting needs, which differs between a thread and a browser page.
pub trait Platform {
    /// Milliseconds since a fixed moment.
    fn now_ms(&self) -> f64;
    /// Waits without holding up the engine's replies.
    fn sleep(&self, ms: u32) -> impl Future<Output = ()>;
}

/// An analysis's events up to and including its final one.
pub async fn collect_until_final(
    platform: &impl Platform,
    events: async_channel::Receiver<AnalysisEvent>,
    limit_seconds: u32,
) -> Vec<AnalysisEvent> {
    let deadline = platform.now_ms() + f64::from(limit_seconds) * 1000.0;
    let mut seen = Vec::new();
    while platform.now_ms() < deadline {
        match events.try_recv() {
            Ok(event) => {
                let last = event.is_final();
                seen.push(event);
                if last {
                    return seen;
                }
            }
            Err(_) => platform.sleep(20).await,
        }
    }
    panic!("no final event in {limit_seconds} s: {seen:?}");
}

pub async fn lexica_and_distribution(engine: &Engine) {
    let lexica = engine.lexica().await.unwrap();
    assert!(lexica.iter().any(|lexicon| lexicon.name == "CSW21"));
    let distribution = engine.distribution("CSW21").await.unwrap();
    assert_eq!(distribution.total_tiles(), 100);
    assert_eq!(distribution.tile_score("Q", false), 10);
    assert_eq!(distribution.tile_score("q", true), 0);
}

pub async fn win_pct_is_looked_up(engine: &Engine) {
    // Level with 50 tiles in the bag, the move worth something; 20 points
    // behind, less.
    let (level, behind) = engine.win_pct("CSW21", 0, -20, 50, [7, 7]).await.unwrap();
    assert!((50.0..75.0).contains(&level), "{level}");
    assert!(behind < level, "{behind} < {level}");
    // Ahead by 30 with the bag empty and few tiles left: all but won.
    let (ahead, _) = engine.win_pct("CSW21", 30, 0, 0, [3, 2]).await.unwrap();
    assert!(ahead > 95.0, "{ahead}");
    assert!(engine.win_pct("CSW21", 0, 0, 0, [8, 7]).await.is_err());
}

pub async fn words_are_looked_up(engine: &Engine) {
    let lookup = engine.words("CSW21", "CARE", "anagrams").await.unwrap();
    let words: Vec<&str> = lookup.words.iter().map(|word| word.word.as_str()).collect();
    assert_eq!(words, ["ACER", "ACRE", "CARE", "RACE"]);
    let care = &lookup.words[2];
    assert_eq!(care.front_hooks, ["S"]);
    assert!(care.inner_front && care.inner_back);
    let blank = engine.words("CSW21", "QI?", "anagrams").await.unwrap();
    assert!(blank.words.iter().any(|word| word.word == "QIs"));
    assert!(engine.words("CSW21", "QI", "build").await.is_err());
}

/// The on-turn rack the generate tests use, and a count.
fn opts_with(count: u32) -> GenOpts {
    GenOpts {
        rack: Some("DEIOSTU".into()),
        count,
    }
}

pub async fn import_commit_and_generate(engine: &Engine) {
    let record = engine.import_gcg(GAME, "NWL23", None).await.unwrap();
    assert_eq!(record.event_count(), 1);
    assert_eq!(record.players, ["Alice".to_string(), "Bob".to_string()]);
    let after = record.position(1).unwrap();
    assert_eq!(after.scores, [66, 0]);
    assert_eq!(after.on_turn, 1);
    assert_eq!(after.tile(7, 3).unwrap().letter, "R");

    let moves = engine
        .generate(
            &record,
            1,
            &GenOpts {
                rack: Some("DEIOSTU".into()),
                count: 10,
            },
        )
        .await
        .unwrap();
    assert_eq!(moves.len(), 10);
    assert_eq!(moves[0].kind, MoveKind::Place);
    assert!(moves
        .windows(2)
        .all(|pair| pair[0].equity >= pair[1].equity));

    // A typed move, phony or not, comes back with the phonies it forms.
    let opts = GenOpts {
        rack: Some("DEIOSTU".into()),
        count: 1,
    };
    let (_, phony) = engine
        .generate_typed(&record, 1, &opts, "8D RETAINSO")
        .await
        .unwrap();
    let phony = phony.unwrap();
    assert_eq!(phony.phonies, ["RETAINSO".to_string()]);
    assert_eq!(phony.mv.kind, MoveKind::Place);
    let (_, word) = engine
        .generate_typed(&record, 1, &opts, "G7 TA")
        .await
        .unwrap();
    assert!(word.unwrap().phonies.is_empty());
    let (_, wrong) = engine
        .generate_typed(&record, 1, &opts, "8D XYZZY")
        .await
        .unwrap();
    assert!(wrong.is_err());

    // The opponent's threats: the best scores first, with no leave.
    let threats = engine.threats(&record, 1, &opts_with(5)).await.unwrap();
    assert_eq!(threats.len(), 5);
    assert!(threats
        .windows(2)
        .all(|pair| pair[0].score >= pair[1].score));
    assert!(threats.iter().all(|threat| threat.leave.is_empty()));
    // After a play of the player on turn's, phony or not, they are on the
    // board with it: some play through its T at G7. A play that isn't a move of
    // their rack is refused.
    let many = GenOpts {
        rack: Some("DEIOSTU".into()),
        count: 20000,
    };
    let (threats, play) = engine
        .threats_after(&record, 1, &many, "G7 TA")
        .await
        .unwrap();
    assert_eq!(play.placed_tiles(), [(6, 6, "T")]);
    let through_it = |threat: &Move| {
        let (Some(row), Some(col), Some(dir)) = (threat.row, threat.col, threat.dir) else {
            return false;
        };
        (0..threat.tiles.len()).any(|step| {
            let (row, col) = match dir {
                Direction::Horizontal => (row as usize, col as usize + step),
                Direction::Vertical => (row as usize + step, col as usize),
            };
            (row, col) == (6, 6) && threat.tiles[step].is_empty()
        })
    };
    assert!(threats.iter().any(through_it));
    let before = engine.threats(&record, 1, &many).await.unwrap();
    assert!(!before.iter().any(through_it));
    assert!(engine
        .threats_after(&record, 1, &many, "8D XYZZY")
        .await
        .is_err());

    let update = engine
        .apply(
            &record,
            &GameAction::Commit {
                at: 1,
                rack: "DEIOSTU".into(),
                mv: moves[0].ucgi.clone(),
                note: "best".into(),
            },
        )
        .await
        .unwrap();
    assert_eq!(update.record.event_count(), 2);
    assert_eq!(update.score, moves[0].score);
    assert_eq!(update.record.note(1), "best");

    let bad = engine
        .apply(
            &record,
            &GameAction::Commit {
                at: 1,
                rack: "DEIOSTU".into(),
                mv: "8A ZZZ".into(),
                note: String::new(),
            },
        )
        .await;
    assert!(matches!(bad, Err(EngineError::Engine(_))), "{bad:?}");
}

pub async fn unknown_lexicon_is_typed(engine: &Engine) {
    let gcg = GAME.replace("CSW21", "FRA99");
    match engine.import_gcg(&gcg, "CSW21", None).await {
        Err(EngineError::UnsupportedLexicon { name, .. }) => assert_eq!(name, "FRA99"),
        other => panic!("{other:?}"),
    }
    let record = engine
        .import_gcg(&gcg, "CSW21", Some("CSW21"))
        .await
        .unwrap();
    assert_eq!(record.lexicon, "CSW21");
}

pub async fn sim_finishes_and_stops(engine: &Engine, platform: &impl Platform) {
    let record = engine.import_gcg(GAME, "CSW21", None).await.unwrap();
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
    let mut with_heat_map = request(300, 1);
    if let AnalysisRequest::Sim(params) = &mut with_heat_map {
        params.heat_map = true;
    }
    let handle = engine.analyze(&record, 1, &with_heat_map);
    let events = collect_until_final(platform, handle.events(), 120).await;
    match events.last().unwrap() {
        AnalysisEvent::Finished(result) => {
            assert_eq!(result.snapshot.plays.len(), 5);
            assert!(result.snapshot.iterations >= 300);
            // Each play's statistics a ply: the mean score and bingo chance.
            let plies = &result.snapshot.plays[0].plies;
            assert_eq!(plies.len(), 2);
            assert!(plies
                .iter()
                .all(|ply| ply.score > 0.0 && (0.0..=100.0).contains(&ply.bingo)));
            // And its heat maps, a ply each: the replies cover some squares.
            let heat_map = engine
                .heat_map(&result.snapshot.plays[0].mv.ucgi)
                .await
                .unwrap()
                .expect("a heat map");
            assert_eq!(heat_map.plies.len(), 2);
            let ply = &heat_map.plies[0];
            assert_eq!(ply.all.len(), heat_map.dim * heat_map.dim);
            assert!(ply.all.iter().sum::<u64>() > 0);
            assert!(ply.moves > 0 && ply.all.iter().all(|&count| count <= ply.moves));
            assert!(ply
                .all
                .iter()
                .zip(&ply.bingo)
                .all(|(all, bingo)| bingo <= all));
        }
        other => panic!("{other:?}"),
    }

    // A second analysis replaces a running one, which ends as stopped.
    let long = engine.analyze(&record, 1, &request(100_000_000, 2));
    platform.sleep(300).await;
    let short = engine.analyze(&record, 1, &request(100, 3));
    let long_events = collect_until_final(platform, long.events(), 60).await;
    assert!(
        matches!(long_events.last(), Some(AnalysisEvent::Stopped(_))),
        "{long_events:?}"
    );
    let short_events = collect_until_final(platform, short.events(), 120).await;
    assert!(
        matches!(short_events.last(), Some(AnalysisEvent::Finished(_))),
        "{short_events:?}"
    );

    let stopped = engine.analyze(&record, 1, &request(100_000_000, 4));
    platform.sleep(300).await;
    stopped.stop();
    let stopped_events = collect_until_final(platform, stopped.events(), 60).await;
    assert!(
        matches!(stopped_events.last(), Some(AnalysisEvent::Stopped(_))),
        "{stopped_events:?}"
    );
}

pub async fn endgame_solves(engine: &Engine, platform: &impl Platform, gcg: &str) {
    let record = engine.import_gcg(gcg, "CSW21", None).await.unwrap();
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
    let events = collect_until_final(platform, handle.events(), 60).await;
    let Some(AnalysisEvent::Finished(result)) = events.last() else {
        panic!("the endgame didn't finish: {events:?}");
    };
    let endgame = result.snapshot.endgame.as_ref().expect("endgame results");
    assert_eq!(endgame.depth, 4);
    assert_eq!(endgame.status, "finished");
    assert_eq!(endgame.lines.len(), 3);
    // Once finished, every line is solved, and the analysis took some time.
    assert!(endgame.lines.iter().all(|line| !line.provisional));
    assert!(endgame.elapsed > 0.0);
    let best = &endgame.lines[0];
    assert_eq!(best.value, 22);
    assert_eq!(best.moves[0].player, 0);
    assert!(best.moves.iter().any(|mv| mv.opponent_rack.is_some()));
}

/// A sim with each player's score set in place of the position's (a
/// what-if): far ahead the player to move wins nearly always, and far
/// behind nearly never.
pub async fn sim_uses_edited_scores(engine: &Engine, platform: &impl Platform) {
    let record = engine.import_gcg(GAME, "CSW21", None).await.unwrap();
    let on_turn = record.position(1).unwrap().on_turn;
    let mut best = Vec::new();
    for lead in [400, -400] {
        let mut scores = [0, 0];
        scores[on_turn] = lead.max(0);
        scores[1 - on_turn] = (-lead).max(0);
        let handle = engine.analyze_with_scores(
            &record,
            1,
            &AnalysisRequest::Sim(SimParams {
                plies: 2,
                iterations: 100,
                num_plays: 3,
                seed: 1,
                rack: Some("DEIOSTU".into()),
                inference: Some(false),
                ..SimParams::default()
            }),
            Some(scores),
        );
        let events = collect_until_final(platform, handle.events(), 120).await;
        let Some(AnalysisEvent::Finished(result)) = events.last() else {
            panic!("the sim didn't finish: {events:?}");
        };
        best.push(result.snapshot.plays[0].win_pct);
    }
    assert!(best[0] > 95.0, "400 ahead: {best:?}");
    assert!(best[1] < 5.0, "400 behind: {best:?}");
}

/// In review, the move played stays a candidate: a sim keeps it however it
/// ranks, and an endgame values it in the same solve.
pub async fn review_keeps_the_played_move(engine: &Engine, platform: &impl Platform, gcg: &str) {
    let record = engine.import_gcg(gcg, "CSW21", None).await.unwrap();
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
    let events = collect_until_final(platform, handle.events(), 120).await;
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
    let events = collect_until_final(platform, handle.events(), 60).await;
    let Some(AnalysisEvent::Finished(result)) = events.last() else {
        panic!("the endgame didn't finish: {events:?}");
    };
    let endgame = result.snapshot.endgame.as_ref().expect("endgame results");
    let line = endgame.played.as_ref().expect("the played move's line");
    assert_eq!(line.moves[0].mv.key(), key);
    assert!(line.value <= endgame.lines[0].value);
}

pub async fn pre_endgame_solves(engine: &Engine, platform: &impl Platform, gcg: &str) {
    let record = engine.import_gcg(gcg, "CSW21", None).await.unwrap();
    // After 21 events one tile is in the bag, and Josh has EMNORST.
    let handle = engine.analyze(
        &record,
        21,
        // Time for the solve to finish a play's outcomes on a CI runner
        // busy with the other tests (3 seconds was not always enough).
        &AnalysisRequest::Peg(PegParams {
            seconds: 10,
            ..PegParams::default()
        }),
    );
    let events = collect_until_final(platform, handle.events(), 60).await;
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
    let mut outcomes = None;
    for play in &peg.plays {
        outcomes = engine.peg_outcomes(&play.mv.text).await.unwrap();
        if outcomes.is_some() {
            break;
        }
    }
    let outcomes = outcomes.expect("a play's outcomes");
    assert!(!outcomes.rows.is_empty());
    assert!(outcomes.rows.iter().all(|row| row.weight > 0));
    // A draw that empties the bag has its own endgame, which solves exactly
    // apart from the analysis. Each draw here empties it, so each with a
    // line has one; outcomes from the quick first pass, which searches no
    // endgames, have neither.
    assert!(outcomes
        .rows
        .iter()
        .all(|row| row.pv.is_empty() || row.start_cgp.is_some()));
    if let Some(row) = outcomes.rows.iter().find(|row| row.start_cgp.is_some()) {
        let cgp = row.start_cgp.as_deref().unwrap_or_default();
        let solved = engine.solve_line("CSW21", cgp, None, 10).await.unwrap();
        assert!(!solved.lines.is_empty());
        assert!(!row.start_mover_to_move);
    }
    assert_eq!(engine.peg_outcomes("8A ZZZ").await.unwrap(), None);
}

pub async fn inference_reads_the_last_play(engine: &Engine, platform: &impl Platform, gcg: &str) {
    let record = engine.import_gcg(gcg, "CSW21", None).await.unwrap();
    // MAGPIE's own inference: -ibelief is auto unless told, which takes the
    // belief network where the data has CSW21's.
    let request = AnalysisRequest::Infer(InferParams {
        options: EngineOptions::from([("ibelief".into(), "false".into())]),
        rack: None,
    });
    // The first event is Tim's 8D WAITE for 24.
    let handle = engine.analyze(&record, 1, &request);
    let events = collect_until_final(platform, handle.events(), 60).await;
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
    // Its summary: WAITE kept two tiles, which have a leave value, and threw
    // none back; the bag is compared with a full one.
    let summary = inference.summary.as_ref().expect("a summary");
    let kept = summary.kept.as_ref().expect("tiles kept");
    assert_eq!(kept.count, 2);
    assert!(kept.leave_value.is_some() && kept.leave_value_random.is_some());
    // Every letter's chance of being kept, as the inference's own.
    assert_eq!(kept.letters.len(), inference.letters.len());
    for odds in &kept.letters {
        let listed = inference
            .letters
            .iter()
            .find(|listed| listed.letter == odds.letter)
            .expect("the letter listed");
        assert!((odds.pct - listed.pct).abs() < 1e-6, "{odds:?} {listed:?}");
        assert!((0.0..=100.0).contains(&odds.random_pct));
    }
    assert!(summary.thrown.is_none());
    assert!(summary.telegraphed_bits.is_some_and(|bits| bits >= 0.0));
    assert!(summary.bag.as_ref().is_some_and(|bag| bag.tiles > 0));
    assert_eq!(summary.full_bag.tiles, 100);
    // With no tiles known; an engine before the belief network names no
    // source.
    assert_ne!(inference.source, Some(InferenceSource::Belief));
    assert!(inference.known.is_empty());
}

/// An NWL23 game whose phony is taken back: Bob shows A G I O T with GOATI
/// (event 1), takes it back (event 2), plays three of them in TAXI (event
/// 4) and, after Alice passes (event 5), the last two in GO (event 6).
pub const PHONY_GAME: &str = "#character-encoding UTF-8\n#lexicon NWL23\n#player1 alice Alice\n#player2 bob Bob\n>alice: AELNRST 8H ANT +6 6\n>bob: AGIOTXY 9D GOATI +9 9\n>bob: AGIOTXY -- -9 0\n>alice: EELRSUW I6 RU.E +6 12\n>bob: AGIOTXY K5 TAXI +26 26\n>alice: DEILSWZ - +0 12\n>bob: DEGNOOY L4 GO +8 34\n";

/// Zeroberry's belief network (`-ibelief true`) in NWL23: a plain play;
/// right after a phony is taken back, no guess (MAGPIE's own, saying why:
/// the tiles it showed and a random draw of the rest, as whole racks); the
/// tiles kept with some of the phony's still held, known; and nothing known
/// once they are played. With it off, MAGPIE's own infers right after the
/// phony from its placement, as if it had stood. Needs the belief
/// network's weights (lexica/NWL23.belief and .beliefobs) in the data.
pub async fn belief_inference_reads_phonies(engine: &Engine, platform: &impl Platform) {
    let record = engine.import_gcg(PHONY_GAME, "NWL23", None).await.unwrap();
    assert_eq!(record.event_count(), 7);
    let infer = |belief: bool| {
        AnalysisRequest::Infer(InferParams {
            options: EngineOptions::from([("ibelief".into(), belief.to_string())]),
            rack: None,
        })
    };
    let inferred = |at: usize, belief: bool| {
        let handle = engine.analyze(&record, at, &infer(belief));
        async move {
            match collect_until_final(platform, handle.events(), 60)
                .await
                .last()
            {
                Some(AnalysisEvent::Finished(result)) => result.snapshot.inference.clone(),
                other => panic!("{other:?}"),
            }
            .expect("an inference")
        }
    };
    let sorted = |mut tiles: Vec<String>| {
        tiles.sort();
        tiles
    };
    // Alice's RUNE: the network's, nothing known.
    let plain = inferred(4, true).await;
    assert_eq!(plain.source, Some(InferenceSource::Belief), "{plain:?}");
    assert!(plain.known.is_empty());
    // Right after GOATI is taken back: no guess, the known tiles in every
    // whole rack.
    let taken_back = inferred(3, true).await;
    assert_ne!(taken_back.source, Some(InferenceSource::Belief));
    assert!(taken_back.fallback.is_some());
    assert!(taken_back.played.is_empty());
    assert_eq!(sorted(taken_back.known_tiles()), ["A", "G", "I", "O", "T"]);
    for leave in &taken_back.leaves {
        let mut rest = magpie_client::types::split_letters(&leave.leave);
        assert_eq!(rest.len(), 7, "{}", leave.leave);
        for tile in taken_back.known_tiles() {
            let at = rest.iter().position(|held| *held == tile);
            assert!(at.is_some(), "{} lacks {tile}", leave.leave);
            rest.remove(at.unwrap());
        }
    }
    // After TAXI: the tiles kept, G and O among them.
    let later = inferred(5, true).await;
    assert_eq!(later.source, Some(InferenceSource::Belief), "{later:?}");
    assert_eq!(sorted(later.known_tiles()), ["G", "O"]);
    assert!(later
        .leaves
        .iter()
        .all(|leave| leave.leave.contains('G') && leave.leave.contains('O')));
    // GO played them: nothing known again.
    assert!(inferred(7, true).await.known.is_empty());
    // Off: MAGPIE's own, from the phony's placement.
    let magpie = inferred(3, false).await;
    assert_ne!(magpie.source, Some(InferenceSource::Belief));
    assert_eq!(magpie.played, "AGIOT");
    assert!(magpie.known.is_empty());
}

/// The play the play chooser chooses before event `at`, on Automatic but for
/// the options given.
pub async fn choose(
    engine: &Engine,
    platform: &impl Platform,
    record: &GameRecord,
    at: usize,
    params: ChooseParams,
    options: &[(&str, &str)],
) -> ChosenMove {
    let mut all: EngineOptions = ["pcrlamc", "pcinfer", "pcbelief", "pcbook"]
        .map(|name| (name.to_string(), "auto".to_string()))
        .into();
    for (name, value) in options {
        all.insert(name.to_string(), value.to_string());
    }
    let request = AnalysisRequest::Choose(ChooseParams {
        options: all,
        ..params
    });
    let handle = engine.analyze(record, at, &request);
    let events = collect_until_final(platform, handle.events(), 60).await;
    let Some(AnalysisEvent::Finished(result)) = events.last() else {
        panic!("{events:?}");
    };
    result.snapshot.chosen.clone().expect("a chosen play")
}

/// The tiles in the bag before event `at`, with full racks.
fn bag_before(record: &GameRecord, at: usize) -> usize {
    let played = record.position(at).unwrap().board_letters().count();
    (100 - played).saturating_sub(14)
}

/// The play chooser picks its search by the bag, gives it that search's
/// time, says how it went, and follows the switches of the app's settings.
pub async fn play_chooser_reports_its_search(engine: &Engine, platform: &impl Platform, gcg: &str) {
    let record = engine.import_gcg(gcg, "CSW21", None).await.unwrap();
    let find = |fits: &dyn Fn(usize) -> bool| {
        (1..record.event_count())
            .find(|at| {
                let position = record.position(*at).unwrap();
                position.racks[position.on_turn].len() == 7
                    && record.infers_before(*at)
                    && fits(bag_before(&record, *at))
            })
            .expect("a position with that bag and a whole rack")
    };
    let untimed = || ChooseParams {
        seconds: 2,
        peg_seconds: Some(1),
        endgame_seconds: Some(3),
        ..ChooseParams::default()
    };

    // A sim, by default with an inference and never with RLAMC.
    let sim_at = find(&|bag| (30..70).contains(&bag));
    let inferring = || ChooseParams {
        // Time enough for the inference on a slow machine.
        seconds: 5,
        ..untimed()
    };
    let chosen = choose(engine, platform, &record, sim_at, inferring(), &[]).await;
    assert_eq!(chosen.report.search, "sim");
    assert_eq!(chosen.budget, 5.0);
    assert!(chosen.report.plays > 1 && chosen.report.plies > 1);
    assert!(chosen.report.rollouts > 0 && !chosen.report.rlamc);
    let chosen = choose(
        engine,
        platform,
        &record,
        sim_at,
        untimed(),
        &[("pcrlamc", "true"), ("pcinfer", "false")],
    )
    .await;
    assert!(chosen.report.rlamc && !chosen.report.inferred);
    let chosen = choose(
        engine,
        platform,
        &record,
        sim_at,
        inferring(),
        &[("pcrlamc", "false"), ("pcinfer", "true")],
    )
    .await;
    assert!(!chosen.report.rlamc && chosen.report.inferred);

    // On a clock it budgets its own time, and an increment gives it more.
    let on_clock = |increment| ChooseParams {
        clock: Some(ChooseClock {
            used: 20.0,
            total: 30.0,
            increment,
        }),
        ..untimed()
    };
    let without = choose(engine, platform, &record, sim_at, on_clock(0), &[]).await;
    let with = choose(engine, platform, &record, sim_at, on_clock(1), &[]).await;
    assert!(without.budget > 0.0 && without.budget < 10.0);
    assert!(with.budget > without.budget + 0.5);

    // The pre-endgame and the endgame take their own limits.
    let peg_at = find(&|bag| (1..=4).contains(&bag));
    let chosen = choose(engine, platform, &record, peg_at, untimed(), &[]).await;
    assert_eq!((chosen.report.search.as_str(), chosen.budget), ("peg", 1.0));
    let endgame_at = (peg_at..record.event_count())
        .find(|at| record.position(*at).unwrap().board_letters().count() >= 86)
        .expect("an endgame");
    let chosen = choose(engine, platform, &record, endgame_at, untimed(), &[]).await;
    assert_eq!(
        (chosen.report.search.as_str(), chosen.budget),
        ("endgame", 3.0)
    );
}

/// The opening book and the belief network, for an engine with its book
/// setting off and both files for `lexicon`.
pub async fn play_chooser_uses_book_and_belief(
    engine: &Engine,
    platform: &impl Platform,
    lexicon: &str,
) {
    let record = engine.new_game(lexicon, ["Me", "MAGPIE"]).await.unwrap();
    let deal = GameAction::Deal { first: 0, seed: 7 };
    let dealt = engine.apply(&record, &deal).await.unwrap().record;
    let params = || ChooseParams {
        seconds: 2,
        rack: None,
        ..ChooseParams::default()
    };
    let chosen = choose(engine, platform, &dealt, 0, params(), &[]).await;
    assert_eq!(chosen.report.search, "sim", "the book setting is off");
    let chosen = choose(engine, platform, &dealt, 0, params(), &[("pcbook", "true")]).await;
    assert_eq!(chosen.report.search, "book");
    let off = [("pcbook", "false")];
    let chosen = choose(engine, platform, &dealt, 0, params(), &off).await;
    assert_eq!(chosen.report.search, "sim");

    let first = GameAction::LiveMove {
        player: 0,
        mv: chosen.mv.ucgi,
        rule: ChallengeRule::Single,
        seed: 8,
        unchallenged: false,
    };
    let played = engine.apply(&dealt, &first).await.unwrap().record;
    for (belief, used) in [("auto", true), ("true", true), ("false", false)] {
        let options = [("pcbelief", belief)];
        let chosen = choose(engine, platform, &played, 1, params(), &options).await;
        assert_eq!(chosen.report.belief, used, "-pcbelief {belief}");
    }
}

/// Untimed play against the engine (D16): a deal, a human move, and the
/// computer's reply chosen by a sim without inference, all live.
pub async fn live_game_plays_turns(engine: &Engine, platform: &impl Platform) {
    let record = engine.new_game("CSW21", ["Me", "MAGPIE"]).await.unwrap();
    let dealt = engine
        .apply(&record, &GameAction::Deal { first: 0, seed: 7 })
        .await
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
    let after_human = engine
        .apply(
            &dealt,
            &GameAction::LiveMove {
                player: 0,
                mv: exchange,
                rule: ChallengeRule::Single,
                seed: 8,
                unchallenged: false,
            },
        )
        .await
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
    let events = collect_until_final(platform, handle.events(), 60).await;
    let Some(AnalysisEvent::Finished(result)) = events.last() else {
        panic!("{events:?}");
    };
    let best = result.snapshot.plays[0].mv.ucgi.clone();
    let after_computer = engine
        .apply(
            &after_human,
            &GameAction::LiveMove {
                player: 1,
                mv: best,
                rule: ChallengeRule::Single,
                seed: 9,
                unchallenged: false,
            },
        )
        .await
        .unwrap()
        .record;
    assert_eq!(after_computer.event_count(), 2);
    assert_eq!(after_computer.position(2).unwrap().on_turn, 0);
    // A challenge of a valid play: the computer's move stands.
    let challenged = engine
        .apply(
            &after_computer,
            &GameAction::LiveChallenge {
                player: 0,
                rule: ChallengeRule::Single,
            },
        )
        .await
        .unwrap()
        .record;
    assert!(challenged.event_count() >= 2);
}

/// MAGPIE, knowing its own rack, weighs a phony: one that wastes both blanks
/// stands, one that scores a bingo comes off.
pub async fn phonies_are_judged(engine: &Engine, platform: &impl Platform) {
    let record = engine.new_game("CSW21", ["Me", "MAGPIE"]).await.unwrap();
    for (phony, rack, own_rack, challenged) in [
        ("8g.vvS", "??AEINS", "AEINRST", false),
        ("8b.ZIRTAES", "AEIRSTZ", "CDLNOUV", true),
    ] {
        let request = AnalysisRequest::Challenge(ChallengeParams {
            mv: phony.into(),
            clock: Some(ChooseClock {
                used: 0.0,
                total: 1500.0,
                increment: 0,
            }),
            rack: Some(rack.into()),
            challenger_rack: Some(own_rack.into()),
            ..ChallengeParams::default()
        });
        let handle = engine.analyze(&record, 0, &request);
        let events = collect_until_final(platform, handle.events(), 60).await;
        let Some(AnalysisEvent::Finished(result)) = events.last() else {
            panic!("{events:?}");
        };
        let verdict = result.snapshot.verdict.unwrap();
        assert!(verdict.phony);
        assert_eq!(verdict.challenge, challenged, "{phony}");
    }
}

/// Plays typed into a sim's list, one far down it and a phony, are in every
/// snapshot of a sim that keeps them and are simmed, whichever way it picks
/// the rest; a phony can also be among plays simmed alone. Typed plays are
/// read while a sim runs.
pub async fn a_sim_takes_typed_plays(engine: &Engine, platform: &impl Platform) {
    let record = engine.new_game("CSW21", ["Me", "You"]).await.unwrap();
    let rack = "AEINRST".to_string();
    let opts = GenOpts {
        rack: Some(rack.clone()),
        count: 1,
    };
    let typed = |text: &'static str| engine.generate_typed(&record, 0, &opts, text);
    let low = typed("8H AT").await.unwrap().1.unwrap();
    let phony = typed("8D TSRNIEA").await.unwrap().1.unwrap();
    assert!(low.phonies.is_empty() && !phony.phonies.is_empty());
    let wanted = [low.mv.key(), phony.mv.key()];
    let ucgis = vec![low.mv.ucgi, phony.mv.ucgi];
    // Both named for every sim: MAGPIE keeps settings between them.
    let on = |names: &[&str]| -> EngineOptions {
        ["lamc", "rlamc"]
            .map(|name| (name.to_string(), names.contains(&name).to_string()))
            .into()
    };
    let sims = [
        (on(&[]), Vec::new(), ucgis.clone()),
        (on(&["lamc"]), Vec::new(), ucgis.clone()),
        (on(&["lamc", "rlamc"]), Vec::new(), ucgis.clone()),
        (on(&[]), ucgis, Vec::new()),
    ];
    for (options, moves, keep) in sims {
        let shown = format!("{options:?} {moves:?} {keep:?}");
        let request = AnalysisRequest::Sim(SimParams {
            iterations: 200,
            seconds: 5,
            num_plays: 3,
            seed: 1,
            rack: Some(rack.clone()),
            inference: Some(false),
            options,
            moves,
            keep,
            ..SimParams::default()
        });
        let handle = engine.analyze(&record, 0, &request);
        assert!(typed("8H ET").await.unwrap().1.is_ok(), "{shown}");
        let events = collect_until_final(platform, handle.events(), 120).await;
        for event in &events {
            let (snapshot, last) = match event {
                AnalysisEvent::Snapshot(snapshot) => (snapshot, false),
                AnalysisEvent::Finished(result) => (&result.snapshot, true),
                _ => continue,
            };
            for key in &wanted {
                let play = snapshot.plays.iter().find(|play| play.mv.key() == *key);
                // Before it has its plays, a sim lists none.
                assert!(
                    play.is_some() || snapshot.plays.is_empty(),
                    "{shown}: {event:?}"
                );
                assert!(
                    !last || play.is_some_and(|play| play.rollouts > 0),
                    "{shown}: {event:?}"
                );
            }
        }
        assert!(
            matches!(events.last(), Some(AnalysisEvent::Finished(_))),
            "{shown}: {events:?}"
        );
    }
}

/// A phony played live in a game against MAGPIE, after both players have
/// moved: it goes on, comes off by challenge, and the turn passes, the
/// player keeping their tiles. The GUI lists the phony first, as typed.
pub async fn live_phony_comes_off(engine: &Engine) {
    let record = engine.new_game("CSW21", ["Me", "MAGPIE"]).await.unwrap();
    let mut game = engine
        .apply(&record, &GameAction::Deal { first: 0, seed: 7 })
        .await
        .unwrap()
        .record;
    // Each player's top static play, as live moves.
    for (player, seed) in [(0, 8), (1, 9)] {
        let at = game.event_count();
        let rack = game.position(at).unwrap().racks[player].concat();
        let opts = GenOpts {
            rack: Some(rack),
            count: 1,
        };
        let best = engine.generate(&game, at, &opts).await.unwrap()[0]
            .ucgi
            .clone();
        game = engine
            .apply(
                &game,
                &GameAction::LiveMove {
                    player,
                    mv: best,
                    rule: ChallengeRule::Single,
                    seed,
                    unchallenged: false,
                },
            )
            .await
            .unwrap()
            .record;
    }
    let at = game.event_count();
    let before = game.position(at).unwrap();
    assert_eq!(before.on_turn, 0);
    let rack = before.racks[0].concat();
    let opts = GenOpts {
        rack: Some(rack.clone()),
        count: 1000,
    };
    // A phony: a play of two tiles or more, its tiles reversed.
    let moves = engine.generate(&game, at, &opts).await.unwrap();
    let mut phony = None;
    for mv in moves.iter().filter(|mv| {
        mv.kind == MoveKind::Place
            && mv.tiles.len() >= 2
            && mv.tiles.iter().all(|tile| !tile.is_empty())
            && mv
                .tiles
                .iter()
                .all(|tile| tile.chars().all(|c| c.is_ascii_uppercase()))
    }) {
        let position = mv.text.split(' ').next().unwrap();
        let reversed: String = mv.tiles.iter().rev().cloned().collect();
        let text = format!("{position} {reversed}");
        let (_, typed) = engine
            .generate_typed(&game, at, &opts, &text)
            .await
            .unwrap();
        if let Ok(typed) = typed {
            if !typed.phonies.is_empty() {
                phony = Some(typed);
                break;
            }
        }
    }
    let phony = phony.expect("a phony among the reversed plays");
    let update = engine
        .apply(
            &game,
            &GameAction::LiveMove {
                player: 0,
                mv: phony.mv.ucgi.clone(),
                rule: ChallengeRule::Single,
                seed: 10,
                unchallenged: false,
            },
        )
        .await
        .unwrap_or_else(|error| panic!("{} came off with an error: {error:?}", phony.mv.text));
    let after = update.record.position(update.record.event_count()).unwrap();
    assert_eq!(after.on_turn, 1);
    assert_eq!(after.scores, before.scores);
    let mut kept = after.racks[0].clone();
    let mut held = before.racks[0].clone();
    kept.sort();
    held.sort();
    assert_eq!(kept, held, "the phony's tiles go back on the rack");
    // Unchallenged, it stays and scores.
    let update = engine
        .apply(
            &game,
            &GameAction::LiveMove {
                player: 0,
                mv: phony.mv.ucgi.clone(),
                rule: ChallengeRule::Single,
                seed: 10,
                unchallenged: true,
            },
        )
        .await
        .unwrap_or_else(|error| panic!("{} stayed with an error: {error:?}", phony.mv.text));
    let after = update.record.position(update.record.event_count()).unwrap();
    assert_eq!(after.on_turn, 1);
    assert_eq!(after.scores[0], before.scores[0] + phony.mv.score);
    assert_eq!(after.scores[1], before.scores[1]);
}

pub async fn share_links_round_trip(engine: &Engine, gcg: &str) {
    let record = engine
        .import_gcg(gcg, "CSW24", Some("CSW24"))
        .await
        .unwrap();
    // A game: the same events come back.
    let link = engine
        .share_link(ShareKind::Game, &record.gcg, "CSW24")
        .await
        .unwrap();
    assert_eq!(read_shared_link(&link.url()), Ok(Some(link.clone())));
    let shared = engine.open_shared_link(&link).await.unwrap();
    let reopened = engine.import_gcg(&shared, "CSW24", None).await.unwrap();
    assert_eq!(reopened.positions.len(), record.positions.len());
    assert_eq!(
        reopened.positions.last().unwrap().cgp,
        record.positions.last().unwrap().cgp
    );
    // A position, with one rack unknown: the board, racks and scores.
    let cgp = &record.positions[10].cgp;
    let link = engine
        .share_link(ShareKind::Position, cgp, "CSW24")
        .await
        .unwrap();
    let shared = engine.open_shared_link(&link).await.unwrap();
    let fields = |text: &str| {
        text.split_whitespace()
            .take(3)
            .collect::<Vec<_>>()
            .join(" ")
    };
    assert_eq!(fields(&shared), fields(cgp), "{cgp} came back as {shared}");
    // It opens as a game that starts there.
    let start = GameRecord::gcg_from_position(&shared, "CSW24", ["Ann", "Bob"]);
    let opened = engine
        .import_gcg(&start, "CSW24", None)
        .await
        .unwrap_or_else(|error| panic!("{start}: {error}"));
    assert_eq!(opened.event_count(), 0);
    assert_eq!(fields(&opened.positions[0].cgp), fields(cgp), "{start}");
    assert!(engine
        .open_shared_link(&SharedLink {
            kind: ShareKind::Game,
            token: "AAAAAAAAAAAAAAAA".into(),
        })
        .await
        .is_err());
}

/// An engine says what it plays, and a GCG's header what its game is, which
/// needn't be something the engine plays.
pub async fn engine_and_header_say_what_they_play(engine: &Engine) {
    let engine_plays = engine.capabilities().await.unwrap();
    assert_eq!(engine_plays.board_dim, Some(15));
    assert_eq!(engine_plays.rack_size, Some(7));
    let classic = engine_plays.variant("classic").unwrap();
    for analysis in [
        "sim",
        "endgame",
        "peg",
        "infer",
        "choose",
        "challenge",
        "threats",
    ] {
        assert!(classic.runs(analysis), "{analysis}");
    }
    assert_eq!(classic.needs, None);
    let wordsmog = engine_plays.variant("wordsmog").unwrap();
    assert!(wordsmog.needs.is_some());
    assert!(!wordsmog.runs("threats"));
    let woadwage = engine_plays.variant("woadwage").unwrap();
    assert_eq!(woadwage.needs, None);
    assert!(woadwage.runs("sim") && !woadwage.runs("threats"));

    let gcg = |settings: &str| GAME.replacen("#player1", &format!("{settings}#player1"), 1);
    let header = |settings: &str| {
        let gcg = gcg(settings);
        async move { engine.gcg_header(&gcg, "NWL23").await.unwrap() }
    };
    // Games on the standard board: it isn't sent, before or after opening.
    for (settings, variant) in [
        ("", "classic"),
        ("#board-layout CrosswordGame\n", "classic"),
        ("#game-type WordSmog\n", "wordsmog"),
        ("#game-type woadwage\n", "woadwage"),
    ] {
        let header = header(settings).await;
        assert_eq!(header.lexicon, "CSW21");
        assert_eq!(header.variant.as_deref(), Some(variant), "{settings}");
        assert_eq!(header.board, None, "{settings}");
        let record = engine
            .import_gcg(&gcg(settings), "NWL23", None)
            .await
            .unwrap();
        assert_eq!(record.layout, None, "{settings}");
        assert_eq!(record.rules_key(), "CSW21", "{settings}");
    }
    // Games this engine doesn't play: their headers read, and opening them
    // fails.
    let header_21 = header("#board-layout SuperCrosswordGame\n").await;
    let board = header_21.board.unwrap();
    assert_eq!((board.name.as_str(), board.dim), ("standard21", Some(21)));
    let unknown = header("#game-type NoSuchGame\n").await.variant.unwrap();
    assert_eq!(unknown, "nosuchgame");
    assert_eq!(engine_plays.variant(&unknown), None);
    let elsewhere = header("#board-layout not-here\n").await.board.unwrap();
    assert_eq!((elsewhere.name.as_str(), elsewhere.dim), ("not-here", None));
    for settings in [
        "#board-layout SuperCrosswordGame\n",
        "#game-type NoSuchGame\n",
        "#board-layout not-here\n",
    ] {
        let opened = engine.import_gcg(&gcg(settings), "NWL23", None).await;
        assert!(opened.is_err(), "{settings}");
    }
}

/// A board layout saved, listed, played on, changed and deleted. `engine`
/// is one whose first data folder is the test's own.
pub async fn layouts_are_saved_and_played_on(engine: &Engine) {
    const NAME: &str = "contract-test";
    let mut layout = BoardLayout::blank(NAME, 15);
    layout.start = (7, 6);
    layout.set_bonus(7, 6, Bonus::QuadrupleLetter);
    layout.set_bonus(7, 0, Bonus::Brick);
    engine.save_layout(&layout).await.unwrap();
    let saved = |layouts: Vec<LayoutInfo>| layouts.into_iter().find(|i| i.layout.name == NAME);
    let info = saved(engine.layouts().await.unwrap()).expect("the layout is listed");
    assert!(!info.built_in);
    assert_eq!(info.layout, layout);

    let record = engine
        .new_game_on("CSW21", ["Me", "You"], NAME)
        .await
        .unwrap();
    assert_eq!(record.board(), layout);
    let standard = engine.new_game("CSW21", ["Me", "You"]).await.unwrap();
    assert_eq!(standard.layout, None);
    assert_ne!(record.rules_key(), standard.rules_key());
    let commit = |record: GameRecord| async move {
        let action = GameAction::Commit {
            at: 0,
            rack: "QIAAAAA".into(),
            mv: "8G QI".into(),
            note: String::new(),
        };
        engine.apply(&record, &action).await.unwrap().record
    };
    // The Q counts four times.
    let played = commit(record.clone()).await;
    assert_eq!(played.position(1).unwrap().scores[0], 41);
    // Opened again from its GCG, it is on the same board.
    let opened = engine
        .import_gcg(&played.gcg, "CSW21", Some("CSW21"))
        .await
        .unwrap();
    assert_eq!(opened.board(), layout);
    // Its header names it too, with its size.
    let header = engine.gcg_header(&played.gcg, "CSW21").await.unwrap();
    let board = header.board.unwrap();
    assert_eq!((board.name.as_str(), board.dim), (NAME, Some(15)));

    // Changed under the same name, the next play is scored by it.
    layout.set_bonus(7, 6, Bonus::QuadrupleWord);
    engine.save_layout(&layout).await.unwrap();
    let played = commit(record).await;
    assert_eq!(played.position(1).unwrap().scores[0], 44);
    assert_eq!(played.board(), layout);

    // MAGPIE's own can't be replaced, nor a start be a brick.
    assert!(engine.save_layout(&BoardLayout::standard()).await.is_err());
    layout.set_bonus(7, 6, Bonus::Brick);
    assert!(engine.save_layout(&layout).await.is_err());

    engine.delete_layout(NAME).await.unwrap();
    assert!(saved(engine.layouts().await.unwrap()).is_none());
    let error = engine
        .import_gcg(&played.gcg, "CSW21", Some("CSW21"))
        .await
        .unwrap_err();
    assert!(error.to_string().contains(NAME), "{error}");
}
