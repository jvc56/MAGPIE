//! Game analysis (Analyze game): every turn with a recorded move and rack
//! analyzed in order, each at its own position so the view stays where the
//! user leaves it, and each turn's move graded against the best. While the
//! turn shown is the one being analyzed, its sim, pre-endgame or endgame
//! shows in the Engine panel as it runs; with the Engine panel beside the
//! history, the board goes to each turn as its analysis starts, unless the
//! user has gone to another. The
//! analysis of a turn is kept as the turn's own (review.rs), so its grade
//! comes back after a restart. The grades' thresholds are the engine's
//! (`src/impl/analyze.c`, `compute_mistake_size`), with best, strong and
//! brilliant added.

use crate::review::{analysis_slot, peg_spread_key, SavedAnalysis, SPOILERS_HIDDEN};
use crate::state::{snapshot_choices, AnalysisKind, AppState, Choice, SimStatus};
use crate::tabs::EngineTab;
use dioxus::core::spawn_forever;
use dioxus::prelude::*;
use magpie_client::types::{
    move_key, AnalysisEvent, AnalysisRequest, EndgameParams, GameRecord, Inference, MoveKey,
    PegParams, SimAdjustment, SimParams,
};
use magpie_client::AnalysisHandle;
use serde::{Deserialize, Serialize};

/// What marks Analyze game's key for a phony that stayed on, analyzed as
/// challenged off.
const PHONY_OFF: &str = "phony-off|";

/// Whether Analyze game takes `analysis`, kept for a turn whose move played
/// is `played`, rather than searching the turn: always its own; the
/// turn's own when `reuses` (Settings ▸ Analysis) and it values the move
/// played, so that it can grade it.
fn takes_kept(analysis: &SavedAnalysis, reuses: bool, played: &MoveKey) -> bool {
    if !analysis.own {
        return true;
    }
    let rules = GradeRules {
        spread: 0,
        bag: 0,
        endgame_spread: true,
        sized: true,
        phony: false,
    };
    reuses && grade_turn(&analysis.choices, played, rules).is_some()
}

/// The keys the turn's own analyses are kept under that Analyze game can
/// take for `key`, its own, best first, and whether each must have run to
/// its end: one run with spoilers hidden, and a pre-endgame solve for
/// spreads, which ranks by win % too. That solve can start by itself on
/// going to the turn, and one left unfinished has most plays unsolved.
fn own_analysis_keys(key: &str) -> Vec<(String, bool)> {
    let mut keys = vec![(format!("{key}{SPOILERS_HIDDEN}"), false)];
    if let Some(spread) = peg_spread_key(key) {
        keys.push((spread.clone(), true));
        keys.push((format!("{spread}{SPOILERS_HIDDEN}"), true));
    }
    keys
}

/// Whether the analysis ran to its end, its time limit included, rather
/// than being stopped.
fn ran_to_its_end(status: &SimStatus) -> bool {
    status
        .ended
        .as_ref()
        .is_some_and(|ended| ended.ends_with("finished"))
}

/// Macondo's mistake scale (domino14/macondo, gameanalysis), as the
/// engine's analyze grades (analyze.c, compute_mistake_size): win % lost
/// under which a move is optimal, and up to which it is an inaccuracy and
/// a mistake; more is a blunder.
const WIN_OPTIMAL: f64 = 0.25;
const WIN_SMALL: f64 = 3.0;
const WIN_MEDIUM: f64 = 7.0;
/// A game is decided with more than DECIDED_BAG - 1 tiles in the bag and the
/// best play's win chance within DECIDED_WIN of 0 or 100: equity lost grades
/// the move instead, in points. Under EQUITY_OPTIMAL is the sim's noise.
const DECIDED_BAG: u32 = 8;
const DECIDED_WIN: f64 = 0.5;
const EQUITY_OPTIMAL: f64 = 1.0;
/// The equity a percent of win chance is worth, where a move kept more
/// equity than the best but less win %: analyze.c's
/// WPL_TO_EQL_CONVERSION_FACTOR, for adjusted equity lost.
const WIN_TO_EQUITY: f64 = 2.26;
const EQUITY_SMALL: f64 = 15.0;
const EQUITY_MEDIUM: f64 = 30.0;
/// How far behind the best play by plain static equity (no PAT or dynamic
/// leaves) a play graded optimal (the sim's best or not) must be to be
/// great (!) and brilliant (!!), in points.
const GREAT_GAP: f64 = 10.0;
const BRILLIANT_GAP: f64 = 20.0;
/// The most tiles in the bag the pre-endgame solver takes over every
/// play.
pub const PEG_MAX_BAG: u32 = 4;
/// The most tiles in the bag it takes at all: up to a rack's worth, it
/// solves only the plays that leave few enough (the engine's peg.h).
pub const PEG_MAX_SOLVE_BAG: u32 = 7;

/// How a sim works: Monte Carlo, simming the best plays by static equity
/// with rollouts that make the top static play; LAMC, which searches every
/// play for the ones to sim (-lamc); or RLAMC, recursive LAMC, whose
/// rollouts choose their plays by such searches too (-lamc and -rlamc:
/// docs/RLAMC.md).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum SimMethod {
    #[default]
    Mc,
    Lamc,
    Rlamc,
}

impl SimMethod {
    pub const ALL: [SimMethod; 3] = [SimMethod::Mc, SimMethod::Lamc, SimMethod::Rlamc];

    /// Its name, and its value in a select.
    pub fn name(self) -> &'static str {
        match self {
            SimMethod::Mc => "MC",
            SimMethod::Lamc => "LAMC",
            SimMethod::Rlamc => "RLAMC",
        }
    }

    pub fn from_name(name: &str) -> Option<SimMethod> {
        SimMethod::ALL
            .into_iter()
            .find(|method| method.name() == name)
    }
}

/// The methods the settings give sims through a game: the default (`early`),
/// and the one that takes its place late, with a setting's number of tiles
/// in the bag or fewer. Saved as "mc" when both are the same, or
/// "mcThenRlamc".
#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(into = "String", try_from = "String")]
pub struct SimPlan {
    pub early: SimMethod,
    pub late: SimMethod,
}

impl Default for SimPlan {
    fn default() -> SimPlan {
        SimPlan::MC_THEN_RLAMC
    }
}

impl SimPlan {
    pub const MC: SimPlan = SimPlan::throughout(SimMethod::Mc);
    pub const RLAMC: SimPlan = SimPlan::throughout(SimMethod::Rlamc);
    pub const MC_THEN_RLAMC: SimPlan = SimPlan {
        early: SimMethod::Mc,
        late: SimMethod::Rlamc,
    };

    pub const fn throughout(method: SimMethod) -> SimPlan {
        SimPlan {
            early: method,
            late: method,
        }
    }

    /// Whether the late game has a method of its own.
    pub fn changes(self) -> bool {
        self.early != self.late
    }

    /// Whether any of its sims use RLAMC.
    pub fn has_rlamc(self) -> bool {
        self.early == SimMethod::Rlamc || self.late == SimMethod::Rlamc
    }

    /// How a report's settings name it: plain Monte Carlo is "Off", as it
    /// was before LAMC was a choice, so that a report made then still counts.
    pub fn key(self) -> String {
        match (self.early, self.late) {
            (SimMethod::Mc, SimMethod::Mc) => "Off".to_string(),
            (early, late) if early == late => early.name().to_string(),
            (early, late) => format!("{} then {}", early.name(), late.name()),
        }
    }

    /// The method of a sim with `bag` tiles in the bag, with `late` the
    /// most a late game has.
    pub fn at(self, bag: u32, late: u32) -> SimMethod {
        if bag <= late {
            self.late
        } else {
            self.early
        }
    }

    /// The same, with LAMC where it had Monte Carlo.
    pub fn with_lamc(self) -> SimPlan {
        let with_lamc = |method| match method {
            SimMethod::Mc => SimMethod::Lamc,
            other => other,
        };
        SimPlan {
            early: with_lamc(self.early),
            late: with_lamc(self.late),
        }
    }
}

/// A method picked for the user's sims in place of the one the settings
/// give: it lasts until they give another, as when the bag gets down to the
/// late method's size, or a setting changes.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct PickedMethod {
    pub method: SimMethod,
    /// The method the settings gave when it was picked.
    pub over: SimMethod,
}

impl From<SimPlan> for String {
    fn from(plan: SimPlan) -> String {
        let early = plan.early.name().to_lowercase();
        if plan.changes() {
            let late = plan.late.name().to_lowercase();
            format!("{early}Then{}{}", late[..1].to_uppercase(), &late[1..])
        } else {
            early
        }
    }
}

impl TryFrom<String> for SimPlan {
    type Error = String;

    /// Reads the names from before too: RLAMC was off, late in the game or
    /// always, with LAMC a switch of its own (Settings::upgraded).
    fn try_from(saved: String) -> Result<SimPlan, String> {
        let method = |name: &str| SimMethod::from_name(&name.to_uppercase());
        match saved.as_str() {
            "off" => return Ok(SimPlan::MC),
            "always" => return Ok(SimPlan::RLAMC),
            "late" => return Ok(SimPlan::MC_THEN_RLAMC),
            _ => {}
        }
        let plan = match saved.split_once("Then") {
            Some((early, late)) => method(early)
                .zip(method(late))
                .map(|(early, late)| SimPlan { early, late }),
            None => method(&saved).map(SimPlan::throughout),
        };
        plan.ok_or_else(|| format!("no sim method {saved}"))
    }
}

/// A turn to search (`search_request`): its kind, the tiles in the bag,
/// whether the last move left anything to infer
/// (`GameRecord::infers_before`), the rack on turn, the move played there
/// (to grade), how the sim plays a play challenged off, and the sim's seed.
pub(crate) struct TurnSearchOf {
    pub kind: AnalysisKind,
    pub bag: u32,
    pub inferable: bool,
    pub rack: Option<String>,
    pub played: Option<String>,
    pub adjustments: Vec<SimAdjustment>,
    pub seed: u64,
}

/// The search of a turn as `search` says, Analyze game's or MAGPIE's: an
/// endgame, a pre-endgame solve, or a sim with the Simulation settings,
/// by the method `search` has for the bag (RLAMC with its own longer time), and
/// inference unless the bag is empty or there is nothing to infer.
pub(crate) fn search_request(
    settings: &crate::state::Settings,
    search: &crate::state::TurnSearch,
    turn: TurnSearchOf,
) -> AnalysisRequest {
    let TurnSearchOf {
        kind,
        bag,
        inferable,
        rack,
        played,
        adjustments,
        seed,
    } = turn;
    let mut settings = settings.clone();
    settings.use_method(search.method_at(bag));
    let seconds = search.seconds(kind, bag);
    match kind {
        AnalysisKind::Endgame => AnalysisRequest::Endgame(EndgameParams {
            plies: settings.endgame_plies.clamp(1, 25),
            lines: settings
                .endgame_lines
                .clamp(1, crate::state::ENDGAME_MAX_LINES),
            seconds,
            rack,
            played,
            moves: Vec::new(),
            options: settings.engine_options(kind),
        }),
        AnalysisKind::Peg => AnalysisRequest::Peg(PegParams {
            seconds,
            rack,
            played,
            options: settings.engine_options(kind),
            ..PegParams::default()
        }),
        _ => AnalysisRequest::Sim(SimParams {
            plies: settings.plies,
            seconds,
            num_plays: settings.plays_for(Some(bag)),
            seed,
            rack,
            inference: Some(settings.sim_infer && bag > 0 && inferable),
            played,
            adjustments,
            time_limit_includes_inference: settings.sim_time_includes_inference,
            heat_map: settings.sim_heat_map,
            options: settings.engine_options(AnalysisKind::Sim),
            ..SimParams::default()
        }),
    }
}

/// How good a move was, best first.
#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord, Hash)]
pub enum Grade {
    Brilliant,
    Great,
    Optimal,
    Small,
    Medium,
    Large,
    /// A mistake not sized: Settings ▸ Analysis has mistakes unsized.
    Mistake,
}

impl Grade {
    pub const ALL: [Grade; 7] = [
        Grade::Brilliant,
        Grade::Great,
        Grade::Optimal,
        Grade::Small,
        Grade::Medium,
        Grade::Large,
        Grade::Mistake,
    ];

    pub fn name(self) -> &'static str {
        match self {
            // i18n: A move's grade, as chess annotators grade moves (!!, !, ✓, ?!, ?, ??).
            Grade::Brilliant => trc!("move grade", "Brilliant"),
            Grade::Great => trc!("move grade", "Great"),
            Grade::Optimal => trc!("move grade", "Optimal"),
            Grade::Small => trc!("move grade", "Inaccuracy"),
            Grade::Medium => trc!("move grade", "Mistake"),
            Grade::Large => trc!("move grade", "Blunder"),
            Grade::Mistake => trc!("move grade", "Mistake"),
        }
    }

    /// Its mark, as chess annotators write them.
    pub fn icon(self) -> &'static str {
        match self {
            Grade::Brilliant => "!!",
            Grade::Great => "!",
            Grade::Optimal => "✓",
            Grade::Small => "?!",
            Grade::Medium | Grade::Mistake => "?",
            Grade::Large => "??",
        }
    }

    /// Its class in main.css, which gives its color.
    pub fn class(self) -> &'static str {
        match self {
            Grade::Brilliant => "grade-brilliant",
            Grade::Great => "grade-great",
            Grade::Optimal => "grade-optimal",
            Grade::Small => "grade-small",
            Grade::Medium | Grade::Mistake => "grade-medium",
            Grade::Large => "grade-large",
        }
    }

    /// Whether the move lost something worth looking at.
    pub fn is_error(self) -> bool {
        self >= Grade::Small
    }

    /// Its points in the mistake index: Macondo's 0.2, 0.5 and 1 for
    /// an inaccuracy, a mistake and a blunder.
    pub fn mistake_points(self) -> f64 {
        match self {
            Grade::Small => 0.2,
            Grade::Medium => 0.5,
            Grade::Large => 1.0,
            _ => 0.0,
        }
    }
}

/// How a turn is graded, beyond its analysis: the mover's lead before it
/// (for an endgame's result), the tiles in the bag, and Settings ▸
/// Analysis's choices.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct GradeRules {
    pub spread: i32,
    pub bag: u32,
    /// Endgames graded on spread lost, not only on the result.
    pub endgame_spread: bool,
    /// Mistakes sized small, medium and large; otherwise just mistakes.
    pub sized: bool,
    /// The move graded formed a phony, graded as challenged off: never a
    /// brilliancy, however far down the static ranking it was.
    pub phony: bool,
}

/// A turn's move, graded against the best one its analysis found.
#[derive(Clone, Debug, PartialEq)]
pub struct TurnGrade {
    pub grade: Grade,
    pub kind: AnalysisKind,
    /// The move played, and the best, as players write them.
    pub played: String,
    pub best: String,
    /// Their win chances, in percent, when the analysis has them (sims,
    /// pre-endgames).
    pub played_win: Option<f64>,
    pub best_win: Option<f64>,
    /// Win % lost, equity lost (points), and for an endgame spread lost.
    pub win_lost: Option<f64>,
    pub equity_lost: Option<f64>,
    /// Equity lost, or where a sim's move kept more equity than the best
    /// (the best being the best by win %), the win % it lost as equity
    /// (`WIN_TO_EQUITY`): analyze.c's AEqL. An endgame's is its spread lost.
    pub adjusted_equity_lost: Option<f64>,
    pub spread_lost: Option<i32>,
    /// For a play its analysis may mark great or brilliant (`grade_turn`),
    /// how far behind the best play it was by plain static equity, in
    /// points.
    pub plain_gap: Option<f64>,
    /// A missed bingo: the best move was a bingo and the move played no
    /// bingo at all.
    pub missed_bingo: bool,
}

impl TurnGrade {
    /// What the move lost, as the history's hover and the turn list say it.
    pub fn loss_text(&self) -> String {
        let percent = |win: f64, places: usize| crate::i18n::percent(&format!("{win:.places$}"));
        if let Some(spread) = self.spread_lost {
            return match (spread, self.win_lost.filter(|win| *win > 0.0)) {
                // i18n: Points of spread and win % an endgame move lost, as "12 spread, 3% win lost".
                (_, Some(win)) => tr!(
                    "{spread} spread, {percent} win lost",
                    spread,
                    percent = percent(win, 0)
                ),
                (0, None) => tr!("no spread lost").into(),
                (spread, None) => tr!("{spread} spread lost", spread),
            };
        }
        match (self.win_lost, self.equity_lost) {
            // i18n: What a move lost, as "4.20% win, 3.1 equity lost".
            (Some(win), Some(equity)) => tr!(
                "{percent} win, {equity} equity lost",
                percent = percent(win, 2),
                equity = crate::i18n::decimal(equity, 1)
            ),
            (Some(win), None) => tr!("{percent} win lost", percent = percent(win, 2)),
            (None, Some(equity)) => tr!(
                "{equity} equity lost",
                equity = crate::i18n::decimal(equity, 1)
            ),
            (None, None) => String::new(),
        }
    }

    /// The hover text: "Mistake: 4.2% win lost. Best was 8D RETAINS
    /// (61.5%)", or for a great play how far static equity had it behind.
    /// The moves are written in `notation`.
    pub fn summary(&self, notation: crate::notation::Notation) -> String {
        let grade = self.grade.name();
        if self.best == NOT_CHALLENGING {
            let challenged = self
                .played
                .strip_prefix(CHALLENGING)
                .unwrap_or(&self.played);
            let play = notation.move_text(challenged);
            let loss = self.loss_text();
            let percent = |win: f64| crate::i18n::percent(&format!("{win:.2}"));
            return match (self.best_win, self.played_win) {
                // i18n: a failed challenge: {grade} as "Mistake"; {play} the move challenged; {loss} what it cost, as "4.20% win lost"; {before} and {after} win percentages.
                (Some(before), Some(after)) => tr!(
                    "{grade}: challenging {play}, {loss} ({before} to {after})",
                    grade,
                    play,
                    loss,
                    before = percent(before),
                    after = percent(after)
                ),
                // i18n: a failed challenge: {grade} as "Mistake"; {play} the move challenged; {loss} what it cost, as "4.20% win lost".
                _ => tr!("{grade}: challenging {play}, {loss}", grade, play, loss),
            };
        }
        let played = notation.move_text(&self.played);
        let best = notation.move_text(&self.best);
        let best = match self.best_win {
            // i18n: A move and its win %, as "8D RETAINS (61.50%)".
            Some(win) => tr!(
                "{play} ({percent})",
                play = best,
                percent = crate::i18n::percent(&format!("{win:.2}"))
            ),
            None => best,
        };
        if self.missed_bingo {
            let loss = self.loss_text();
            return if loss.is_empty() {
                // i18n: {grade} is the move's grade, as "Blunder"; {best} the best move.
                tr!("{grade}, a missed bingo. Best was {best}", grade, best)
            } else {
                // i18n: {grade} is the move's grade, as "Blunder"; {loss} what it lost, as "4.20% win lost"; {best} the best move.
                tr!(
                    "{grade}, a missed bingo, {loss}. Best was {best}",
                    grade,
                    loss,
                    best
                )
            };
        }
        if self.grade <= Grade::Optimal {
            return match self.plain_gap.filter(|_| self.grade < Grade::Optimal) {
                // i18n: {grade} is the move's grade, as "Great"; {play} the move played; {gap} points of equity.
                Some(gap) => tr!(
                    "{grade}: {play} was optimal, {gap} behind the best play by static equity",
                    grade,
                    play = played,
                    gap = crate::i18n::decimal(gap, 1)
                ),
                None => tr!(
                    "{grade}: {play} was as good as the best move",
                    grade,
                    play = played
                ),
            };
        }
        // i18n: {grade} is the move's grade, as "Mistake"; {loss} what it lost, as "4.20% win lost"; {best} the best move.
        tr!(
            "{grade}: {loss}. Best was {best}",
            grade,
            loss = self.loss_text(),
            best
        )
    }
}

/// The size of a mistake that lost `lost`, with the limits of an inaccuracy and
/// a mistake; under `optimal` it is no mistake.
fn sized(lost: f64, optimal: f64, small: f64, medium: f64) -> Grade {
    if lost < optimal {
        Grade::Optimal
    } else if lost <= small {
        Grade::Small
    } else if lost <= medium {
        Grade::Medium
    } else {
        Grade::Large
    }
}

/// A win % limit as an endgame's points, at WIN_TO_EQUITY points a percent,
/// to the nearest whole point: 0.25% is 1, 3% is 7 and 7% is 16.
fn endgame_points(win: f64) -> f64 {
    (win * WIN_TO_EQUITY).round()
}

/// An endgame move that keeps the result, graded by the points it loses as
/// equity lost, on the win % scale converted to points: under 1 optimal,
/// up to 7 an inaccuracy, up to 16 a mistake, more a blunder. So its
/// grade, and so the mistake index, matches its equity lost as a sim's
/// play losing that equity's worth of win % would be graded.
pub fn endgame_points_grade(lost: i32) -> Grade {
    sized(
        f64::from(lost),
        endgame_points(WIN_OPTIMAL),
        endgame_points(WIN_SMALL),
        endgame_points(WIN_MEDIUM),
    )
}

/// A play graded optimal, marked great or brilliant by how far behind the
/// best play by plain static equity it was (`gap`, when its analysis may
/// mark it); a phony never is.
fn marked(grade: Grade, gap: Option<f64>, phony: bool) -> Grade {
    match (grade, gap) {
        _ if phony => grade,
        (Grade::Optimal, Some(gap)) if gap >= BRILLIANT_GAP => Grade::Brilliant,
        (Grade::Optimal, Some(gap)) if gap >= GREAT_GAP => Grade::Great,
        (grade, _) => grade,
    }
}

/// The tiles a bingo places: a full rack.
pub const BINGO_TILES: usize = 7;

/// Whether a move is a bingo: a placement of a full rack's tiles.
pub fn is_bingo(mv: &magpie_client::types::Move) -> bool {
    mv.kind == magpie_client::types::MoveKind::Place
        && mv.tiles.iter().filter(|tile| !tile.is_empty()).count() >= BINGO_TILES
}

/// Grades the move `played` by a turn's analysis, `choices` (best first),
/// on Macondo's scale. `None` when the analysis doesn't have the move.
pub fn grade_turn(choices: &[Choice], played: &MoveKey, rules: GradeRules) -> Option<TurnGrade> {
    let best = choices.iter().find(|choice| choice.rank.is_some())?;
    let mine = choices.iter().find(|choice| &choice.mv.key() == played)?;
    let is_best = &best.mv.key() == played;
    let without_sizes = |grade: Grade| {
        if grade.is_error() && !rules.sized {
            Grade::Mistake
        } else {
            grade
        }
    };
    let base = |grade: Grade, kind: AnalysisKind| TurnGrade {
        grade: without_sizes(grade),
        kind,
        played: mine.mv.text.clone(),
        best: best.mv.text.clone(),
        played_win: mine.win_pct,
        best_win: best.win_pct,
        win_lost: None,
        equity_lost: None,
        adjusted_equity_lost: None,
        spread_lost: None,
        plain_gap: None,
        missed_bingo: is_bingo(&best.mv) && !is_bingo(&mine.mv),
    };
    // An endgame: whether the result changed, and spread lost.
    if let (Some(best_line), Some(my_line)) = (&best.endgame, &mine.endgame) {
        let lost = (best_line.value - my_line.value).max(0);
        let result = |value: i32| (rules.spread + value).signum();
        // The spread lost is the equity lost, in an endgame's points, and
        // the result lost the win % lost: a win counts 100%, a tie 50%.
        let win_of = |value: i32| 50.0 * f64::from(result(value) + 1);
        let win_lost = (win_of(best_line.value) - win_of(my_line.value)).max(0.0);
        // A move that changes the result is graded by the win % it loses (a
        // blunder); one that keeps it by its points lost, as equity lost
        // grades, or with endgames graded on the result alone is optimal.
        let grade = if win_lost > 0.0 {
            sized(win_lost, WIN_OPTIMAL, WIN_SMALL, WIN_MEDIUM)
        } else if rules.endgame_spread {
            endgame_points_grade(lost)
        } else {
            Grade::Optimal
        };
        // A play that loses no spread, far down the plain static ranking:
        // one that only keeps the result is optimal but no brilliancy.
        let plain_gap = mine.plain_gap.filter(|_| lost == 0);
        let grade = marked(grade, plain_gap, rules.phony);
        return Some(TurnGrade {
            plain_gap,
            spread_lost: Some(lost),
            win_lost: Some(win_lost),
            equity_lost: Some(f64::from(lost)),
            adjusted_equity_lost: Some(f64::from(lost)),
            ..base(grade, AnalysisKind::Endgame)
        });
    }
    let kind = if best.peg.is_some() {
        AnalysisKind::Peg
    } else {
        AnalysisKind::Sim
    };
    let (Some(best_win), Some(my_win)) = (best.win_pct, mine.win_pct) else {
        return None;
    };
    let raw_win_lost = best_win - my_win;
    let win_lost = raw_win_lost.max(0.0);
    let raw_equity_lost = match (best.sim_equity, mine.sim_equity) {
        (Some(best_equity), Some(my_equity)) => Some(best_equity - my_equity),
        _ => None,
    };
    let equity_lost = raw_equity_lost.map(|lost| lost.max(0.0));
    // A sim's play that kept more equity than the best but less win % lost
    // that win % as equity; a pre-endgame solve's (whose equity, when it
    // has one, is a mean spread) only what equity it lost.
    let adjusted_equity_lost = raw_equity_lost.map(|lost| {
        if is_best || (lost < 0.0 && kind != AnalysisKind::Sim) {
            0.0
        } else {
            sim_adjusted_equity_lost(lost, raw_win_lost)
        }
    });
    // The best play's win chance all but certain, either way.
    let certain = !(DECIDED_WIN..=100.0 - DECIDED_WIN).contains(&best_win);
    let decided = rules.bag >= DECIDED_BAG && certain;
    // How far down the plain static ranking the play was. A turn whose
    // result is all but certain (the best play's win chance within
    // DECIDED_WIN of 0 or 100) has many plays as good as the best by win %:
    // a play there is marked only for losing no equity, a sim's against the
    // highest equity any simmed play had, and a pre-endgame's no spread,
    // when its solve found spreads. Otherwise, late in a decided game, a
    // play losing 30 equity was brilliant for being far down that ranking.
    let plain_gap = mine.plain_gap.filter(|_| {
        !certain
            || match kind {
                AnalysisKind::Sim => {
                    let top = choices
                        .iter()
                        .filter_map(|choice| choice.sim_equity)
                        .fold(f64::NEG_INFINITY, f64::max);
                    mine.sim_equity
                        .is_some_and(|my_equity| top - my_equity < EQUITY_OPTIMAL)
                }
                _ => match (
                    best.peg.as_ref().and_then(|peg| peg.spread),
                    mine.peg.as_ref().and_then(|peg| peg.spread),
                ) {
                    (Some(best_spread), Some(my_spread)) => {
                        best_spread - my_spread < EQUITY_OPTIMAL
                    }
                    _ => false,
                },
            }
    });
    let grade = if is_best {
        Grade::Optimal
    } else if let (true, Some(equity)) = (decided, equity_lost) {
        sized(equity, EQUITY_OPTIMAL, EQUITY_SMALL, EQUITY_MEDIUM)
    } else {
        sized(win_lost, WIN_OPTIMAL, WIN_SMALL, WIN_MEDIUM)
    };
    // An optimal play, the best or not, far down that ranking.
    let grade = marked(grade, plain_gap, rules.phony);
    Some(TurnGrade {
        win_lost: Some(win_lost),
        equity_lost,
        adjusted_equity_lost,
        plain_gap,
        ..base(grade, kind)
    })
}

/// The adjusted equity a sim's play lost to the best play: the equity it
/// lost, or, when it kept more equity than the best but less win %, that win
/// % as equity.
fn sim_adjusted_equity_lost(equity_lost: f64, win_lost: f64) -> f64 {
    if equity_lost >= 0.0 {
        equity_lost
    } else {
        win_lost.max(0.0) * WIN_TO_EQUITY
    }
}

/// Each of a sim's plays' adjusted equity: the best play's equity less the
/// adjusted equity the play lost to it, so that no play has more than the
/// best. `None` without a sim's results.
pub fn adjusted_equities(choices: &[Choice]) -> Vec<Option<f64>> {
    let best = choices
        .iter()
        .find(|choice| choice.rank == Some(1))
        .and_then(|best| Some((best.sim_equity?, best.win_pct?)));
    choices
        .iter()
        .map(|choice| {
            let (best_equity, best_win) = best?;
            let lost = best_equity - choice.sim_equity?;
            Some(best_equity - sim_adjusted_equity_lost(lost, best_win - choice.win_pct?))
        })
        .collect()
}

/// A failed challenge's best choice, as its grade names it.
pub const NOT_CHALLENGING: &str = "not challenging";
/// What leads the play challenged, as the grade names what was done. Both
/// are read back by `TurnGrade::summary`, so neither is translated.
const CHALLENGING: &str = "challenging ";

/// Grades a failed challenge, `cost`, as its challenger's mistake
/// (challenge_cost.rs): the bonus's points are its equity lost, and its win
/// % lost what they cost. One that changed the game's result is graded by
/// that win %, as an endgame's move is, and one that kept it by its points
/// (or optimal, with endgames graded on the result alone); one costed by
/// the win percentage table late in a decided game by its points, as a
/// sim's play there is; any other by its win % lost.
pub fn challenge_grade(
    cost: &crate::challenge_cost::ChallengeCost,
    endgame_spread: bool,
    sized_grades: bool,
) -> TurnGrade {
    use crate::challenge_cost::CostBasis;
    let win_lost = cost.win_lost();
    let points = f64::from(cost.points);
    let by_win = sized(win_lost, WIN_OPTIMAL, WIN_SMALL, WIN_MEDIUM);
    let grade = match cost.basis {
        CostBasis::Result if win_lost > 0.0 => by_win,
        CostBasis::Result if endgame_spread => endgame_points_grade(cost.points),
        CostBasis::Result => Grade::Optimal,
        CostBasis::Table
            if cost.bag >= DECIDED_BAG
                && !(DECIDED_WIN..=100.0 - DECIDED_WIN).contains(&cost.win_before) =>
        {
            sized(points, EQUITY_OPTIMAL, EQUITY_SMALL, EQUITY_MEDIUM)
        }
        _ => by_win,
    };
    let grade = if grade.is_error() && !sized_grades {
        Grade::Mistake
    } else {
        grade
    };
    TurnGrade {
        grade,
        kind: cost.basis.kind(),
        played: format!("{CHALLENGING}{}", cost.play),
        best: NOT_CHALLENGING.into(),
        played_win: Some(cost.win_after),
        best_win: Some(cost.win_before),
        win_lost: Some(win_lost),
        equity_lost: Some(points),
        adjusted_equity_lost: Some(points),
        spread_lost: (cost.basis == CostBasis::Result).then_some(cost.points),
        plain_gap: None,
        missed_bingo: false,
    }
}

/// Where Analyze game stands: the turns still to analyze, the one being
/// analyzed, and those that couldn't be.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct GameAnalysisQueue {
    pub queued: Vec<usize>,
    pub running: Option<usize>,
    /// The kind of search the turn being analyzed has.
    pub running_kind: Option<AnalysisKind>,
    pub failed: Vec<usize>,
    /// The game tab it analyzes (game_tabs.rs).
    pub tab: Option<crate::game_tabs::TabId>,
    /// The players whose moves it analyzes.
    pub seats: [bool; 2],
}

impl GameAnalysisQueue {
    /// The Engine tab the turn being analyzed shows in, when the turn shown
    /// (`cursor`) is that turn.
    pub fn tab_at(&self, live: crate::game_tabs::TabId, cursor: usize) -> Option<EngineTab> {
        self.running_kind
            .filter(|_| self.running == Some(cursor) && self.tab == Some(live))
            .map(EngineTab::of)
    }
}

/// What the history shows beside a turn.
#[derive(Clone, Debug, PartialEq)]
pub enum TurnStatus {
    Queued,
    Running,
    Failed,
    Graded(TurnGrade),
}

/// A turn's analysis request, its kind, and the key it is kept under.
struct TurnRequest {
    kind: AnalysisKind,
    key: String,
    /// The move played, kept with the analysis however it ranks.
    played: MoveKey,
    request: AnalysisRequest,
}

/// The move a turn's analysis keeps and grades: the one played, or for a
/// phony challenged off, the phony in a sim (rolled out as challenged off)
/// and a pass in a solve, which can't show its tiles (and needn't in an
/// endgame, where every tile is known).
fn played_text(kind: AnalysisKind, text: String, phony: bool) -> String {
    if phony && kind != AnalysisKind::Sim {
        "pass".to_string()
    } else {
        text
    }
}

impl AppState {
    /// The kind of search a turn needs, its key, the move played and the
    /// tiles in the bag: an endgame with the bag empty, a pre-endgame solve
    /// with as many tiles as Settings ▸ Analysis solves exactly, and a sim
    /// otherwise. `None` without a recorded rack and move, or the
    /// distribution.
    pub(crate) fn turn_slot(
        &self,
        record: &GameRecord,
        at: usize,
    ) -> Option<(AnalysisKind, String, MoveKey, u32)> {
        let (text, phony) = record.analyzed_move(at)?;
        let position = record.position(at).ok()?;
        let rack = position.racks[position.on_turn].clone();
        if rack.is_empty() {
            return None;
        }
        let distribution = self.distribution_for(&record.lexicon)?;
        let unseen: u32 = distribution
            .unseen(&position, &rack)
            .iter()
            .map(|(_, count)| count)
            .sum();
        let bag = unseen.saturating_sub(7);
        let kind = self.settings.read().analysis_search().kind(bag);
        let mut letters = rack;
        letters.sort();
        let cgp = &record.positions.get(at)?.cgp;
        let slot = analysis_slot(kind, &self.settings.read());
        // Spoilers shown: the played move is part of a game's analysis. A
        // phony that stayed on is analyzed as challenged off, apart from
        // the turn's analysis as played (and from older results).
        let stayed_phony = if phony && record.played_move(at).is_some() {
            PHONY_OFF
        } else {
            ""
        };
        let key = format!(
            "{}|{cgp}|{}|{slot}|{stayed_phony}",
            record.rules_key(),
            letters.concat()
        );
        let played = played_text(kind, text, phony);
        Some((kind, key, move_key(&position, &played)?, bag))
    }

    /// The key of the kept analysis Analyze game takes for event `at`
    /// rather than searching the turn: its own from before, or the turn's
    /// own, run by the user, when Settings ▸ Analysis reuses that kind and
    /// it values the move played (it can grade it). One kept under another
    /// key (`own_analysis_keys`) is kept under Analyze game's too, with a
    /// pre-endgame solve's draws. `None`: the turn is to be searched.
    fn reusable_analysis(mut self, record: &GameRecord, at: usize) -> Option<String> {
        let (kind, key, played, _) = self.turn_slot(record, at)?;
        let reuses = {
            let settings = self.settings.read();
            match kind {
                AnalysisKind::Sim => settings.analysis_reuse_sim,
                AnalysisKind::Peg => settings.analysis_reuse_peg,
                AnalysisKind::Endgame => settings.analysis_reuse_endgame,
                AnalysisKind::Infer => false,
            }
        };
        if let Some(analysis) = self.saved_analysis(&key) {
            return takes_kept(&analysis, reuses, &played).then_some(key);
        }
        // A phony that stayed on is analyzed as challenged off, which no
        // analysis at the turn is.
        if key.contains(PHONY_OFF) {
            return None;
        }
        let (own_key, analysis) =
            own_analysis_keys(&key)
                .into_iter()
                .find_map(|(own_key, to_its_end)| {
                    let analysis = self.saved_analysis(&own_key)?;
                    let taken = analysis.own
                        && (!to_its_end || ran_to_its_end(&analysis.status))
                        && takes_kept(&analysis, reuses, &played);
                    taken.then_some((own_key, analysis))
                })?;
        self.draw_cache.write().keep_as(&own_key, &key);
        crate::persist::save_analysis(&key, &analysis);
        self.saved.write().insert(key.clone(), analysis);
        Some(key)
    }

    /// The letter distribution of `lexicon`: the game shown's, or one
    /// Analyze game fetched.
    pub(crate) fn distribution_for(
        &self,
        lexicon: &str,
    ) -> Option<magpie_client::types::Distribution> {
        if *self.distribution_lexicon.read() == lexicon {
            if let Some(distribution) = self.distribution.read().clone() {
                return Some(distribution);
            }
        }
        self.distributions.read().get(lexicon).cloned()
    }

    /// The grade of the move played at event `at`, from the turn's kept
    /// analysis, once one has run for it since the app started: Analyze
    /// game, or the turn's own.
    pub fn turn_grade(&self, at: usize) -> Option<TurnGrade> {
        let from_report = || self.report_grades.read().get(&at).cloned();
        let record = self.record.read();
        let record = record.as_ref()?;
        // A challenge bonus: its challenger's cost, once costed here.
        if crate::challenge_cost::is_bonus_event(&record.events(), at) {
            let settings = self.settings.read();
            return self
                .kept_challenge_cost(record, at)
                .map(|cost| {
                    challenge_grade(
                        &cost,
                        settings.analysis_endgame_spread,
                        settings.analysis_sized,
                    )
                })
                .or_else(from_report);
        }
        let Some((_, key, played, bag)) = self.turn_slot(record, at) else {
            return from_report();
        };
        if !self.ran_analyses.read().contains(&key) {
            return from_report();
        }
        let Some(analysis) = self.saved_analysis(&key) else {
            return from_report();
        };
        let position = record.position(at).ok()?;
        let settings = self.settings.read();
        let rules = GradeRules {
            spread: position.scores[position.on_turn] - position.scores[1 - position.on_turn],
            bag,
            endgame_spread: settings.analysis_endgame_spread,
            sized: settings.analysis_sized,
            phony: record.analyzed_move(at).is_some_and(|(_, phony)| phony),
        };
        // A later analysis that can't grade the move (one without it, say)
        // leaves the report's grade.
        grade_turn(&analysis.choices, &played, rules).or_else(from_report)
    }

    /// What the history shows beside the move at event `at`.
    pub fn turn_status(&self, at: usize) -> Option<TurnStatus> {
        let live = self.game_tabs.read().live;
        {
            let queue = self.game_analysis.read();
            if queue.tab != Some(live) {
                return self.turn_grade(at).map(TurnStatus::Graded);
            }
            if queue.running == Some(at) {
                return Some(TurnStatus::Running);
            }
            if queue.queued.contains(&at) {
                return Some(TurnStatus::Queued);
            }
            if queue.failed.contains(&at) {
                return Some(TurnStatus::Failed);
            }
        }
        self.turn_grade(at).map(TurnStatus::Graded)
    }

    /// The search Analyze game runs at event `at`, with Settings ▸
    /// Analysis's time for its kind (0 for an endgame: no limit), and RLAMC
    /// in a sim when the bag is small enough, with its own longer time.
    fn turn_request(&self, record: &GameRecord, at: usize) -> Option<TurnRequest> {
        let (kind, key, played_key, bag) = self.turn_slot(record, at)?;
        let position = record.position(at).ok()?;
        let rack = Some(position.rack_text(position.on_turn));
        let (text, phony) = record.analyzed_move(at)?;
        let played_move = played_text(kind, text, phony);
        // A sim rolls a phony out as challenged off: a pass that showed
        // its tiles, which the opponent's RLAMC searches then deal it.
        let adjustments = if phony && kind == AnalysisKind::Sim {
            vec![SimAdjustment {
                mv: played_move.clone(),
                bonus: 0,
                challenged_off: true,
            }]
        } else {
            Vec::new()
        };
        let settings = self.settings.read().clone();
        let request = search_request(
            &settings,
            &settings.analysis_search(),
            TurnSearchOf {
                kind,
                bag,
                inferable: record.infers_before(at),
                rack,
                played: Some(played_move),
                adjustments,
                seed: crate::state::next_seed(self.sim_seed),
            },
        );
        Some(TurnRequest {
            kind,
            key,
            played: played_key,
            request,
        })
    }

    /// Whose moves Analyze ▸ Analyze current game can grade, with the
    /// menu's name for each: both players', then each player's.
    pub fn analysis_choices(&self) -> Vec<(Option<usize>, String)> {
        let players = self
            .record
            .read()
            .as_ref()
            .map(|record| record.players.to_vec())
            .unwrap_or_default();
        std::iter::once((None, tr!("Both players").to_string()))
            .chain(
                players.into_iter().enumerate().map(|(seat, player)| {
                    (Some(seat), tr!("{player}'s moves", player).to_string())
                }),
            )
            .collect()
    }

    /// Whether the game shown can be analyzed now: it has a move with its
    /// rack, it isn't being played, and nothing else has the engine.
    pub fn can_analyze_game(&self) -> bool {
        !self.playing_magpie()
            && !self.engine_busy()
            && self.record.read().as_ref().is_some_and(|record| {
                (0..record.event_count()).any(|at| record.analyzed_move(at).is_some())
            })
    }

    /// Analyzes every turn of the players the Analyze menu picked with a
    /// recorded move and rack that has no analysis kept, in order, each at
    /// its own position: the turn shown stays, and can change meanwhile.
    /// Each turn's grade shows as it is done.
    pub fn analyze_game(self) {
        if self.review.read().is_some() || self.playing_magpie() || self.engine().is_none() {
            return;
        }
        let Some(record) = self.record.read().clone() else {
            return;
        };
        if self.distribution.read().is_none() {
            self.report(tr!(
                "The letter distribution isn't loaded yet: try again in a moment."
            ));
            return;
        }
        let analyzed = match self.settings.read().analysis_player {
            Some(seat) => [seat == 0, seat == 1],
            None => [true, true],
        };
        self.stop_analysis();
        // It analyzes this tab's game, and goes on while others are shown.
        let tab_id = self.game_tabs.peek().live;
        spawn_forever(async move {
            let started = crate::platform::now_ms();
            let Some((completed, failed, analyzed_now)) =
                self.review_record(tab_id, record, analyzed).await
            else {
                return;
            };
            let took =
                crate::folder_run::duration_text((crate::platform::now_ms() - started) / 1000.0);
            match (completed, failed) {
                // Every turn analyzed before: nothing ran, which says so.
                (true, 0) if analyzed_now == 0 => self.note(tr!(
                    "This game was already fully analyzed: every turn's analysis is kept from before."
                )),
                // Stopped by the user, or every turn graded, which the
                // history's grades already show: no note.
                (false, _) | (true, 0) => {}
                // i18n: {took} is how long it took, as "3m 12s".
                (true, failed) => self.warn(trn!(
                    "Analysis complete in {took}; {n} turn could not be analyzed.",
                    "Analysis complete in {took}; {n} turns could not be analyzed.",
                    failed,
                    took
                )),
            }
        });
    }

    /// Analyzes the turns of the players `analyzed` of `record`, the game of
    /// tab `tab_id`, that have no analysis kept, in order, each at its own
    /// position, grading each as it is done; then keeps the game's report
    /// (report.rs). Returns whether it ran to its end, how many turns
    /// couldn't be analyzed, and how many it analyzed (not found analyzed
    /// before); `None` when it couldn't start.
    pub(crate) async fn review_record(
        mut self,
        tab_id: crate::game_tabs::TabId,
        record: GameRecord,
        analyzed: [bool; 2],
    ) -> Option<(bool, usize, usize)> {
        let engine = self.engine()?;
        // The game's own distribution, which the game shown may not have
        // loaded yet: without it no turn could be queued.
        if let Ok(distribution) = engine.distribution(&record.lexicon).await {
            self.distributions
                .write()
                .insert(record.lexicon.clone(), distribution);
        }
        let mut record = record;
        let mut failed = 0;
        let mut analyzed_now = 0;
        let mut turns = self
            .review_pass(
                &engine,
                tab_id,
                &record,
                analyzed,
                &mut failed,
                &mut analyzed_now,
            )
            .await;
        // A game that grew meanwhile (a live game's new turns) has its new
        // turns analyzed too, and one edited (a challenge bonus, a note) is
        // analyzed as it is now: the turns analyzed already keep their
        // analysis, kept by position.
        while self.review.read().is_some() {
            let Some(grown) = self.tab_record(tab_id) else {
                break;
            };
            if grown.gcg == record.gcg || !same_game(&record.gcg, &grown.gcg) {
                break;
            }
            record = grown;
            turns = self
                .review_pass(
                    &engine,
                    tab_id,
                    &record,
                    analyzed,
                    &mut failed,
                    &mut analyzed_now,
                )
                .await;
        }
        let completed = self.review.read().is_some();
        self.review.set(None);
        {
            let mut queue = self.game_analysis.write();
            queue.queued.clear();
            queue.running = None;
            queue.running_kind = None;
        }
        self.review_tab.set(None);
        if completed {
            self.cost_challenges(&engine, &record, analyzed).await;
        }
        self.keep_game_report(tab_id, &record, &turns, analyzed);
        // The turn shown gets its analysis, now kept.
        if self.game_tabs.peek().live == tab_id && !self.has_results() {
            self.restore_saved();
        }
        Some((completed, failed, analyzed_now))
    }

    /// The game tab `id` holds now, when it is loaded.
    fn tab_record(&self, id: crate::game_tabs::TabId) -> Option<GameRecord> {
        let tabs = self.game_tabs.peek();
        if tabs.live == id {
            return self.record.peek().clone();
        }
        match tabs.get(id).map(|tab| &tab.kind) {
            Some(crate::game_tabs::TabKind::Game(Some(snapshot))) => snapshot.record.clone(),
            _ => None,
        }
    }

    /// One pass of Analyze game over the turns of `record` with no analysis
    /// kept, counting those that fail in `failed` and those it takes on in
    /// `analyzed_now`; returns every turn of the players analyzed.
    async fn review_pass(
        mut self,
        engine: &magpie_client::Engine,
        tab_id: crate::game_tabs::TabId,
        record: &GameRecord,
        analyzed: [bool; 2],
        failed: &mut usize,
        analyzed_now: &mut usize,
    ) -> Vec<usize> {
        let events = record.events();
        let turns: Vec<usize> = (0..record.event_count())
            .filter(|at| record.analyzed_move(*at).is_some())
            .filter(|at| {
                events
                    .get(*at)
                    .is_some_and(|event| analyzed.get(event.player).copied().unwrap_or(false))
            })
            .collect();
        // The turns analyzed before, or with an analysis of their own that
        // Settings ▸ Analysis reuses, count as run now, and grade too.
        let mut todo = Vec::new();
        let mut kept = Vec::new();
        for &at in &turns {
            match self.reusable_analysis(record, at) {
                Some(key) => kept.push(key),
                None if self.turn_slot(record, at).is_some() => todo.push(at),
                None => {}
            }
        }
        self.ran_analyses.write().extend(kept);
        self.review_tab.set(Some(tab_id));
        let total = turns.len();
        let already = total - todo.len();
        *analyzed_now += todo.len();
        self.review.set(Some(crate::review::ReviewProgress {
            done: already,
            total,
            failed: *failed,
        }));
        self.game_analysis.set(GameAnalysisQueue {
            queued: todo.clone(),
            tab: Some(tab_id),
            seats: analyzed,
            ..GameAnalysisQueue::default()
        });
        {
            // The turn the board went to last, which it follows from while
            // the user leaves it there, and the turn analyzed last: a user
            // who went back to that one is following again.
            let mut followed: Option<usize> = None;
            let mut analyzed_last: Option<usize> = None;
            for (step, at) in todo.into_iter().enumerate() {
                if self.review.read().is_none() || !self.tab_has_game(tab_id, &record.gcg) {
                    break;
                }
                {
                    let mut queue = self.game_analysis.write();
                    queue.queued.retain(|queued| *queued != at);
                    queue.running = Some(at);
                }
                self.review.set(Some(crate::review::ReviewProgress {
                    done: already + step,
                    total,
                    failed: *failed,
                }));
                let analyzed = match self.turn_request(record, at) {
                    Some(turn) => {
                        self.game_analysis.write().running_kind = Some(turn.kind);
                        // Followed with History and Engine apart or in one
                        // box: the board goes to the turn either way, and
                        // the Engine to its tab, which a box showing
                        // History keeps behind it.
                        let follows = self.settings.read().analysis_follow;
                        let here = self.game_tabs.peek().shown == tab_id;
                        let cursor = *self.cursor.peek();
                        let left_alone = followed.is_none_or(|last| last == cursor)
                            || analyzed_last == Some(cursor);
                        analyzed_last = Some(at);
                        if follows && here && left_alone {
                            self.navigate(at);
                            self.show_tab(EngineTab::of(turn.kind));
                            followed = Some(at);
                        }
                        // The engine's heat maps are this turn's sim's now.
                        let keeps_heat = matches!(&turn.request, AnalysisRequest::Sim(params) if params.heat_map);
                        self.heat_source.set(keeps_heat.then(|| turn.key.clone()));
                        // And its pre-endgame's draws, this turn's solve's.
                        if turn.kind == AnalysisKind::Peg {
                            self.peg_resumable.set(Some(turn.key.clone()));
                        }
                        let handle = std::rc::Rc::new(engine.analyze(record, at, &turn.request));
                        self.review_handle.set(Some(std::rc::Rc::clone(&handle)));
                        let result = self.follow_turn(handle, tab_id, at, &turn).await;
                        self.review_handle.set(None);
                        match result {
                            Some((choices, status, inference)) if !choices.is_empty() => {
                                // Its best plays' heat maps, kept for stepping
                                // back to the turn once the engine moves on.
                                if keeps_heat {
                                    let mut maps = std::collections::HashMap::new();
                                    for choice in choices
                                        .iter()
                                        .filter(|choice| choice.win_pct.is_some())
                                        .take(crate::heat_map::KEPT_HEAT_PLAYS)
                                    {
                                        if let Ok(Some(map)) =
                                            engine.heat_map(&choice.mv.ucgi).await
                                        {
                                            maps.insert(choice.mv.ucgi.clone(), map);
                                        }
                                    }
                                    if !maps.is_empty() {
                                        self.heat_cache.write().keep(turn.key.clone(), maps);
                                    }
                                }
                                // A solve's draws likewise.
                                if turn.kind == AnalysisKind::Peg {
                                    let mut draws = crate::components::peg_outcomes::fetch_draws(
                                        engine, &choices,
                                    )
                                    .await;
                                    // The play made's too, however it ranks:
                                    // a failed challenge of it is costed by
                                    // them (challenge_cost.rs).
                                    if let Some(made) = choices.iter().find(|choice| {
                                        choice.mv.key() == turn.played
                                            && choice.peg.as_ref().is_some_and(|peg| !peg.cut)
                                    }) {
                                        if !draws.contains_key(&made.mv.text) {
                                            if let Ok(Some(outcomes)) =
                                                engine.peg_outcomes(&made.mv.text).await
                                            {
                                                draws.insert(made.mv.text.clone(), outcomes);
                                            }
                                        }
                                    }
                                    if !draws.is_empty() {
                                        self.draw_cache.write().keep(turn.key.clone(), draws);
                                    }
                                }
                                // A sim's inference is kept with it, for the
                                // Infer tab to show rather than infer again.
                                let analysis = SavedAnalysis {
                                    choices,
                                    status: SimStatus {
                                        kind: turn.kind,
                                        ..status
                                    },
                                    inference,
                                    own: false,
                                }
                                .trimmed(Some(&turn.played));
                                // It replaces the turn's own solve for
                                // spreads, which wasn't taken (one started
                                // by going to the turn and left, say) and
                                // would show in its place.
                                if let Some(spread) = peg_spread_key(&turn.key)
                                    .filter(|spread| self.saved_analysis(spread).is_some())
                                {
                                    self.forget_analysis(&spread);
                                }
                                crate::persist::save_analysis(&turn.key, &analysis);
                                self.ran_analyses.write().insert(turn.key.clone());
                                self.saved.write().insert(turn.key, analysis);
                                true
                            }
                            _ => false,
                        }
                    }
                    None => false,
                };
                {
                    let mut queue = self.game_analysis.write();
                    queue.running = None;
                    queue.running_kind = None;
                }
                if !analyzed && self.review.read().is_some() {
                    *failed += 1;
                    self.game_analysis.write().failed.push(at);
                }
            }
        }
        turns
    }

    /// Keeps the report of Analyze game's run over `turns` of `record`, the
    /// game of tab `tab_id`: beside its GCG file when it has one (report.rs).
    fn keep_game_report(
        &self,
        tab_id: crate::game_tabs::TabId,
        record: &GameRecord,
        turns: &[usize],
        analyzed: [bool; 2],
    ) {
        // A tab that holds another game now (one opened in it meanwhile)
        // keeps its own file and report: this one is kept by its GCG.
        let path = if !self.tab_has_game(tab_id, &record.gcg) {
            None
        } else if self.game_tabs.peek().live == tab_id {
            self.saved_path.peek().clone()
        } else {
            match self.game_tabs.peek().get(tab_id).map(|tab| &tab.kind) {
                Some(crate::game_tabs::TabKind::Game(Some(snapshot))) => {
                    snapshot.saved_path.clone()
                }
                _ => None,
            }
        };
        let mut report = self.game_report(record, turns, analyzed);
        if report.turns.is_empty() {
            return;
        }
        report.gcg = path.clone().unwrap_or_default();
        crate::report::write_report(path.as_deref(), &record.gcg, &report);
    }

    /// Stops Analyze game, keeping the grades done.
    pub fn stop_review(mut self) {
        self.review.set(None);
        if let Some(handle) = self.review_handle.read().as_ref() {
            handle.stop();
        }
        self.game_analysis.write().queued.clear();
        if self.reviewing_live() {
            self.stop_analysis();
        }
    }

    /// Ends the search of the turn Analyze game is on: what it found so far
    /// is kept as the turn's analysis, and Analyze game goes on with the
    /// next turn.
    pub fn stop_review_turn(&self) {
        if let Some(handle) = self.review_handle.read().as_ref() {
            handle.stop();
        }
    }

    /// Whether Analyze game runs on the game live in the app's signals.
    pub fn reviewing_live(&self) -> bool {
        let live = self.game_tabs.read().live;
        self.review.read().is_some() && *self.review_tab.read() == Some(live)
    }

    /// Whether tab `id` still holds the game whose GCG is `gcg` as it is,
    /// or grown by turns played since (a live game's): a pass of Analyze
    /// game goes on through it. An edited game is taken up anew.
    fn tab_has_game(&self, id: crate::game_tabs::TabId, gcg: &str) -> bool {
        let tabs = self.game_tabs.peek();
        if tabs.live == id {
            return self
                .record
                .peek()
                .as_ref()
                .is_some_and(|shown| same_game_grown(gcg, &shown.gcg));
        }
        matches!(
            tabs.get(id).map(|tab| &tab.kind),
            Some(crate::game_tabs::TabKind::Game(Some(snapshot))) if same_game_grown(gcg, &snapshot.gcg)
        )
    }
}

/// Whether the game of GCG `grown` is the game of `gcg`, the same or with
/// turns after: the same players, and `gcg`'s moves the first of its own.
/// Notes and the like may differ.
pub fn same_game_grown(gcg: &str, grown: &str) -> bool {
    if gcg == grown {
        return true;
    }
    let players = |text: &str| -> Vec<String> {
        text.lines()
            .filter(|line| line.starts_with("#player1 ") || line.starts_with("#player2 "))
            .map(|line| line.trim_end().to_string())
            .collect()
    };
    let moves = |text: &str| -> Vec<String> {
        text.lines()
            .filter(|line| line.starts_with('>'))
            .map(|line| line.trim_end().to_string())
            .collect()
    };
    let (before, after) = (moves(gcg), moves(grown));
    players(gcg) == players(grown)
        && after.len() >= before.len()
        && after[..before.len()] == before[..]
}

/// Whether GCG `edited` is the game of `gcg`, perhaps edited since (a
/// challenge bonus, a note, a turn): the same players and first move.
pub fn same_game(gcg: &str, edited: &str) -> bool {
    let head = |text: &str| -> Vec<String> {
        let players = text
            .lines()
            .filter(|line| line.starts_with("#player1 ") || line.starts_with("#player2 "));
        let first = text.lines().find(|line| line.starts_with('>'));
        players
            .chain(first)
            .map(|line| line.trim_end().to_string())
            .collect()
    };
    head(gcg) == head(edited)
}

impl AppState {
    /// Follows the analysis of the turn at event `at` to its end: its
    /// ranked choices and how it ended, or `None` without results. While
    /// the turn shown is `at`, its events show in the tab of its `kind`,
    /// as an analysis of the turn's own does.
    async fn follow_turn(
        mut self,
        handle: std::rc::Rc<AnalysisHandle>,
        tab_id: crate::game_tabs::TabId,
        at: usize,
        turn: &TurnRequest,
    ) -> Option<(Vec<Choice>, SimStatus, Option<Inference>)> {
        let TurnRequest {
            kind, key, request, ..
        } = turn;
        let kind = *kind;
        let tab = EngineTab::of(kind);
        let (limit_seconds, infers, limit_after_inference) = match request {
            AnalysisRequest::Sim(params) => {
                let infers = params.inference == Some(true);
                let counts = params.time_limit_includes_inference;
                (
                    if counts { params.seconds } else { 0 },
                    infers,
                    infers && !counts,
                )
            }
            _ => (0, false, false),
        };
        // Whether the tab shows this analysis yet: from its first event
        // after the turn shown became `at`.
        let mut showing = false;
        let events = handle.events();
        while let Ok(event) = events.recv().await {
            let here = *self.cursor.peek() == at
                && self.review.peek().is_some()
                && self.game_tabs.peek().live == tab_id;
            if here {
                let fresh = !showing;
                self.in_tab(tab, || {
                    if fresh {
                        self.choices.set(Vec::new());
                        self.selected.set(None);
                        let (meter_seconds, meter_iterations) = crate::state::meter_limits(request);
                        self.sim.set(SimStatus {
                            kind,
                            running: true,
                            limit_seconds,
                            infers,
                            limit_after_inference,
                            kept_key: Some(key.clone()),
                            meter_seconds,
                            meter_iterations,
                            ..SimStatus::default()
                        });
                    }
                    self.show_analysis_event(event.clone());
                });
            }
            showing = here;
            let (snapshot, ended) = match event {
                AnalysisEvent::Finished(result) => (result.snapshot, "finished"),
                AnalysisEvent::Stopped(Some(result)) => (result.snapshot, "stopped"),
                AnalysisEvent::Stopped(None) | AnalysisEvent::Failed(_) => return None,
                _ => continue,
            };
            let choices = snapshot_choices(&snapshot);
            let mut status = SimStatus {
                iterations: snapshot.iterations,
                seconds: snapshot.seconds,
                infers,
                inference_seconds: snapshot.inference_seconds,
                ..SimStatus::default()
            };
            if let Some(endgame) = &snapshot.endgame {
                status.depth = endgame.depth;
                status.searched_out = endgame.status == "finished";
                status.elapsed = endgame.elapsed;
            }
            if let Some(peg) = &snapshot.peg {
                status.depth = peg.depth;
                status.stage = peg.stage;
                status.completed = peg.completed;
                status.total = peg.total;
                status.searched_out = peg.done;
            }
            status.ended = Some(ended.to_string());
            return Some((choices, status, snapshot.inference));
        }
        None
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::state::{EndgameChoice, PegChoice};
    use magpie_client::types::{Direction, Move, MoveKind};

    #[test]
    fn a_turns_own_spread_solve_is_taken_once_it_ran_to_its_end() {
        let keys = own_analysis_keys("CSW24|cgp|AEINRST|peg|");
        assert_eq!(
            keys,
            [
                ("CSW24|cgp|AEINRST|peg|hidden".to_string(), false),
                ("CSW24|cgp|AEINRST|pegspread|".to_string(), true),
                ("CSW24|cgp|AEINRST|pegspread|hidden".to_string(), true),
            ]
        );
        // Only a pre-endgame has one.
        assert_eq!(own_analysis_keys("CSW24|cgp|AEINRST|sim2|").len(), 1);
        let ended = |ended: Option<&str>| SimStatus {
            ended: ended.map(String::from),
            ..SimStatus::default()
        };
        // As the tab's own analyses say it, and as Analyze game's do.
        assert!(ran_to_its_end(&ended(Some("PEG finished"))));
        assert!(ran_to_its_end(&ended(Some("finished"))));
        assert!(!ran_to_its_end(&ended(Some("PEG stopped"))));
        assert!(!ran_to_its_end(&ended(None)));
    }

    fn play(text: &str, equity: f64, win: f64, rank: usize) -> Choice {
        Choice {
            mv: Move {
                text: text.into(),
                ucgi: text.into(),
                kind: MoveKind::Place,
                score: 0,
                equity,
                leave: String::new(),
                leave_value: None,
                pat: None,
                raw_equity: None,
                row: Some(7),
                // Each play on squares of its own: its own key.
                col: Some(rank as u8),
                dir: Some(Direction::Horizontal),
                tiles: text.chars().map(|c| c.to_string()).collect(),
            },
            rank: Some(rank),
            win_pct: Some(win),
            sim_equity: Some(win),
            win_error: None,
            utility: None,
            utility_error: None,
            equity_error: None,
            rollouts: 100,
            dominated_by: None,
            plain_gap: None,
            plies: Vec::new(),
            endgame: None,
            peg: None,
        }
    }

    const RULES: GradeRules = GradeRules {
        spread: 0,
        bag: 20,
        endgame_spread: false,
        sized: true,
        phony: false,
    };

    fn grade_of(choices: &[Choice], played: usize) -> Grade {
        let key = choices[played].mv.key();
        grade_turn(choices, &key, RULES).unwrap().grade
    }

    #[test]
    fn a_live_games_new_turns_keep_it_the_same_game() {
        let gcg = "#player1 a A\n#player2 b B\n>a: ABC 8H CAB +14 14\n";
        let grown = format!("{gcg}>b: DEF 9H FED +20 20\n#note good\n");
        assert!(same_game_grown(gcg, gcg));
        assert!(same_game_grown(gcg, &grown));
        assert!(!same_game_grown(&grown, gcg));
        let other = "#player1 a A\n#player2 b B\n>a: ABC 8G CAB +14 14\n>b: DEF 9H FED +20 20\n";
        assert!(!same_game_grown(gcg, other));
        let others = "#player1 c C\n#player2 b B\n>a: ABC 8H CAB +14 14\n";
        assert!(!same_game_grown(gcg, others));
        // A challenge bonus put in: the same game, edited, not grown.
        let bonus = format!("{gcg}>a:  (challenge) +5 19\n>b: DEF 9H FED +20 20\n");
        let edited = "#player1 a A\n#player2 b B\n>a: ABC 8H CAB +14 14\n>a:  (challenge) +5 19\n";
        assert!(same_game(&bonus, edited));
        assert!(!same_game_grown(&bonus, edited));
        assert!(!same_game(gcg, others));
    }

    #[test]
    fn a_missed_bingo_is_a_best_bingo_with_no_bingo_played() {
        // The play's tiles are its text's letters: seven make a bingo.
        let choices = vec![
            play("RETAINS", 30.0, 60.0, 1),
            play("NASTIER", 29.0, 59.9, 2),
            play("STAIR", 28.0, 55.0, 3),
        ];
        let missed = |played: usize| {
            let key = choices[played].mv.key();
            grade_turn(&choices, &key, RULES).unwrap().missed_bingo
        };
        assert!(!missed(0));
        // Another bingo is no missed bingo, though not the best.
        assert!(!missed(1));
        assert!(missed(2));
        let key = choices[2].mv.key();
        let summary = grade_turn(&choices, &key, RULES)
            .unwrap()
            .summary(crate::notation::Notation::Standard);
        assert!(summary.contains("missed bingo"), "{summary}");
        // No bingo best, no missed bingo.
        let plain = vec![play("STAIR", 30.0, 60.0, 1), play("TARS", 29.0, 50.0, 2)];
        let key = plain[1].mv.key();
        assert!(!grade_turn(&plain, &key, RULES).unwrap().missed_bingo);
    }

    #[test]
    fn win_lost_grades_the_move_on_macondos_scale() {
        let choices = vec![
            play("A", 30.0, 60.0, 1),
            play("B", 29.0, 59.8, 2),
            play("C", 28.0, 58.0, 3),
            play("D", 27.0, 55.0, 4),
            play("E", 26.0, 50.0, 5),
        ];
        assert_eq!(grade_of(&choices, 0), Grade::Optimal);
        // Under 0.25% is optimal; up to 3 small, up to 7 medium.
        assert_eq!(grade_of(&choices, 1), Grade::Optimal);
        assert_eq!(grade_of(&choices, 2), Grade::Small);
        assert_eq!(grade_of(&choices, 3), Grade::Medium);
        assert_eq!(grade_of(&choices, 4), Grade::Large);
        let without_sizes = GradeRules {
            sized: false,
            ..RULES
        };
        let key = choices[3].mv.key();
        assert_eq!(
            grade_turn(&choices, &key, without_sizes).unwrap().grade,
            Grade::Mistake
        );
    }

    #[test]
    fn adjusted_equity_counts_win_lost_where_equity_was_kept() {
        let mut choices = vec![
            play("A", 0.0, 60.0, 1),
            play("B", 0.0, 55.0, 2),
            play("C", 0.0, 50.0, 3),
        ];
        for (choice, (win, equity)) in
            choices
                .iter_mut()
                .zip([(60.0, 30.0), (55.0, 33.0), (50.0, 24.0)])
        {
            choice.win_pct = Some(win);
            choice.sim_equity = Some(equity);
        }
        assert_eq!(
            adjusted_equities(&choices),
            [Some(30.0), Some(30.0 - 5.0 * WIN_TO_EQUITY), Some(24.0)]
        );
    }

    #[test]
    fn adjusted_equity_lost_counts_win_lost_where_equity_was_kept() {
        let mut choices = vec![
            play("A", 0.0, 60.0, 1),
            play("B", 0.0, 58.0, 2),
            play("C", 0.0, 55.0, 3),
        ];
        choices[0].sim_equity = Some(30.0);
        // B kept more equity than A, but less win %.
        choices[1].sim_equity = Some(33.0);
        choices[2].sim_equity = Some(24.0);
        let lost = |played: usize| {
            let key = choices[played].mv.key();
            let grade = grade_turn(&choices, &key, RULES).unwrap();
            (grade.equity_lost, grade.adjusted_equity_lost)
        };
        assert_eq!(lost(0), (Some(0.0), Some(0.0)));
        let (equity, adjusted) = lost(1);
        assert_eq!(equity, Some(0.0));
        assert!((adjusted.unwrap() - 2.0 * WIN_TO_EQUITY).abs() < 1e-9);
        assert_eq!(lost(2), (Some(6.0), Some(6.0)));
        // A pre-endgame solve's play that kept more equity but less win %
        // lost no equity: only a sim's turns count win % as equity.
        let mut solved = choices.clone();
        for choice in &mut solved {
            choice.peg = Some(PegChoice {
                spread: choice.sim_equity,
                record: String::new(),
                depth: 1,
                cut: false,
                outcomes: None,
            });
        }
        let key = solved[1].mv.key();
        let grade = grade_turn(&solved, &key, RULES).unwrap();
        assert_eq!(grade.kind, AnalysisKind::Peg);
        assert_eq!(grade.adjusted_equity_lost, Some(0.0));
    }

    #[test]
    fn an_optimal_play_far_down_the_plain_static_ranking_is_great_or_brilliant() {
        let mut choices = vec![play("A", 10.0, 70.0, 1), play("B", 40.0, 60.0, 2)];
        choices[0].plain_gap = Some(12.0);
        assert_eq!(grade_of(&choices, 0), Grade::Great);
        choices[0].plain_gap = Some(20.0);
        assert_eq!(grade_of(&choices, 0), Grade::Brilliant);
        choices[0].plain_gap = Some(9.9);
        assert_eq!(grade_of(&choices, 0), Grade::Optimal);
        // A play graded optimal earns a mark though it isn't the best; a
        // mistake doesn't.
        choices[1].plain_gap = Some(30.0);
        assert_eq!(grade_of(&choices, 1), Grade::Large);
        let mut close = vec![play("A", 10.0, 70.0, 1), play("B", 40.0, 69.8, 2)];
        close[1].plain_gap = Some(12.0);
        assert_eq!(grade_of(&close, 1), Grade::Great);
        close[1].plain_gap = Some(25.0);
        assert_eq!(grade_of(&close, 1), Grade::Brilliant);
        // A phony, graded as challenged off, is never a brilliancy.
        let phony = GradeRules {
            phony: true,
            ..RULES
        };
        let key = close[1].mv.key();
        assert_eq!(
            grade_turn(&close, &key, phony).unwrap().grade,
            Grade::Optimal
        );
    }

    #[test]
    fn pre_endgame_and_endgame_plays_far_down_the_plain_static_ranking_are_marked() {
        let peg = |spread: Option<f64>| PegChoice {
            spread,
            record: String::new(),
            depth: 1,
            cut: false,
            outcomes: None,
        };
        let late = GradeRules { bag: 3, ..RULES };
        let grade = |choices: &[Choice], index: usize, rules: GradeRules| {
            grade_turn(choices, &choices[index].mv.key(), rules)
                .unwrap()
                .grade
        };
        // A pre-endgame play as good as the best by win %, well behind it
        // by plain static equity.
        let mut solved = vec![play("A", 0.0, 60.0, 1), play("B", 0.0, 59.9, 2)];
        for choice in &mut solved {
            choice.sim_equity = None;
            choice.peg = Some(peg(None));
        }
        solved[0].plain_gap = Some(22.0);
        assert_eq!(grade(&solved, 0, late), Grade::Brilliant);
        solved[1].plain_gap = Some(12.0);
        assert_eq!(grade(&solved, 1, late), Grade::Great);
        // With the result all but certain, many plays win as surely: one is
        // marked only for losing no spread its solve found.
        solved[0].win_pct = Some(100.0);
        solved[1].win_pct = Some(100.0);
        assert_eq!(grade(&solved, 1, late), Grade::Optimal);
        solved[0].peg = Some(peg(Some(30.0)));
        solved[1].peg = Some(peg(Some(24.0)));
        assert_eq!(grade(&solved, 1, late), Grade::Optimal);
        solved[1].peg = Some(peg(Some(29.5)));
        assert_eq!(grade(&solved, 1, late), Grade::Great);

        // An endgame's best line, well behind by plain static equity.
        let line = |value| EndgameChoice {
            value,
            line: Vec::new(),
            exact: 0,
            depth: 0,
            provisional: false,
        };
        let mut best = play("A", 0.0, 0.0, 1);
        best.win_pct = None;
        best.endgame = Some(line(20));
        best.plain_gap = Some(25.0);
        let mut keeps = play("B", 0.0, 0.0, 2);
        keeps.win_pct = None;
        keeps.endgame = Some(line(10));
        keeps.plain_gap = Some(25.0);
        let endgame = vec![best, keeps];
        let rules = GradeRules {
            spread: 50,
            bag: 0,
            ..RULES
        };
        let turn = grade_turn(&endgame, &endgame[0].mv.key(), rules).unwrap();
        assert_eq!(turn.grade, Grade::Brilliant);
        assert_eq!(turn.plain_gap, Some(25.0));
        // B keeps the win, optimal on the result alone, but loses 10 spread:
        // no brilliancy.
        let turn = grade_turn(&endgame, &endgame[1].mv.key(), rules).unwrap();
        assert_eq!(turn.grade, Grade::Optimal);
        assert_eq!(turn.plain_gap, None);
    }

    #[test]
    fn a_sim_play_in_a_certain_result_is_marked_only_for_losing_no_equity() {
        // Late (few tiles in the bag), so graded on win %, and every play
        // wins all but surely: as good as the best by win %, all optimal.
        let late = GradeRules { bag: 5, ..RULES };
        let mut choices = vec![
            play("A", 40.0, 99.9, 1),
            play("B", 10.0, 99.8, 2),
            play("C", 45.0, 99.7, 3),
        ];
        choices[0].sim_equity = Some(40.0);
        choices[1].sim_equity = Some(10.0);
        choices[2].sim_equity = Some(45.0);
        for choice in &mut choices {
            choice.plain_gap = Some(25.0);
        }
        let grade = |choices: &[Choice], index: usize| {
            grade_turn(choices, &choices[index].mv.key(), late)
                .unwrap()
                .grade
        };
        // B loses 35 equity on the most any play had: no brilliancy.
        assert_eq!(grade(&choices, 1), Grade::Optimal);
        // A, the best by win %, loses 5 on C: none either.
        assert_eq!(grade(&choices, 0), Grade::Optimal);
        // C has the most equity.
        assert_eq!(grade(&choices, 2), Grade::Brilliant);
        // A result still in doubt marks by win % alone.
        for (choice, win) in choices.iter_mut().zip([60.0, 59.9, 59.8]) {
            choice.win_pct = Some(win);
        }
        assert_eq!(grade(&choices, 1), Grade::Brilliant);
    }

    #[test]
    fn a_decided_game_grades_by_equity() {
        let mut choices = vec![play("A", 30.0, 99.9, 1), play("B", 29.0, 99.5, 2)];
        choices[0].sim_equity = Some(40.0);
        choices[1].sim_equity = Some(5.0);
        assert_eq!(grade_of(&choices, 1), Grade::Large);
        choices[1].sim_equity = Some(20.0);
        assert_eq!(grade_of(&choices, 1), Grade::Medium);
        choices[1].sim_equity = Some(35.0);
        assert_eq!(grade_of(&choices, 1), Grade::Small);
        choices[1].sim_equity = Some(39.5);
        assert_eq!(grade_of(&choices, 1), Grade::Optimal);
        // With a small bag the game isn't decided: win % lost grades it.
        let key = choices[1].mv.key();
        let late = GradeRules { bag: 5, ..RULES };
        assert_eq!(
            grade_turn(&choices, &key, late).unwrap().grade,
            Grade::Small
        );
    }

    #[test]
    fn analyze_game_reuses_a_turns_own_analysis_only_when_set_to() {
        let best = play("A", 0.0, 60.0, 1);
        let made = play("B", 0.0, 55.0, 2);
        let other = play("C", 0.0, 50.0, 3);
        let analysis = |choices: Vec<Choice>, own: bool| SavedAnalysis {
            choices,
            status: SimStatus::default(),
            inference: None,
            own,
        };
        let played = made.mv.key();
        let with_made = analysis(vec![best.clone(), made.clone()], true);
        let without = analysis(vec![best.clone(), other], true);
        // The turn's own sim, with the move played: reused when set to.
        assert!(takes_kept(&with_made, true, &played));
        assert!(!takes_kept(&with_made, false, &played));
        // Without the move played it can't grade the turn.
        assert!(!takes_kept(&without, true, &played));
        // The move played there, but not valued (a sim that never got to
        // it): no grade either.
        let mut unvalued = made.clone();
        unvalued.win_pct = None;
        assert!(!takes_kept(
            &analysis(vec![best.clone(), unvalued], true),
            true,
            &played
        ));
        // Analyze game's own, or one kept before analyses were marked, is
        // always taken.
        assert!(takes_kept(
            &analysis(vec![best, made], false),
            false,
            &played
        ));
    }

    #[test]
    fn an_endgames_points_limits_are_the_win_limits_converted() {
        let grades: Vec<Grade> = [0, 1, 7, 8, 16, 17]
            .into_iter()
            .map(endgame_points_grade)
            .collect();
        assert_eq!(
            grades,
            [
                Grade::Optimal,
                Grade::Small,
                Grade::Small,
                Grade::Medium,
                Grade::Medium,
                Grade::Large
            ]
        );
    }

    #[test]
    fn an_endgame_grades_by_result_and_with_spread_on_by_spread() {
        let line = |value| EndgameChoice {
            value,
            line: Vec::new(),
            exact: 0,
            depth: 0,
            provisional: false,
        };
        let mut best = play("A", 0.0, 0.0, 1);
        best.win_pct = None;
        best.endgame = Some(line(20));
        let mut close = play("B", 0.0, 0.0, 2);
        close.win_pct = None;
        close.endgame = Some(line(10));
        let mut losing = play("C", 0.0, 0.0, 3);
        losing.win_pct = None;
        losing.endgame = Some(line(-2));
        let choices = vec![best, close, losing];
        let grade = |index: usize, spread: i32, endgame_spread: bool| {
            let rules = GradeRules {
                spread,
                bag: 0,
                endgame_spread,
                sized: true,
                phony: false,
            };
            grade_turn(&choices, &choices[index].mv.key(), rules)
                .unwrap()
                .grade
        };
        assert_eq!(grade(0, 0, false), Grade::Optimal);
        // On the result alone, B keeps the win.
        assert_eq!(grade(1, 0, false), Grade::Optimal);
        // Graded on points, its 10 lost are a mistake: 7 is 3% win at
        // 2.26 points a percent, 16 is 7%.
        assert_eq!(grade(1, 0, true), Grade::Medium);
        // From 0, C loses the game that A wins.
        assert_eq!(grade(2, 0, false), Grade::Large);
        // Far ahead, C still wins: graded by the 22 points it costs.
        assert_eq!(grade(2, 100, false), Grade::Optimal);
        assert_eq!(grade(2, 100, true), Grade::Large);
        // The spread lost is the equity lost, however the result grades.
        let lost = grade_turn(
            &choices,
            &choices[2].mv.key(),
            GradeRules {
                spread: 100,
                bag: 0,
                endgame_spread: false,
                sized: true,
                phony: false,
            },
        )
        .unwrap();
        assert_eq!(lost.spread_lost, Some(22));
        assert_eq!(lost.equity_lost, Some(22.0));
        assert_eq!(lost.adjusted_equity_lost, Some(22.0));
        // Far ahead, C still wins: no win % lost.
        assert_eq!(lost.win_lost, Some(0.0));
        // From 0, C loses the game A wins, and B ties from 10 down.
        let from = |index: usize, spread: i32| {
            let rules = GradeRules {
                spread,
                bag: 0,
                endgame_spread: true,
                sized: true,
                phony: false,
            };
            grade_turn(&choices, &choices[index].mv.key(), rules)
                .unwrap()
                .win_lost
        };
        assert_eq!(from(2, 0), Some(100.0));
        assert_eq!(from(1, -10), Some(50.0));
        assert_eq!(from(0, -10), Some(0.0));
    }

    #[test]
    fn the_late_games_method_follows_the_bag() {
        let plan = SimPlan::MC_THEN_RLAMC;
        assert_eq!(plan.at(14, 14), SimMethod::Rlamc);
        assert_eq!(plan.at(15, 14), SimMethod::Mc);
        assert_eq!(plan.with_lamc().at(15, 14), SimMethod::Lamc);
        assert_eq!(SimPlan::RLAMC.at(80, 14), SimMethod::Rlamc);
        assert_eq!(SimPlan::MC.at(0, 14), SimMethod::Mc);
    }

    #[test]
    fn every_pair_of_methods_is_saved_and_read_back() {
        for early in SimMethod::ALL {
            for late in SimMethod::ALL {
                let plan = SimPlan { early, late };
                let saved = serde_json::to_string(&plan).unwrap();
                assert_eq!(serde_json::from_str::<SimPlan>(&saved).unwrap(), plan);
            }
        }
        let saved = |plan: SimPlan| String::from(plan);
        assert_eq!(saved(SimPlan::MC_THEN_RLAMC), "mcThenRlamc");
        assert_eq!(saved(SimPlan::MC), "mc");
        // Reports made before keep counting.
        assert_eq!(SimPlan::MC.key(), "Off");
        assert_eq!(SimPlan::MC_THEN_RLAMC.key(), "MC then RLAMC");
    }
}
