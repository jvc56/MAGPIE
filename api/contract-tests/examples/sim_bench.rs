//! Times a seeded sim through magpie-client and the native engine process,
//! for comparison with the command line running the same sim (D23, §11's
//! perf check):
//!
//!   cargo run --release -p contract-tests --example sim_bench -- THREADS ROUNDS
//!
//! It prints the engine's own seconds for each round, which leave out
//! starting the engine and loading the lexicon. The command line runs the
//! same commands the engine's dispatcher does, on the same record
//! (contract_tests::GAME in game.gcg), and reports the same iterations; run
//! it in a folder of its own with a link to data/, since it reads and saves
//! settings.txt in the current folder:
//!
//!   printf 'set -lex CSW21 -wmp false -rit false -pegadjust auto -inftemps auto -threads THREADS -sinfer false -scensus false -tliminfer false\nload game.gcg\ngoto end\ngoto 1\nrack DEIOSTU\ngsimulate -plies 2 -numplays 15 -iterations 30000 -tlim 0 -seed 3\n' | magpie
//!
//! Pin both to the same cores (taskset) and alternate them over several
//! rounds: the machine's other work moves single runs by several percent.
use contract_tests::GAME;
use futures::executor::block_on;
use magpie_client::types::{AnalysisEvent, AnalysisRequest, SimParams, TablePolicy};
use magpie_client::{desktop_config, Engine};
use std::time::{Duration, Instant};

fn main() {
    let mut args = std::env::args().skip(1);
    let threads: u32 = args.next().map_or(1, |arg| arg.parse().unwrap());
    let rounds: u32 = args.next().map_or(3, |arg| arg.parse().unwrap());
    let repo = concat!(env!("CARGO_MANIFEST_DIR"), "/../..");
    let mut config = desktop_config(vec![format!("{repo}/data")]);
    config.engine_executable = Some(
        std::env::var("MAGPIE_CONTRACT_ENGINE")
            .unwrap_or_else(|_| format!("{repo}/api/target/release/contract-engine")),
    );
    config.budget.threads = threads;
    config.budget.wordmap = TablePolicy::Off;
    config.budget.census = false;
    config.budget.inference = false;
    let engine = block_on(Engine::connect(config)).expect("the engine starts");
    let record = block_on(engine.import_gcg(GAME, "CSW21", None)).unwrap();
    for _ in 0..rounds {
        let request = AnalysisRequest::Sim(SimParams {
            plies: 2,
            iterations: 30_000,
            num_plays: 15,
            seed: 3,
            rack: Some("DEIOSTU".into()),
            inference: Some(false),
            ..SimParams::default()
        });
        let started = Instant::now();
        let handle = engine.analyze(&record, 1, &request);
        let events = handle.events();
        let finished = loop {
            match block_on(events.recv()) {
                Ok(AnalysisEvent::Finished(result)) => break result,
                Ok(AnalysisEvent::Snapshot(_)) => {}
                Ok(other) => panic!("{other:?}"),
                Err(_) => panic!("the analysis ended without finishing"),
            }
        };
        let wall = started.elapsed();
        println!(
            "gui Iters: {} engine seconds: {:.2} wall: {:.2}",
            finished.snapshot.iterations,
            finished.snapshot.seconds,
            wall.as_secs_f64()
        );
        std::thread::sleep(Duration::from_millis(200));
    }
}
