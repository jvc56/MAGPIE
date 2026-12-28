//! GCG loading diagnostics (D18): each step of opening a game, with its
//! time, kept across runs, so a load that fails or hangs (a phone's file
//! chooser, a large file, the engine) can be reported with its log. The
//! Open dialog shows the log and copies it. Nothing leaves the device (D50).

use crate::state::AppState;
use dioxus::prelude::*;
use serde_json::Value;

/// Where the log is kept: under `logs/` on desktop (D45, D50).
const GCG_LOG: &str = "logs/gcg-diagnostics.json";
/// The entries kept, newest last.
const GCG_LOG_ENTRIES: usize = 150;
/// The longest entry kept, in characters.
const GCG_LOG_ENTRY_CHARS: usize = 2000;

/// A UTC time as ISO 8601, to the millisecond, from milliseconds since the
/// Unix epoch.
pub fn iso_time(epoch_ms: f64) -> String {
    let total_ms = epoch_ms.max(0.0) as i64;
    let days = total_ms.div_euclid(86_400_000);
    let day_ms = total_ms.rem_euclid(86_400_000);
    // Days to a civil date (Howard Hinnant's algorithm).
    let shifted = days + 719_468;
    let era = shifted.div_euclid(146_097);
    let day_of_era = shifted.rem_euclid(146_097);
    let year_of_era =
        (day_of_era - day_of_era / 1460 + day_of_era / 36_524 - day_of_era / 146_096) / 365;
    let day_of_year = day_of_era - (365 * year_of_era + year_of_era / 4 - year_of_era / 100);
    let month_index = (5 * day_of_year + 2) / 153;
    let day = day_of_year - (153 * month_index + 2) / 5 + 1;
    let month = if month_index < 10 {
        month_index + 3
    } else {
        month_index - 9
    };
    let year = year_of_era + era * 400 + i64::from(month <= 2);
    format!(
        "{year:04}-{month:02}-{day:02}T{:02}:{:02}:{:02}.{:03}Z",
        day_ms / 3_600_000,
        day_ms / 60_000 % 60,
        day_ms / 1000 % 60,
        day_ms % 1000
    )
}

/// The saved log, oldest first.
pub fn load_gcg_log() -> Vec<String> {
    crate::platform::load_text(GCG_LOG)
        .and_then(|text| serde_json::from_str::<Vec<String>>(&text).ok())
        .map(|mut entries| {
            let excess = entries.len().saturating_sub(GCG_LOG_ENTRIES);
            entries.drain(..excess);
            entries
        })
        .unwrap_or_default()
}

/// One entry: the time, the step, and its details as JSON.
fn entry(epoch_ms: f64, stage: &str, details: &Value) -> String {
    let details = if details.is_null() {
        "{}".to_string()
    } else {
        details.to_string()
    };
    format!("{} {stage} {details}", iso_time(epoch_ms))
        .chars()
        .take(GCG_LOG_ENTRY_CHARS)
        .collect()
}

impl AppState {
    /// Logs a step of opening a game, and saves the log at once, so that it
    /// survives the page or app being closed mid-load.
    pub fn log_gcg(mut self, stage: &str, details: Value) {
        let line = entry(crate::platform::now_ms(), stage, &details);
        let mut log = self.gcg_log.write();
        log.push(line);
        let excess = log.len().saturating_sub(GCG_LOG_ENTRIES);
        log.drain(..excess);
        if let Ok(text) = serde_json::to_string(&*log) {
            crate::platform::save_text(GCG_LOG, &text);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    #[test]
    fn writes_utc_times() {
        assert_eq!(iso_time(0.0), "1970-01-01T00:00:00.000Z");
        // 2026-12-07 13:45:06.789 UTC.
        assert_eq!(iso_time(1_796_651_106_789.0), "2026-12-07T13:45:06.789Z");
        assert_eq!(iso_time(951_782_400_000.0), "2000-02-29T00:00:00.000Z");
    }

    #[test]
    fn entries_are_one_bounded_line() {
        let line = entry(0.0, "load.start", &json!({"bytes": 12}));
        assert_eq!(line, "1970-01-01T00:00:00.000Z load.start {\"bytes\":12}");
        let long = entry(0.0, "load.failed", &json!({"message": "x".repeat(5000)}));
        assert_eq!(long.chars().count(), GCG_LOG_ENTRY_CHARS);
    }
}
