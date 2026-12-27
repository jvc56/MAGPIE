//! MAGPIE against itself through the app's interface to the engine, on real
//! clocks, to see that no side runs over and how it chose each play:
//!
//!   cargo run --release -p contract-tests --example choose_games -- \
//!     MINUTES INCREMENT THREADS SEED GAMES [LEXICON [DATA_FOLDER...]]
//!
//! Each turn is asked for as the app asks for MAGPIE's, by one engine a
//! game, and the clocks count everything, as the app's do: starting the
//! search, the engine's messages and loading the lexicon. The repository's
//! data comes first, then each DATA_FOLDER (an opening book or a belief
//! network). A line a turn, then a line a game with what each side had left.
//! It exits with a failure if a side ran over.
use futures::executor::block_on;
use magpie_client::types::{
    AnalysisEvent, AnalysisRequest, ChallengeRule, ChooseClock, ChooseParams, EngineOptions,
    GameAction,
};
use magpie_client::{desktop_config, Engine};
use std::time::Instant;

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let number = |at: usize| -> f64 { args[at].parse().expect("a number") };
    let (minutes, increment) = (number(0), number(1) as u64);
    let (threads, seed, games) = (number(2) as u32, number(3) as u32, number(4) as u32);
    let lexicon = args.get(5).map_or("CSW24", String::as_str);
    let repo = concat!(env!("CARGO_MANIFEST_DIR"), "/../..");
    let mut folders = vec![format!("{repo}/data")];
    folders.extend(args.iter().skip(6).cloned());
    let total = minutes * 60.0;
    let mut overran = false;
    for game_seed in seed..seed + games {
        let mut config = desktop_config(folders.clone());
        config.engine_executable = Some(
            std::env::var("MAGPIE_CONTRACT_ENGINE")
                .unwrap_or_else(|_| format!("{repo}/api/target/release/contract-engine")),
        );
        config.budget.threads = threads;
        config.budget.opening_book = true;
        let engine = block_on(Engine::connect(config)).expect("the engine starts");
        let record = block_on(engine.new_game(lexicon, ["One", "Two"])).unwrap();
        let deal = GameAction::Deal {
            first: 0,
            seed: game_seed,
        };
        let mut record = block_on(engine.apply(&record, &deal)).unwrap().record;
        let mut left = [total; 2];
        let mut least = total;
        while !record.ended {
            let at = record.event_count();
            let position = record.position(at).unwrap();
            let player = position.on_turn;
            let racks = position.racks[0].len() + position.racks[1].len();
            let bag = 100 - position.board_letters().count() - racks;
            let started = Instant::now();
            let clock_total = total.max(left[player]);
            // As the app does: a little less than it has, but never none.
            let told = match left[player] {
                left if left > 0.0 => (left - 1.0).max(left / 2.0),
                left => left,
            };
            let request = AnalysisRequest::Choose(ChooseParams {
                seconds: 15,
                clock: Some(ChooseClock {
                    used: clock_total - told,
                    total: clock_total,
                    increment,
                }),
                rack: Some(position.racks[player].concat()),
                options: ["pcrlamc", "pcinfer", "pcbelief", "pcbook"]
                    .map(|name| (name.to_string(), "auto".to_string()))
                    .into_iter()
                    .collect::<EngineOptions>(),
                ..ChooseParams::default()
            });
            let handle = engine.analyze(&record, at, &request);
            let events = handle.events();
            let chosen = loop {
                match block_on(events.recv()) {
                    Ok(AnalysisEvent::Finished(result)) => break result.snapshot.chosen,
                    Ok(AnalysisEvent::Snapshot(_)) => {}
                    other => panic!("game {game_seed} turn {at}: {other:?}"),
                }
            }
            .expect("a chosen play");
            let used = started.elapsed().as_secs_f64();
            left[player] -= used;
            least = least.min(left[player]);
            println!(
                "TURN game={game_seed} turn={at} player={player} bag={bag} used={used:.2} \
                 budget={:.2} left={:.2} move={:?} {:?}",
                chosen.budget,
                left[player],
                chosen.mv.text,
                chosen.report
            );
            left[player] += increment as f64;
            let play = GameAction::LiveMove {
                player,
                mv: chosen.mv.ucgi.clone(),
                rule: ChallengeRule::Single,
                seed: game_seed.wrapping_mul(1000).wrapping_add(at as u32),
                unchallenged: false,
            };
            record = block_on(engine.apply(&record, &play)).unwrap().record;
        }
        let scores = record.position(record.event_count()).unwrap().scores;
        println!(
            "GAME game={game_seed} turns={} scores={scores:?} left={:.1}/{:.1} least={least:.2}",
            record.event_count(),
            left[0],
            left[1]
        );
        overran |= least < 0.0;
    }
    std::process::exit(i32::from(overran));
}
