//! Default budgets per target (§5.1: budgets are engine config).

use magpie_types::{EngineBudget, EngineConfig, PoolShift, TablePolicy};

/// The desktop defaults: every core but one, the wordmap whenever it's
/// built, no rack info table (D13), census rollouts on (D41), and inference
/// (D34).
pub fn desktop_budget() -> EngineBudget {
    let cores = std::thread::available_parallelism().map_or(1, |cores| cores.get() as u32);
    EngineBudget {
        threads: cores.saturating_sub(1).max(1),
        wordmap: TablePolicy::On,
        rack_info_table: TablePolicy::Off,
        census: true,
        inference: true,
        opening_book: false,
        late_game_wordmap: true,
        pool_shift: PoolShift::Off,
    }
}

/// A desktop engine over the given data folders, searched in order.
pub fn desktop_config(data_paths: Vec<String>) -> EngineConfig {
    EngineConfig {
        budget: desktop_budget(),
        data_paths,
        engine_executable: None,
        web_root: None,
    }
}

/// What a browser says about its device, for [`web_budget`].
#[derive(Clone, Copy, Debug, Default)]
pub struct WebDevice {
    /// `navigator.hardwareConcurrency`.
    pub cores: u32,
    /// A phone or tablet, by user agent.
    pub mobile: bool,
    /// `navigator.deviceMemory` in GB, which iOS never reports.
    pub memory_gb: Option<f64>,
}

/// The web defaults (D29, as wasmentry/device-budget.mjs): a phone that
/// reports 4 GB or less, or no memory at all, gets 2 threads; other devices
/// up to 4, leaving a core free. No wordmap or rack info table, which don't
/// fit the browser's memory, and no census rollouts; inference stays on. A
/// word map the user turns on is set aside on phones for late-game searches
/// (D3, as wasmentry's searchWordMapSource does).
pub fn web_budget(device: WebDevice) -> EngineBudget {
    let cores = device.cores.max(1);
    let constrained = device.mobile && device.memory_gb.is_none_or(|memory| memory <= 4.0);
    let cap = if constrained { 2 } else { 4 };
    EngineBudget {
        threads: cores.saturating_sub(1).clamp(1, cap),
        wordmap: TablePolicy::Off,
        rack_info_table: TablePolicy::Off,
        census: false,
        inference: true,
        opening_book: false,
        late_game_wordmap: !device.mobile,
        pool_shift: PoolShift::Off,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn web_budget_tiers() {
        let s21 = WebDevice {
            cores: 8,
            mobile: true,
            memory_gb: Some(8.0),
        };
        assert_eq!(web_budget(s21).threads, 4);
        assert!(!web_budget(s21).late_game_wordmap);
        let iphone = WebDevice {
            cores: 6,
            mobile: true,
            memory_gb: None,
        };
        assert_eq!(web_budget(iphone).threads, 2);
        let laptop = WebDevice {
            cores: 2,
            mobile: false,
            memory_gb: None,
        };
        assert_eq!(web_budget(laptop).threads, 1);
        assert!(web_budget(laptop).late_game_wordmap);
        assert_eq!(web_budget(WebDevice::default()).threads, 1);
    }
}
