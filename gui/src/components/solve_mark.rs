//! The mark before an endgame line, or a pre-endgame play's draw: W, T or L
//! in the color of a win, tie or loss for the player to move, with how its
//! solve stands around the letter.

use dioxus::prelude::*;

/// How a line's solve stands.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum SolveState {
    /// The search may still change it.
    Solving,
    /// As `Solving`, with the search paused.
    Paused,
    /// The search ended before solving it.
    Stopped,
    /// Solved to the end of the game, or to the depth limit.
    Solved,
}

impl SolveState {
    /// Of a line of a solve that is `running`, or `paused` as it runs;
    /// `provisional` while it isn't solved.
    pub fn of(provisional: bool, running: bool, paused: bool) -> SolveState {
        match (provisional, running, paused) {
            (false, _, _) => SolveState::Solved,
            (true, false, _) => SolveState::Stopped,
            (true, true, true) => SolveState::Paused,
            (true, true, false) => SolveState::Solving,
        }
    }

    fn class(self) -> &'static str {
        match self {
            SolveState::Solving => "solving",
            SolveState::Paused => "paused",
            SolveState::Stopped => "stopped",
            SolveState::Solved => "solved",
        }
    }
}

/// The letters for a win, a tie and a loss.
pub fn result_letters() -> [&'static str; 3] {
    [
        // i18n: one letter, for a win (as in W–T–L).
        trc!("result letter", "W"),
        // i18n: one letter, for a tie (as in W–T–L).
        trc!("result letter", "T"),
        // i18n: one letter, for a loss (as in W–T–L).
        trc!("result letter", "L"),
    ]
}

/// Where the result a final spread gives stands in win, tie, loss.
fn result_index(spread: i32) -> usize {
    match spread {
        1.. => 0,
        0 => 1,
        _ => 2,
    }
}

/// The mark of a line ending with `spread` for the player to move; `about`
/// says what the state means, after the result, in its tooltip.
#[component]
pub fn SolveMark(spread: i32, state: SolveState, about: String) -> Element {
    let result = result_index(spread);
    let class = ["win", "tie", "loss"][result];
    let name = [
        trc!("result", "Win"),
        trc!("result", "Tie"),
        trc!("result", "Loss"),
    ][result];
    rsx! {
        span {
            class: "solve-mark {state.class()} {class}",
            role: "img",
            title: "{name}. {about}",
            "aria-label": "{name}. {about}",
            {result_letters()[result]}
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_spread_gives_the_result() {
        assert_eq!([12, 1, 0, -1, -12].map(result_index), [0, 0, 1, 2, 2]);
    }

    #[test]
    fn a_solved_line_stays_solved_while_the_others_are() {
        assert_eq!(SolveState::of(false, true, false), SolveState::Solved);
        assert_eq!(SolveState::of(false, true, true), SolveState::Solved);
        assert_eq!(SolveState::of(false, false, false), SolveState::Solved);
        assert_eq!(SolveState::of(true, true, false), SolveState::Solving);
        assert_eq!(SolveState::of(true, true, true), SolveState::Paused);
        assert_eq!(SolveState::of(true, false, false), SolveState::Stopped);
    }
}
