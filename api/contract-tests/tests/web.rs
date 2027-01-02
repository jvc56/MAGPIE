//! The contract suite against the web backend: the Emscripten engine in a
//! Web Worker, in a cross-origin isolated page, as the site runs it. Run by
//! wasm-bindgen-test in Chromium and Firefox through web-runner.sh, which
//! serves the built engine, the packaged data and testdata/ beside the test.
#![cfg(target_arch = "wasm32")]

use contract_tests::{self as suite, Platform};
use magpie_client::types::EngineConfig;
use magpie_client::Engine;
use std::sync::OnceLock;
use wasm_bindgen_futures::JsFuture;
use wasm_bindgen_test::{wasm_bindgen_test, wasm_bindgen_test_configure};
use web_sys::wasm_bindgen::{JsCast, JsValue};

wasm_bindgen_test_configure!(run_in_browser);

/// Waits on the page's event loop, which is where the worker's replies
/// arrive.
struct Browser;

impl Platform for Browser {
    fn now_ms(&self) -> f64 {
        js_sys::Date::now()
    }

    async fn sleep(&self, ms: u32) {
        let promise = js_sys::Promise::new(&mut |resolve, _| {
            web_sys::window()
                .expect("a window")
                .set_timeout_with_callback_and_timeout_and_arguments_0(&resolve, ms as i32)
                .expect("a timer");
        });
        JsFuture::from(promise).await.expect("the timer fires");
    }
}

/// wasm-bindgen-test runs a page's async tests at once; each holds this
/// while it runs, so only one engine worker (with its threads and memory)
/// exists at a time, as on the site.
fn one_at_a_time() -> &'static futures::lock::Mutex<()> {
    static TURN: OnceLock<futures::lock::Mutex<()>> = OnceLock::new();
    TURN.get_or_init(|| futures::lock::Mutex::new(()))
}

/// The engine as the site starts it, with the engine and data at the root.
async fn engine() -> Engine {
    let config = EngineConfig {
        budget: magpie_client::browser_budget(),
        data_paths: Vec::new(),
        engine_executable: None,
        web_root: Some("/".into()),
    };
    Engine::connect(config).await.expect("the engine starts")
}

/// testdata/gcgs/success.gcg, fetched from beside the test.
async fn success_gcg() -> String {
    let window = web_sys::window().expect("a window");
    let response: web_sys::Response =
        JsFuture::from(window.fetch_with_str("/testdata/gcgs/success.gcg"))
            .await
            .expect("the fixture fetches")
            .dyn_into()
            .expect("a response");
    assert!(
        response.ok(),
        "testdata/gcgs/success.gcg: {}",
        response.status()
    );
    let text: JsValue = JsFuture::from(response.text().expect("a body"))
        .await
        .expect("the body reads");
    text.as_string().expect("text")
}

#[wasm_bindgen_test]
async fn win_pct_is_looked_up() {
    let _turn = one_at_a_time().lock().await;
    suite::win_pct_is_looked_up(&engine().await).await;
}

#[wasm_bindgen_test]
async fn lexica_and_distribution() {
    let _turn = one_at_a_time().lock().await;
    suite::lexica_and_distribution(&engine().await).await;
}

#[wasm_bindgen_test]
async fn engine_and_header_say_what_they_play() {
    let _turn = one_at_a_time().lock().await;
    suite::engine_and_header_say_what_they_play(&engine().await).await;
}

#[wasm_bindgen_test]
async fn words_are_looked_up() {
    let _turn = one_at_a_time().lock().await;
    suite::words_are_looked_up(&engine().await).await;
}

#[wasm_bindgen_test]
async fn import_commit_and_generate() {
    let _turn = one_at_a_time().lock().await;
    suite::import_commit_and_generate(&engine().await).await;
}

#[wasm_bindgen_test]
async fn unknown_lexicon_is_typed() {
    let _turn = one_at_a_time().lock().await;
    suite::unknown_lexicon_is_typed(&engine().await).await;
}

#[wasm_bindgen_test]
async fn sim_finishes_and_stops() {
    let _turn = one_at_a_time().lock().await;
    suite::sim_finishes_and_stops(&engine().await, &Browser).await;
}

#[wasm_bindgen_test]
async fn sim_uses_edited_scores() {
    let _turn = one_at_a_time().lock().await;
    suite::sim_uses_edited_scores(&engine().await, &Browser).await;
}

#[wasm_bindgen_test]
async fn endgame_solves() {
    let _turn = one_at_a_time().lock().await;
    suite::endgame_solves(&engine().await, &Browser, &success_gcg().await).await;
}

#[wasm_bindgen_test]
async fn a_sim_takes_typed_plays() {
    let _turn = one_at_a_time().lock().await;
    suite::a_sim_takes_typed_plays(&engine().await, &Browser).await;
}

#[wasm_bindgen_test]
async fn review_keeps_the_played_move() {
    let _turn = one_at_a_time().lock().await;
    suite::review_keeps_the_played_move(&engine().await, &Browser, &success_gcg().await).await;
}

#[wasm_bindgen_test]
async fn pre_endgame_solves() {
    let _turn = one_at_a_time().lock().await;
    suite::pre_endgame_solves(&engine().await, &Browser, &success_gcg().await).await;
}

#[wasm_bindgen_test]
async fn inference_reads_the_last_play() {
    let _turn = one_at_a_time().lock().await;
    suite::inference_reads_the_last_play(&engine().await, &Browser, &success_gcg().await).await;
}

#[wasm_bindgen_test]
async fn play_chooser_reports_its_search() {
    let _turn = one_at_a_time().lock().await;
    suite::play_chooser_reports_its_search(&engine().await, &Browser, &success_gcg().await).await;
}

#[wasm_bindgen_test]
async fn live_game_plays_turns() {
    let _turn = one_at_a_time().lock().await;
    suite::live_game_plays_turns(&engine().await, &Browser).await;
}

#[wasm_bindgen_test]
async fn phonies_are_judged() {
    let _turn = one_at_a_time().lock().await;
    suite::phonies_are_judged(&engine().await, &Browser).await;
}

#[wasm_bindgen_test]
async fn share_links_round_trip() {
    let _turn = one_at_a_time().lock().await;
    suite::share_links_round_trip(&engine().await, &success_gcg().await).await;
}
