//! The engine process the native contract tests start: what the desktop app
//! does in engine mode, and nothing else.
fn main() {
    magpie_client::run_engine_if_requested();
    eprintln!("start this only as an engine process");
    std::process::exit(2);
}
