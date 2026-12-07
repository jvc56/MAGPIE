//! Default budgets per target (§5.1: budgets are engine config).

use magpie_types::{EngineBudget, EngineConfig, TablePolicy};

/// The desktop defaults: every core but one, the wordmap when it's built,
/// no rack info table (D13), census rollouts on (D41), and inference (D34).
pub fn desktop_budget() -> EngineBudget {
    let cores = std::thread::available_parallelism().map_or(1, |cores| cores.get() as u32);
    EngineBudget {
        threads: cores.saturating_sub(1).max(1),
        wordmap: TablePolicy::Auto,
        rack_info_table: TablePolicy::Off,
        census: true,
        inference: true,
    }
}

/// A desktop engine over the given data folders, searched in order.
pub fn desktop_config(data_paths: Vec<String>) -> EngineConfig {
    EngineConfig {
        budget: desktop_budget(),
        data_paths,
        engine_executable: None,
    }
}
