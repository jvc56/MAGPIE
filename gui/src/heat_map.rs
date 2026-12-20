//! The board's heat map of a sim play (PLAN.md Phase 4): how often the
//! sim's rollouts put a tile on each square at a ply after the play, from
//! the engine's heat maps (`Engine::heat_map`). It is shown when asked for,
//! from the settings under a sim's plays, for the play selected.

use crate::appearance::ColorSlot;
use crate::state::{AnalysisKind, AppState};
use dioxus::prelude::*;
use magpie_client::types::HeatMap;

/// How many of a finished sim's plays, best first, Analyze game keeps heat
/// maps for, and of how many turns, the latest kept.
pub const KEPT_HEAT_PLAYS: usize = 10;
const KEPT_HEAT_TURNS: usize = 48;

/// Heat maps of sims Analyze game finished, by the turn's analysis key and
/// the play: the engine keeps only its last sim's, so stepping back to a
/// turn shows them from here.
#[derive(Clone, Debug, Default)]
pub struct HeatCache {
    order: std::collections::VecDeque<String>,
    maps: std::collections::HashMap<String, std::collections::HashMap<String, HeatMap>>,
}

impl HeatCache {
    /// Keeps a turn's heat maps, forgetting the oldest turn's past
    /// `KEPT_HEAT_TURNS`.
    pub fn keep(&mut self, key: String, maps: std::collections::HashMap<String, HeatMap>) {
        self.order.retain(|each| *each != key);
        self.order.push_back(key.clone());
        self.maps.insert(key, maps);
        while self.order.len() > KEPT_HEAT_TURNS {
            if let Some(oldest) = self.order.pop_front() {
                self.maps.remove(&oldest);
            }
        }
    }

    pub fn get(&self, key: &str, play: &str) -> Option<&HeatMap> {
        self.maps.get(key)?.get(play)
    }
}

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

/// The least level, against the hottest square, a square shows heat at:
/// below it, the square is left as it is, so the board isn't speckled.
pub const HEAT_FLOOR: f64 = 0.04;

/// The sim play whose heat map the board would show: the play selected,
/// in a sim that kept heat maps, the engine's last (fetched from it) or
/// one Analyze game finished (from `AppState::heat_cache`).
fn wanted_play(state: &AppState) -> Option<(String, Option<HeatMap>)> {
    if !state.settings.read().show_heat_map || state.sim.read().kind != AnalysisKind::Sim {
        return None;
    }
    let choice = state.selected_choice()?;
    choice.win_pct?;
    let here = state.analysis_key(&crate::review::slot(
        AnalysisKind::Sim,
        &state.settings.read(),
    ))?;
    if state.heat_source.read().as_deref() == Some(here.as_str()) {
        return Some((choice.mv.ucgi, None));
    }
    let kept = state
        .heat_cache
        .read()
        .get(&here, &choice.mv.ucgi)
        .cloned()?;
    Some((choice.mv.ucgi, Some(kept)))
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
            let Some(((play, kept), ..)) = wanted else {
                if heat_map.peek().is_some() {
                    heat_map.set(None);
                }
                return;
            };
            if let Some(kept) = kept {
                heat_map.set(Some((play, kept)));
                return;
            }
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
        Some(tr!(
            "Heat maps are off for new sims (Settings ▸ Simulation)."
        ))
    } else if selected.is_none() {
        None
    } else if map.is_none() {
        Some(tr!(
            "No heat map for this play: sim again to see the heat map."
        ))
    } else {
        None
    };
    let (low, high) = crate::appearance::heat_ends(&settings.read().colors);
    let ramp = (0..=4)
        .map(|stop| crate::appearance::heat_ramp(&low, &high, f64::from(stop) / 4.0))
        .collect::<Vec<_>>()
        .join(", ");
    let custom = ColorSlot::HEAT
        .iter()
        .any(|slot| settings.read().colors.contains_key(slot.key()));
    let mut open = use_signal(|| false);
    let expanded = *open.read();
    rsx! {
        span { class: "pill-group",
            crate::components::settings::PillToggle {
                label: tr!("Heat map"),
                on: shown,
                title: tr!("Mark each square with how often the sim's rollouts after the selected play put a tile there, at one ply"),
                onclick: move |_| {
                    let on = settings.read().show_heat_map;
                    settings.write().show_heat_map = !on;
                    if on {
                        open.set(false);
                    }
                },
            }
            button {
                class: if shown { "pill-caret on" } else { "pill-caret" },
                r#type: "button",
                "aria-label": tr!("Heat map settings"),
                "aria-expanded": expanded,
                title: tr!("The heat map's ply, whether it counts only bingos, and its colors"),
                onclick: move |_| {
                    if !*open.read() {
                        settings.write().show_heat_map = true;
                    }
                    let now = *open.read();
                    open.set(!now);
                },
                svg { view_box: "0 0 24 24", "aria-hidden": "true",
                    path { d: if expanded { "M6 15l6-6 6 6" } else { "M6 9l6 6 6-6" } }
                }
            }
        }
        if expanded && shown {
            div {
                class: "chip-popover",
                role: "group",
                "aria-label": tr!("Heat map settings"),
                onkeydown: move |event| {
                    if event.key() == Key::Escape {
                        event.stop_propagation();
                        open.set(false);
                    }
                },
                div { class: "popover-row",
                    span { class: "muted small", {tr!("Ply")} }
                    crate::components::settings::ValueChip {
                        name: tr!("Heat map ply"),
                        title: tr!("The ply after the play for the heat map: 1, the reply; 2, the player's next turn; and so on"),
                        value: f64::from(ply),
                        unit: ("", ""),
                        min: 1.0,
                        max: 10.0,
                        onset: move |value: f64| settings.write().heat_ply = value as u32,
                    }
                    label { class: "setting-check", title: tr!("Count only the bingos played at this ply, not every move"),
                        input {
                            r#type: "checkbox",
                            checked: view.bingo,
                            onchange: move |event| settings.write().heat_bingos = event.checked(),
                        }
                        {tr!("Bingos only")}
                    }
                }
                // The ramp, from its low color to its high, each end a
                // picker; under it, what the hottest square's share is.
                div { class: "popover-row",
                    span { class: "muted small", {tr!("Colors")} }
                    for (slot, end) in [(ColorSlot::HeatLow, low.clone()), (ColorSlot::HeatHigh, high.clone())] {
                        input {
                            key: "{slot.key()}",
                            r#type: "color",
                            class: "heat-end",
                            "aria-label": "{slot.label()}",
                            title: "{slot.about()}",
                            value: "{end}",
                            oninput: move |event| {
                                settings.write().colors.insert(slot.key().to_string(), event.value());
                            },
                        }
                        if slot == ColorSlot::HeatLow {
                            span {
                                class: "heat-legend",
                                title: tr!("Squares that the rollouts put tiles on, colored by frequency"),
                                style: "background: linear-gradient(90deg, {ramp});",
                            }
                        }
                    }
                    button {
                        r#type: "button",
                        class: "small",
                        disabled: !custom,
                        title: tr!("The heat map's colors back to olive yellow and red"),
                        onclick: move |_| {
                            let mut current = settings.write();
                            for slot in ColorSlot::HEAT {
                                current.colors.remove(slot.key());
                            }
                        },
                        // i18n: a button: the colors back to the defaults.
                        {tr!("Default")}
                    }
                }
                if let Some(hottest) = hottest {
                    span {
                        class: "muted small",
                        title: tr!("The share of the rollouts whose move at this ply put a tile on a square"),
                        // i18n: {share} and {floor} are percentages, "45%"; {ply} counts the plies after the play, 1 being the reply.
                        {tr!(
                            "The hottest square: {share} of rollouts at ply {ply}. Squares under {floor} of it are left plain.",
                            share = crate::i18n::percent(&format!("{:.0}", hottest * 100.0)),
                            ply,
                            floor = crate::i18n::percent(&format!("{:.0}", HEAT_FLOOR * 100.0))
                        )}
                    }
                }
                if let Some(note) = note {
                    span { class: "muted small", "{note}" }
                }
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
    }
}
