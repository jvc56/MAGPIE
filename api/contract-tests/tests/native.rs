//! The contract suite against the native backend: the C engine in a child
//! process.
#![cfg(not(target_arch = "wasm32"))]

use contract_tests::{self as suite, Platform, GAME};
use futures::executor::block_on;
use magpie_client::types::{
    AnalysisEvent, AnalysisRequest, BookDownload, EngineError, GenOpts, PoolShift, SimParams,
};
use magpie_client::{desktop_config, Engine};
use std::sync::OnceLock;
use std::time::{Duration, Instant};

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
    block_on(suite::collect_until_final(
        &Native,
        events,
        limit.as_secs() as u32,
    ))
}

/// Waits on this thread: the engine's replies come in on the client's own.
struct Native;

impl Platform for Native {
    fn now_ms(&self) -> f64 {
        static START: OnceLock<Instant> = OnceLock::new();
        START.get_or_init(Instant::now).elapsed().as_secs_f64() * 1000.0
    }

    async fn sleep(&self, ms: u32) {
        std::thread::sleep(Duration::from_millis(ms.into()));
    }
}

/// testdata/gcgs/success.gcg, which several tests analyze.
fn success_gcg() -> String {
    std::fs::read_to_string(format!("{}/testdata/gcgs/success.gcg", repo())).unwrap()
}

#[test]
fn win_pct_is_looked_up() {
    block_on(suite::win_pct_is_looked_up(&engine()));
}

#[test]
fn lexica_and_distribution() {
    block_on(suite::lexica_and_distribution(&engine()));
}

#[test]
fn words_are_looked_up() {
    block_on(suite::words_are_looked_up(&engine()));
}

#[test]
fn import_commit_and_generate() {
    block_on(suite::import_commit_and_generate(&engine()));
}

#[test]
fn unknown_lexicon_is_typed() {
    block_on(suite::unknown_lexicon_is_typed(&engine()));
}

#[test]
fn sim_finishes_and_stops() {
    block_on(suite::sim_finishes_and_stops(&engine(), &Native));
}

/// The pool shift a client configures changes static equities: the exact
/// leave values (from data/lexica/NWL23.rvt), the linear shift and none
/// differ, and a sim with the exact leave values, which builds those of its
/// pool for its rollouts, finishes.
#[test]
fn pool_shift_is_configured() {
    let engine = engine();
    let record = block_on(engine.import_gcg(GAME, "NWL23", None)).unwrap();
    let opts = GenOpts {
        rack: Some("DEIOSTU".into()),
        count: 5,
    };
    let mut budget = desktop_config(Vec::new()).budget;
    budget.threads = 2;
    let mut equities = Vec::new();
    for pool_shift in [PoolShift::Off, PoolShift::Linear, PoolShift::Exact] {
        budget.pool_shift = pool_shift;
        block_on(engine.configure(&budget)).unwrap();
        let moves = block_on(engine.generate(&record, 1, &opts)).unwrap();
        equities.push(moves.iter().map(|mv| mv.equity).collect::<Vec<_>>());
    }
    assert_ne!(equities[0], equities[1]);
    assert_ne!(equities[0], equities[2]);
    assert_ne!(equities[1], equities[2]);
    let handle = engine.analyze(
        &record,
        1,
        &AnalysisRequest::Sim(SimParams {
            plies: 2,
            iterations: 100,
            num_plays: 5,
            seed: 1,
            rack: Some("DEIOSTU".into()),
            ..SimParams::default()
        }),
    );
    let events = collect_until_final(handle.events(), Duration::from_secs(120));
    match events.last().unwrap() {
        AnalysisEvent::Finished(result) => assert_eq!(result.snapshot.plays.len(), 5),
        other => panic!("the sim didn't finish: {other:?}"),
    }
}

#[test]
fn sim_uses_edited_scores() {
    block_on(suite::sim_uses_edited_scores(&engine(), &Native));
}

#[test]
fn endgame_solves() {
    block_on(suite::endgame_solves(&engine(), &Native, &success_gcg()));
}

#[test]
fn review_keeps_the_played_move() {
    block_on(suite::review_keeps_the_played_move(
        &engine(),
        &Native,
        &success_gcg(),
    ));
}

/// A followed woogles.io game ends with both players' last known racks; the
/// latest turn holds the rack of the player to move.
#[test]
fn both_last_racks_import() {
    let gcg = "#character-encoding UTF-8\n#lexicon CSW21\n\
               #player1 alice Alice\n#player2 bob Bob\n\
               >alice: ADEIRST 8G AD +6 6\n\
               #rack1 EEIRSTT\n#rack2 AENNRST\n";
    let record = block_on(engine().import_gcg(gcg, "CSW21", None)).unwrap();
    let latest = record.position(record.event_count()).unwrap();
    assert_eq!(latest.on_turn, 1);
    assert_eq!(latest.racks[1].concat(), "AENNRST");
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
        // No stopping condition, so the sim is still running when the
        // engine is killed however fast the machine (it found its best play
        // in a third of a second with one); the time limit only bounds it.
        &AnalysisRequest::Sim(SimParams {
            plies: 2,
            num_plays: 5,
            seconds: 60,
            seed: 1,
            rack: Some("DEIOSTU".into()),
            options: [("scondition".to_string(), "none".to_string())].into(),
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
    block_on(suite::pre_endgame_solves(
        &engine(),
        &Native,
        &success_gcg(),
    ));
}

#[test]
fn inference_reads_the_last_play() {
    block_on(suite::inference_reads_the_last_play(
        &engine(),
        &Native,
        &success_gcg(),
    ));
}

/// Needs the engine's belief network (`-ibelief`) and its NWL23 weights in
/// data/lexica, which the data release doesn't have yet:
/// `cargo test -p contract-tests -- --ignored belief`.
#[test]
#[ignore]
fn belief_inference_reads_phonies() {
    block_on(suite::belief_inference_reads_phonies(&engine(), &Native));
}

#[test]
fn live_game_plays_turns() {
    block_on(suite::live_game_plays_turns(&engine(), &Native));
}

#[test]
fn live_phony_comes_off() {
    block_on(suite::live_phony_comes_off(&engine()));
}

#[test]
fn share_links_round_trip() {
    let xs = format!("{}/data/xs/english-v1/CSW24.kwg", repo());
    if !std::path::Path::new(&xs).is_file() {
        eprintln!("skipped: data/xs/english-v1 is missing");
        return;
    }
    block_on(suite::share_links_round_trip(&engine(), &success_gcg()));
}

/// Downloads a lexicon's files from the MAGPIE-DATA release the app's
/// built-in manifest is a copy of into an empty data folder, and plays from
/// them. Needs the network, so it runs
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

/// Board layouts, kept in an empty data folder ahead of the repository's.
#[test]
fn layouts_are_saved_and_played_on() {
    let folder = std::env::temp_dir().join(format!("magpie-layouts-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&folder);
    std::fs::create_dir_all(&folder).unwrap();
    let mut config = desktop_config(vec![
        folder.to_string_lossy().into_owned(),
        format!("{}/data", repo()),
    ]);
    config.engine_executable = Some(contract_engine());
    config.budget.threads = 2;
    let engine = block_on(Engine::connect(config)).expect("the engine starts");
    block_on(suite::layouts_are_saved_and_played_on(&engine));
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

/// Fetches MAGPIE-DATA's data manifest from a local server through the
/// engine, as the app learns of new editions, and reads it.
#[test]
fn fetches_the_data_manifest() {
    const MANIFEST: &[u8] = include_bytes!("../../../gui/data-manifest.json");
    let url = format!("{}/manifest.json", serve(MANIFEST));
    let engine = engine();
    block_on(engine.fetch_manifest(&url)).unwrap();
    let deadline = Instant::now() + Duration::from_secs(60);
    let status = loop {
        let status = block_on(engine.manifest_status()).unwrap().unwrap();
        if status.finished || Instant::now() > deadline {
            break status;
        }
        std::thread::sleep(Duration::from_millis(100));
    };
    assert_eq!(status.fetch_error, None, "{status:?}");
    let manifest =
        magpie_client::types::DataManifest::from_value(status.manifest.unwrap()).unwrap();
    assert!(manifest
        .lexicon("CSW24")
        .is_some_and(|lexicon| lexicon.current));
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
