//! The New game dialog: the game, the players and, against MAGPIE, the
//! clocks and how MAGPIE plays, with only the settings that apply shown.
//! What a choice shows or hides is always below it, and the dialog's top
//! stays put, so a button just clicked is still under the pointer.

use crate::components::dialogs::{
    challenge_rule_note, focus_after_dialog, BoardLayoutSelect, ChallengeRuleSelect,
};
use crate::components::settings::{sim_method_title, NumberInput};
use crate::game_analysis::{SimMethod, SimPlan};
use crate::play::{Seat, CHOOSER_PEG_MAX_BAG, MIN_CLOCK_MINUTES};
use crate::state::{AppState, TurnSearch};
use dioxus::prelude::*;

/// One choice of a few, as a row of buttons.
#[component]
fn Choices<T: Clone + PartialEq + 'static>(
    label: String,
    options: Vec<(T, &'static str)>,
    chosen: T,
    onchoose: EventHandler<T>,
) -> Element {
    rsx! {
        div { class: "segmented", role: "radiogroup", "aria-label": "{label}",
            for (option, name) in options {
                button {
                    key: "{name}",
                    r#type: "button",
                    role: "radio",
                    class: if option == chosen { "active" } else { "" },
                    "aria-checked": option == chosen,
                    onclick: move |_| onchoose.call(option.clone()),
                    "{name}"
                }
            }
        }
    }
}

#[component]
pub fn NewGameDialog() -> Element {
    let state = use_context::<AppState>();
    let mut settings = state.settings;
    let mut dialog = state.dialog;
    // The game before's players, swapped: who went second goes first. Put
    // back if the dialog closes without starting a game.
    let mut started = use_signal(|| false);
    let before = use_hook(move || {
        let before = settings.peek().players.clone();
        let last = state
            .record
            .peek()
            .as_ref()
            .map(|record| record.players.clone());
        if let Some([first, second]) = last {
            let same = |one: &str, other: &str| crate::state::same_player_names(one, other);
            let these_two = (same(&first, &before[0]) && same(&second, &before[1]))
                || (same(&first, &before[1]) && same(&second, &before[0]));
            if !settings.peek().against_magpie && these_two {
                settings.write().players = [second, first];
            }
        }
        before
    });
    use_drop(move || {
        if !*started.peek() {
            settings.write().players = before.clone();
        }
    });
    let current = settings.read().clone();
    let lexica = state.lexica.read().clone();
    // A game's players need different names; MAGPIE plays as MAGPIE.
    let (names_clash, names_problem) = if current.against_magpie {
        let name = current.players[0].trim();
        (
            crate::state::same_player_names(if name.is_empty() { "You" } else { name }, "MAGPIE"),
            tr!("MAGPIE is the computer's name: select another for yourself."),
        )
    } else {
        (
            crate::state::same_player_names(&current.players[0], &current.players[1]),
            tr!("The players need different names."),
        )
    };
    rsx! {
        h2 { if state.game_tabs.read().dialog_new_tab { {tr!("New game in a new tab")} } else { {tr!("New game")} } }
        form {
            class: "dialog-form",
            onmounted: move |_| {
                document::eval(concat!(include_str!("../../assets/new-game.js"), "\nholdNewGameDialog();"));
            },
            onsubmit: move |event| {
                event.prevent_default();
                started.set(true);
                dialog.set(None);
                let new_tab = state.game_tabs.peek().dialog_new_tab;
                state.new_game_in(new_tab);
            },
            label { class: "form-row",
                {tr!("Lexicon")}
                select {
                    onchange: move |event| settings.write().lexicon = event.value(),
                    crate::components::lexicons::LexiconOptions {
                        lexica: lexica.iter().map(|lexicon| lexicon.name.clone()).collect::<Vec<_>>(),
                        selected: current.lexicon.clone(),
                    }
                }
            }
            div { class: "form-row",
                {tr!("Board")}
                BoardLayoutSelect {}
            }
            label { class: "form-row", title: "{challenge_rule_note(&current, &current.lexicon)}",
                {tr!("Challenge rule")}
                ChallengeRuleSelect { lexicon: current.lexicon.clone() }
            }
            hr {}
            div { class: "form-row",
                {tr!("Opponent")}
                Choices {
                    label: tr!("Opponent"),
                    options: vec![(true, "MAGPIE"), (false, tr!("Another player"))],
                    chosen: current.against_magpie,
                    onchoose: move |magpie| settings.write().against_magpie = magpie,
                }
            }
            if current.against_magpie {
                label { class: "form-row",
                    {tr!("Your name")}
                    input {
                        value: "{current.players[0]}",
                        "aria-invalid": names_clash,
                        onmounted: focus_after_dialog,
                        oninput: move |event| settings.write().players[0] = event.value(),
                    }
                }
                div { class: "form-row",
                    // i18n: a label: whether you go first, second or at random.
                    {tr!("You go")}
                    Choices {
                        label: tr!("You go"),
                        options: vec![(Seat::First, trc!("you move", "First")), (Seat::Second, trc!("you move", "Second")), (Seat::Random, trc!("you move", "Random"))],
                        chosen: current.seat,
                        onchoose: move |seat| settings.write().seat = seat,
                    }
                }
                label { class: "check-row form-indent",
                    title: tr!("On, nothing says a play of yours is a phony, and MAGPIE decides whether to challenge it, knowing only the tiles you played. Off, the Moves tab marks your phonies and MAGPIE challenges every one."),
                    input {
                        r#type: "checkbox",
                        checked: current.magpie_hidden_phonies,
                        onchange: move |event| settings.write().magpie_hidden_phonies = event.checked(),
                    }
                    span { {tr!("Allow user phonies")} }
                }
                hr {}
                div { class: "form-row",
                    {tr!("Clocks")}
                    Choices {
                        label: tr!("Clocks"),
                        options: vec![(false, tr!("Untimed")), (true, tr!("Timed"))],
                        chosen: current.magpie_clock,
                        onchoose: move |timed| settings.write().magpie_clock = timed,
                    }
                }
                if current.magpie_clock {
                    ClockFields {}
                }
                div { class: "form-row",
                    span {
                        title: tr!("MAGPIE's sims always take the Simulation settings (plies, plays, inference, ...). This sets their method and, untimed, how long it searches."),
                        // i18n: a label, then a choice: "Same as Analysis settings" or "Custom settings".
                        {tr!("MAGPIE uses")}
                    }
                    Choices {
                        label: tr!("MAGPIE uses"),
                        options: vec![(false, tr!("Same as Analysis settings")), (true, tr!("Custom settings"))],
                        chosen: current.magpie_own_search,
                        onchoose: move |own| settings.write().magpie_own_search = own,
                    }
                }
                if current.magpie_own_search {
                    SearchFields {}
                } else {
                    p {
                        class: "muted form-indent",
                        title: tr!("Settings ▸ Analysis has these"),
                        "{search_note(&current.magpie_turn_search(), current.magpie_clock)}"
                    }
                }
            } else {
                label { class: "form-row",
                    // i18n: a label: the name of the player who goes first.
                    {tr!("Goes first")}
                    input {
                        value: "{current.players[0]}",
                        onmounted: focus_after_dialog,
                        oninput: move |event| settings.write().players[0] = event.value(),
                    }
                }
                label { class: "form-row",
                    // i18n: a label: the name of the player who goes second.
                    {tr!("Goes second")}
                    input { value: "{current.players[1]}", "aria-invalid": names_clash, oninput: move |event| settings.write().players[1] = event.value() }
                }
            }
            if names_clash {
                p { class: "error", role: "alert", "{names_problem}" }
            }
            div { class: "actions",
                button { r#type: "button", onclick: move |_| dialog.set(None), {tr!("Cancel")} }
                button {
                    class: "primary",
                    r#type: "submit",
                    disabled: names_clash,
                    // i18n: a button: start the new game.
                    {trc!("verb", "Start")}
                }
            }
        }
    }
}

/// The clocks' rules, those of Settings ▸ Analysis ▸ Playing against
/// MAGPIE, a sentence a row.
#[component]
fn ClockFields() -> Element {
    let mut settings = use_context::<AppState>().settings;
    let current = settings.read().clone();
    let penalty_title = if current.magpie_penalty_per_second {
        tr!("At the end of the game, a player over their time loses this many points for each second over")
    } else {
        tr!("At the end of the game, a player over their time loses this many points for each minute, or part of one, over")
    };
    rsx! {
        div { class: "form-panel form-indent", role: "group", "aria-label": tr!("Clocks"),
            // i18n: a sentence with boxes for its numbers: "Start with [25] min, plus [5] s a move".
            div { class: "form-sentence",
                span { class: "form-lead", {trc!("clocks", "Start with")} }
                NumberInput {
                    label: tr!("Start time in minutes"),
                    title: tr!("Each player's time on the clock at the start of the game: half a minute at the least. With MAGPIE starting with a different time, this is yours alone."),
                    value: current.human_start_minutes(),
                    min: MIN_CLOCK_MINUTES,
                    max: 600.0,
                    step: 0.5,
                    onchange: move |minutes: f64| settings.write().magpie_clock_minutes = minutes.max(MIN_CLOCK_MINUTES),
                }
                // i18n: between the boxes in "Start with [25] min, plus [5] s a move".
                {trc!("clocks", "min, plus")}
                NumberInput {
                    label: tr!("Increment in seconds"),
                    title: tr!("Seconds added after each move"),
                    value: current.magpie_increment as f64,
                    min: 0.0,
                    max: 600.0,
                    onchange: move |seconds: f64| settings.write().magpie_increment = seconds as u32,
                }
                // i18n: after the box in "plus [5] s a move": seconds for each move.
                {trc!("clocks", "s a move")}
            }
            label { class: "check-row",
                input {
                    r#type: "checkbox",
                    checked: current.magpie_clock_differs,
                    onchange: move |event| settings.write().set_clock_differs(event.checked()),
                }
                span { {tr!("MAGPIE starts with a different time")} }
            }
            if current.magpie_clock_differs {
                div { class: "form-sentence",
                    span { class: "form-lead", "MAGPIE" }
                    NumberInput {
                        label: tr!("MAGPIE's start time in minutes"),
                        title: tr!("MAGPIE's time on the clock at the start of the game: half a minute at the least. It doesn't change with yours, nor yours with it."),
                        value: current.magpie_start_minutes(),
                        min: MIN_CLOCK_MINUTES,
                        max: 600.0,
                        step: 0.5,
                        onchange: move |minutes: f64| settings.write().magpie_own_clock_minutes = Some(minutes.max(MIN_CLOCK_MINUTES)),
                    }
                    // i18n: minutes, after a number.
                    {trc!("clocks", "min")}
                }
            }
            // i18n: a sentence with boxes: "Overtime [10] points off each [minute]".
            div { class: "form-sentence",
                span { class: "form-lead", {trc!("clocks", "Overtime")} }
                NumberInput {
                    label: tr!("Overtime penalty in points"),
                    title: penalty_title,
                    value: current.magpie_overtime_penalty as f64,
                    min: 0.0,
                    max: 1000.0,
                    onchange: move |points: f64| settings.write().magpie_overtime_penalty = points as u32,
                }
                // i18n: between the boxes in "Overtime [10] points off each [minute]".
                {trc!("clocks", "points off each")}
                select {
                    "aria-label": tr!("Overtime penalty for each"),
                    title: tr!("For each minute over, or part of one, or for each second"),
                    onchange: move |event| settings.write().magpie_penalty_per_second = event.value() == "second",
                    option { value: "minute", selected: !current.magpie_penalty_per_second, {trc!("clocks", "minute")} }
                    option { value: "second", selected: current.magpie_penalty_per_second, {trc!("clocks", "second")} }
                }
            }
            // i18n: a sentence with a box: "Lose after [10] min over".
            div { class: "form-sentence",
                span { class: "form-lead", {trc!("clocks", "Lose after")} }
                NumberInput {
                    label: tr!("Minutes over that lose the game"),
                    title: tr!("A player this many minutes over their time loses the game there; with 0, a clock that reaches 0:00 loses"),
                    value: current.magpie_max_overtime as f64,
                    min: 0.0,
                    max: 600.0,
                    onchange: move |minutes: f64| settings.write().magpie_max_overtime = minutes as u32,
                }
                // i18n: after the box in "Lose after [10] min over".
                {trc!("clocks", "min over")}
            }
        }
    }
}

/// MAGPIE's custom settings: its sims' method and, untimed, its time for
/// each search. On clocks it budgets its time itself.
#[component]
fn SearchFields() -> Element {
    let mut settings = use_context::<AppState>().settings;
    let (search, timed) = {
        let settings = settings.read();
        (settings.magpie_search.clone(), settings.magpie_clock)
    };
    let method = search.method.early();
    // Whether MC or LAMC goes to RLAMC late: kept while RLAMC is chosen
    // throughout.
    let mut late = use_signal(|| search.method.turns_late());
    rsx! {
        div { class: "form-panel form-indent", role: "group", "aria-label": tr!("MAGPIE's custom settings"),
            div { class: "form-sentence",
                span { class: "form-lead", title: sim_method_title(), {tr!("Sim method")} }
                Choices {
                    label: tr!("Sim method"),
                    options: [SimMethod::Mc, SimMethod::Lamc, SimMethod::Rlamc].map(|method| (method, method.name())).to_vec(),
                    chosen: method,
                    onchoose: move |method| settings.write().magpie_search.method = SimPlan::of(method, late()),
                }
            }
            if method != SimMethod::Rlamc {
                div { class: "form-sentence",
                    label { class: "check-row",
                        title: tr!("Whether these sims use RLAMC late in the game"),
                        input {
                            r#type: "checkbox",
                            checked: search.method.turns_late(),
                            onchange: move |event| {
                                late.set(event.checked());
                                settings.write().magpie_search.method = SimPlan::of(method, event.checked());
                            },
                        }
                        // i18n: a sentence with a box: "RLAMC with [11] tiles or fewer in the bag".
                        span { {tr!("RLAMC with")} }
                    }
                    NumberInput {
                        label: tr!("The most tiles in the bag for RLAMC"),
                        title: tr!("The most tiles in the bag at which these sims use RLAMC"),
                        value: search.rlamc_bag as f64,
                        min: 0.0,
                        max: 100.0,
                        disabled: !search.method.turns_late(),
                        onchange: move |tiles: f64| settings.write().magpie_search.rlamc_bag = tiles as u32,
                    }
                    // i18n: after the box in "RLAMC with [11] tiles or fewer in the bag".
                    {tr!("tiles or fewer in the bag")}
                }
            }
            if timed {
                p { class: "muted", {tr!("Its time for each move comes from its clock.")} }
            } else {
                span { {tr!("Time for each move")} }
                div { class: "form-times",
                    if method != SimMethod::Rlamc {
                        SecondsField {
                            label: trc!("noun", "Sim"),
                            title: tr!("MAGPIE's time to sim each move, without RLAMC"),
                            value: search.sim_seconds,
                            min: 1,
                            max: 3600,
                            onchange: move |seconds| settings.write().magpie_search.sim_seconds = seconds,
                        }
                    }
                    if search.method.has_rlamc() {
                        SecondsField {
                            label: tr!("RLAMC sim"),
                            title: tr!("MAGPIE's time for a sim that uses RLAMC, which needs longer than MC or LAMC"),
                            value: search.rlamc_seconds,
                            min: 1,
                            max: 86400,
                            onchange: move |seconds| settings.write().magpie_search.rlamc_seconds = seconds,
                        }
                    }
                    SecondsField {
                        label: tr!("Pre-endgame"),
                        title: tr!("MAGPIE's time to solve a pre-endgame, which it does with {tiles} tiles or fewer in the bag", tiles = CHOOSER_PEG_MAX_BAG),
                        value: search.peg_seconds,
                        min: 1,
                        max: 86400,
                        onchange: move |seconds| settings.write().magpie_search.peg_seconds = seconds,
                    }
                    SecondsField {
                        label: tr!("Endgame"),
                        title: tr!("MAGPIE's time to solve an endgame; 0 means unlimited"),
                        value: search.endgame_seconds,
                        min: 0,
                        max: 86400,
                        onchange: move |seconds| settings.write().magpie_search.endgame_seconds = seconds,
                    }
                }
            }
        }
    }
}

/// A search's time in seconds, its name at the left.
#[component]
fn SecondsField(
    label: String,
    title: String,
    value: u64,
    min: u64,
    max: u64,
    onchange: EventHandler<u64>,
) -> Element {
    rsx! {
        div { class: "form-sentence",
            span { class: "form-time-name", title: "{title}", "{label}" }
            NumberInput {
                // i18n: a box's name, said aloud: {search} is "Sim", "Pre-endgame"…
                label: tr!("{search} seconds", search = label),
                title: title.clone(),
                value: value as f64,
                min: min as f64,
                max: max as f64,
                onchange: move |seconds: f64| onchange.call(seconds as u64),
            }
            // i18n: seconds, after a number.
            {trc!("unit", "s")}
        }
    }
}

/// How MAGPIE plays with `search`: its sims' method, and how long it takes,
/// which on clocks it budgets itself.
fn search_note(search: &TurnSearch, timed: bool) -> String {
    let method = search.method.early().name();
    let sims = if search.method.turns_late() {
        // i18n: {method} is MC or LAMC.
        trn!(
            "Sims with {method}, then RLAMC with {n} tile or fewer in the bag.",
            "Sims with {method}, then RLAMC with {n} tiles or fewer in the bag.",
            search.rlamc_bag,
            method
        )
    } else {
        // i18n: {method} is MC, LAMC or RLAMC.
        tr!("Sims with {method}.", method)
    };
    if timed {
        return format!(
            "{sims} {}",
            tr!("Its time for each move comes from its clock.")
        );
    }
    let rlamc = search.rlamc_seconds.max(1);
    let sim = match search.method {
        // i18n: s: seconds.
        SimPlan::Rlamc => tr!("{seconds} s a sim", seconds = rlamc),
        plan if plan.turns_late() => tr!(
            "{seconds} s a sim ({rlamc} s with RLAMC)",
            seconds = search.sim_seconds.max(1),
            rlamc
        ),
        _ => tr!("{seconds} s a sim", seconds = search.sim_seconds.max(1)),
    };
    let endgame = match search.endgame_seconds {
        0 => tr!("no limit on an endgame").to_string(),
        seconds => tr!("{seconds} s an endgame", seconds),
    };
    // i18n: {sims} is a sentence, "Sims with MC."; {sim} as "15 s a sim", {endgame} as "300 s an endgame" or "no limit on an endgame"; s: seconds.
    tr!(
        "{sims} {sim}, up to {seconds} s a pre-endgame and {endgame}.",
        sims,
        sim,
        seconds = search.peg_seconds.max(1),
        endgame
    )
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_note_says_how_magpie_plays() {
        let mut search = TurnSearch {
            sim_seconds: 15,
            method: SimPlan::McThenRlamc,
            rlamc_bag: 11,
            rlamc_seconds: 180,
            peg_seconds: 600,
            endgame_seconds: 300,
            ..TurnSearch::default()
        };
        assert_eq!(
            search_note(&search, false),
            "Sims with MC, then RLAMC with 11 tiles or fewer in the bag. 15 s a sim (180 s with RLAMC), up to 600 s a pre-endgame and 300 s an endgame."
        );
        // On clocks the seconds don't count, and the method still does.
        assert_eq!(
            search_note(&search, true),
            "Sims with MC, then RLAMC with 11 tiles or fewer in the bag. Its time for each move comes from its clock."
        );
        search.method = SimPlan::Rlamc;
        search.endgame_seconds = 0;
        assert_eq!(
            search_note(&search, false),
            "Sims with RLAMC. 180 s a sim, up to 600 s a pre-endgame and no limit on an endgame."
        );
        search.method = SimPlan::Lamc;
        assert!(search_note(&search, false).starts_with("Sims with LAMC. 15 s a sim, "));
    }
}
