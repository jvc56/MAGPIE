//! MAGPIE's desktop and web app (MAGPIE_GUI_PLAN.md). No `cfg` here or
//! anywhere in `src/` outside `platform/` (§2, rule 2).

// First, so every module has its macros (tr!, trc!, trn!, n!).
#[macro_use]
mod i18n;
mod annotation;
mod app;
mod appearance;
mod belief;
mod board_layouts;
mod bonus;
mod carry_chart;
mod challenge_cost;
mod components;
mod continuation;
mod contribute;
mod definitions;
mod diagnostics;
mod editor;
mod entry;
mod find_games;
mod folder_run;
mod game_analysis;
mod game_preview;
mod game_tabs;
mod heat_map;
mod layout;
mod lexicons;
mod lifecycle;
mod live;
mod menus;
mod move_filter;
mod notation;
mod notes;
mod output_format;
mod overtime;
mod peg_table;
mod persist;
mod platform;
mod play;
mod play_columns;
mod report;
mod review;
mod score_edit;
mod selection;
mod share;
mod shortcuts;
mod state;
mod tabs;
mod threats;
mod toasts;
mod undo;
mod update;
mod win_graph;
mod words;

fn main() {
    // The desktop engine runs in a copy of this executable (D24); in that
    // copy this never returns.
    magpie_client::run_engine_if_requested();
    platform::launch(app::App);
}
