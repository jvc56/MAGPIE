//! The board's heat map of a sim play (PLAN.md Phase 4): how often the
//! sim's rollouts put a tile on each square at a ply after the play, from
//! the engine's heat maps (`Engine::heat_map`). It is shown when asked for,
//! from the settings under a sim's plays, for the play selected.

use crate::state::{AnalysisKind, AppState};
use dioxus::prelude::*;
use magpie_client::types::HeatMap;

/// Which of a play's heat maps the board shows: the ply after the play (0,
/// the reply) and whether it counts only bingos.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct HeatView {
    pub ply: usize,
    pub bingo: bool,
}

/// A square's share of the heat map shown: its count over the ply's moves,
/// and its level against the board's hottest square, from 0 to 1.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Heat {
    pub share: f64,
    pub level: f64,
}

/// The heat of each square, row by row, for `view`; `None` when the map
/// has no such ply.
pub fn heat_levels(map: &HeatMap, view: HeatView) -> Option<Vec<Heat>> {
    let ply = map.plies.get(view.ply)?;
    let counts = if view.bingo { &ply.bingo } else { &ply.all };
    let hottest = counts.iter().copied().max().unwrap_or(0).max(1) as f64;
    // Out of the moves the ply counted: not every rollout counts its plies.
    let rollouts = ply.moves.max(1) as f64;
    Some(
        counts
            .iter()
            .map(|&count| Heat {
                share: count as f64 / rollouts,
                level: count as f64 / hottest,
            })
            .collect(),
    )
}

/// The tint of a square at `level`: clear at 0, then stronger to the
/// hottest; bingos in another hue.
pub fn heat_color(level: f64, bingo: bool) -> String {
    let alpha = if level <= 0.0 {
        0.0
    } else {
        0.15 + 0.65 * level.min(1.0)
    };
    let (red, green, blue) = if bingo { (176, 64, 255) } else { (255, 96, 32) };
    format!("rgba({red}, {green}, {blue}, {alpha:.2})")
}

/// The sim play whose heat map the board would show: the play selected,
/// in a sim, the engine's last, that kept heat maps.
fn wanted_play(state: &AppState) -> Option<String> {
    if !state.settings.read().show_heat_map || state.sim.read().kind != AnalysisKind::Sim {
        return None;
    }
    let choice = state.selected_choice()?;
    choice.win_pct?;
    let source = state.heat_source.read().clone()?;
    let here = state.analysis_key(&crate::review::slot(
        AnalysisKind::Sim,
        &state.settings.read(),
    ))?;
    (source == here).then_some(choice.mv.ucgi)
}

/// Keeps `AppState::heat_map` the selected sim play's, fetched again as the
/// sim goes on. Draws nothing.
#[component]
pub fn HeatMapFetcher() -> Element {
    let state = use_context::<AppState>();
    let wanted = use_memo(move || {
        let play = wanted_play(&state)?;
        let sim = state.sim.read();
        Some((play, sim.iterations, sim.running))
    });
    let _fetch = use_resource(move || {
        let wanted = wanted();
        let engine = state.engine.peek().clone();
        let mut heat_map = state.heat_map;
        async move {
            let Some((play, ..)) = wanted else {
                if heat_map.peek().is_some() {
                    heat_map.set(None);
                }
                return;
            };
            let Some(engine) = engine else { return };
            let map = engine.heat_map(&play).await.ok().flatten();
            heat_map.set(map.map(|map| (play, map)));
        }
    });
    rsx! {}
}

/// The heat map's controls, under a sim's plays with its other settings:
/// on or off, then which ply after the play (1, the reply), bingos only,
/// and its scale.
#[component]
pub fn HeatMapChips() -> Element {
    let state = use_context::<AppState>();
    let mut settings = state.settings;
    let shown = settings.read().show_heat_map;
    let kept = settings.read().sim_heat_map;
    let view = settings.read().heat_view();
    let ply = settings.read().heat_ply;
    let selected = state
        .selected_choice()
        .filter(|choice| choice.win_pct.is_some());
    let map = state
        .heat_map
        .read()
        .clone()
        .filter(|(play, _)| {
            selected
                .as_ref()
                .is_some_and(|choice| choice.mv.ucgi == *play)
        })
        .map(|(_, map)| map);
    let hottest = map
        .as_ref()
        .and_then(|map| {
            let ply = view.ply.min(map.plies.len().saturating_sub(1));
            heat_levels(map, HeatView { ply, ..view })
        })
        .map(|heat| heat.iter().map(|heat| heat.share).fold(0.0, f64::max));
    let note = if !shown {
        None
    } else if !kept {
        Some("Heat maps are off for new sims (Settings ▸ Simulation).")
    } else if selected.is_none() {
        Some("Select a play to see where the replies go.")
    } else if map.is_none() {
        Some("No heat map for this play: sim again to see one.")
    } else {
        None
    };
    rsx! {
        button {
            class: "toggle-switch",
            r#type: "button",
            role: "switch",
            "aria-checked": shown,
            title: "Tint each square by how often the sim's rollouts after the selected play put a tile there",
            onclick: move |_| {
                let on = settings.read().show_heat_map;
                settings.write().show_heat_map = !on;
            },
            "Heat map"
            span { class: "switch-track", "aria-hidden": "true",
                span { class: "switch-knob" }
            }
        }
        if shown {
            crate::components::settings::SettingField {
                field: crate::components::settings::Field::HeatPly,
                value: u64::from(ply),
                onset: move |value| crate::components::settings::Field::HeatPly.set(&mut settings.write(), value),
            }
            label { class: "setting-check", title: "Count only the rollouts' bingos",
                input {
                    r#type: "checkbox",
                    checked: view.bingo,
                    onchange: move |event| settings.write().heat_bingos = event.checked(),
                }
                "Bingos"
            }
            if let Some(hottest) = hottest {
                span {
                    class: "heat-legend muted small",
                    title: "The share of the rollouts that put a tile on a square",
                    span { "0%" }
                    span {
                        class: "heat-scale",
                        style: "background: linear-gradient(to right, {heat_color(0.01, view.bingo)}, {heat_color(1.0, view.bingo)});",
                    }
                    span { "{hottest * 100.0:.0}%" }
                }
            }
            if let Some(note) = note {
                span { class: "muted small", "{note}" }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use magpie_client::types::HeatMapPly;

    #[test]
    fn levels_scale_to_the_hottest_square() {
        let map = HeatMap {
            dim: 2,
            rollouts: 10,
            plies: vec![HeatMapPly {
                moves: 10,
                all: vec![0, 5, 2, 1],
                bingo: vec![0, 1, 0, 0],
            }],
        };
        let heat = heat_levels(&map, HeatView::default()).unwrap();
        assert_eq!(
            heat[1],
            Heat {
                share: 0.5,
                level: 1.0
            }
        );
        assert_eq!(heat[2].level, 0.4);
        assert_eq!(heat[0].level, 0.0);
        let bingos = heat_levels(
            &map,
            HeatView {
                ply: 0,
                bingo: true,
            },
        )
        .unwrap();
        assert_eq!(bingos[1].level, 1.0);
        assert!(heat_levels(
            &map,
            HeatView {
                ply: 1,
                bingo: false
            }
        )
        .is_none());
        assert_eq!(heat_color(0.0, false), "rgba(255, 96, 32, 0.00)");
    }
}
