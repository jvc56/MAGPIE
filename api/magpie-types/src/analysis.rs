use crate::moves::Move;
use serde::{Deserialize, Serialize};
use std::collections::BTreeMap;

/// More MAGPIE settings for an analysis, by name without the dash (`"sw"`
/// for `-sw`), each set before it runs. The engine takes only the settings
/// it allows for the analysis's kind, with plain values, and refuses the
/// request otherwise. MAGPIE keeps settings between commands, so a client
/// that sends one should send it with every analysis of that kind.
pub type EngineOptions = BTreeMap<String, String>;

/// Simulation settings.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct SimParams {
    pub plies: u32,
    /// Stop after this many iterations; 0 for no limit.
    pub iterations: u64,
    /// Stop after this many seconds; 0 for no limit.
    pub seconds: u64,
    /// How many candidate moves to simulate.
    pub num_plays: u32,
    pub seed: u64,
    /// The rack to simulate for; `None` uses the record's.
    pub rack: Option<String>,
    /// Whether to infer the opponent's leave first; `None` uses the
    /// engine's setting. The computer's moves don't infer (D47).
    #[serde(default)]
    pub inference: Option<bool>,
    /// The move played here, in review: kept a candidate to the end.
    #[serde(default)]
    pub played: Option<String>,
    /// The tiles seen on the opponent's rack, dealt them in every rollout;
    /// `None` deals the ones the record knows from their phonies, and an
    /// empty string none.
    #[serde(default)]
    pub opponent_rack: Option<String>,
    /// The candidates to simulate (engine notation); empty: the best
    /// `num_plays` by static equity.
    #[serde(default)]
    pub moves: Vec<String>,
    /// Moves added to the candidates and never pruned.
    #[serde(default)]
    pub keep: Vec<String>,
    /// Whether `seconds` counts the inference before the sim, which then
    /// gets what is left, and at least a moment (D42, D47).
    #[serde(default)]
    pub time_limit_includes_inference: bool,
    /// Whether to keep each play's heat maps, which `Engine::heat_map`
    /// reads; they cost the sim about 2% of its speed.
    #[serde(default)]
    pub heat_map: bool,
    /// How some candidates are simmed besides being played: with a
    /// challenge bonus, or challenged off.
    #[serde(default)]
    pub adjustments: Vec<SimAdjustment>,
    #[serde(default)]
    pub options: EngineOptions,
}

/// How a sim treats one of its candidates besides playing it: `bonus`
/// points added to its score in every rollout (a challenge bonus, as if
/// it scored that much more), or, `challenged_off`, rolled out as a pass
/// that shows its tiles to the opponent, whose searches (RLAMC's) then
/// deal them to the player.
#[derive(Clone, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct SimAdjustment {
    /// The candidate, in engine notation.
    #[serde(rename = "move")]
    pub mv: String,
    #[serde(default, skip_serializing_if = "is_zero")]
    pub bonus: u32,
    #[serde(default, skip_serializing_if = "std::ops::Not::not")]
    pub challenged_off: bool,
}

fn is_zero(value: &u32) -> bool {
    *value == 0
}

impl Default for SimParams {
    fn default() -> Self {
        SimParams {
            plies: 2,
            iterations: 0,
            seconds: 0,
            num_plays: 15,
            seed: 0,
            rack: None,
            inference: None,
            played: None,
            opponent_rack: None,
            moves: Vec::new(),
            keep: Vec::new(),
            time_limit_includes_inference: false,
            heat_map: false,
            adjustments: Vec::new(),
            options: EngineOptions::new(),
        }
    }
}

/// Endgame settings: an exact search of a position with the bag empty.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct EndgameParams {
    /// The search depth, in moves (at most 25).
    pub plies: u32,
    /// How many of the best lines to report.
    pub lines: u32,
    /// Stop after this many seconds; 0 for no limit.
    pub seconds: u64,
    /// The rack of the player to move; `None` uses the record's.
    pub rack: Option<String>,
    /// The move played here, in review: the solve values it too.
    #[serde(default)]
    pub played: Option<String>,
    /// The only moves to rank, when not empty (`played` is then ignored).
    #[serde(default)]
    pub moves: Vec<String>,
    #[serde(default)]
    pub options: EngineOptions,
}

impl Default for EndgameParams {
    fn default() -> Self {
        EndgameParams {
            plies: 25,
            lines: 5,
            seconds: 0,
            rack: None,
            played: None,
            moves: Vec::new(),
            options: EngineOptions::new(),
        }
    }
}

/// Pre-endgame settings: a solve over every order the last few tiles in the
/// bag (1 to 4) can be drawn in.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct PegParams {
    /// Stop after this many seconds, which solves in stages that deepen as
    /// time allows; 0 solves completely, which can take minutes.
    pub seconds: u64,
    /// The rack of the player to move; `None` uses the record's.
    pub rack: Option<String>,
    /// The move played here, in review: kept through every stage.
    #[serde(default)]
    pub played: Option<String>,
    /// The tiles seen on the opponent's rack, theirs in every scenario;
    /// `None` gives them the ones the record knows from their phonies, and
    /// an empty string none.
    #[serde(default)]
    pub opponent_rack: Option<String>,
    /// The only moves to solve, when not empty (`played` is then ignored).
    #[serde(default)]
    pub moves: Vec<String>,
    /// Whether to keep each move's draw outcomes, and the checkpoint a
    /// resumed solve needs; `None` keeps them. MAGPIE's own moves don't.
    #[serde(default)]
    pub outcomes: Option<bool>,
    /// Carry on from the last solve's checkpoint, with its candidates (the
    /// same position).
    #[serde(default)]
    pub resume: bool,
    /// Solve every endgame for its exact spread: the plays still rank by
    /// win%, their exact mean spreads breaking its ties, as in a game too
    /// far gone for win% to tell the plays apart. Off, the solve looks only
    /// for wins.
    #[serde(default)]
    pub spread: bool,
    #[serde(default)]
    pub options: EngineOptions,
}

/// A sim play's heat maps: for each ply of its rollouts (the reply, then
/// the next turn, ...), how often its moves put a tile on each square.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct HeatMap {
    /// The board's size: each list holds `dim * dim` counts, row by row.
    pub dim: usize,
    pub rollouts: u64,
    pub plies: Vec<HeatMapPly>,
}

/// One ply's counts: the moves it counted (passes, exchanges and plays;
/// fewer than the rollouts, which don't all count their plies), and the
/// squares all of them, and its bingos, put tiles on.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct HeatMapPly {
    pub moves: u64,
    pub all: Vec<u64>,
    pub bingo: Vec<u64>,
}

/// A move's outcomes over the orders the bag can be drawn in, from a
/// pre-endgame solve.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct PegOutcomes {
    /// The endgame depth they were solved to; 0 for the quick first pass.
    pub depth: i32,
    pub rows: Vec<PegOutcome>,
}

/// One draw: the tiles the mover draws, the ones left for the opponent,
/// how many of the possible draws go this way, and the final margin for
/// the mover (with the line, when known).
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct PegOutcome {
    pub drawn: String,
    pub remaining: String,
    pub weight: i64,
    pub margin: i32,
    #[serde(default)]
    pub pv: String,
    /// How many of the line's moves the endgame search found; the rest
    /// play it out to the game's end greedily, as the search values the
    /// positions where it stops. 0 for all of them (or an older engine).
    #[serde(default)]
    pub searched: usize,
    /// The spread the line ends with for the mover: the draw's spread when
    /// the solve finds spreads, an estimate of it when it looks only for
    /// wins (whose margin is then a bound).
    #[serde(default, rename = "lineSpread")]
    pub line_spread: Option<i32>,
    /// Where the search stopped, as a CGP, when the line goes on past it
    /// before the game's end: `Engine::solve_line` solves the rest exactly.
    #[serde(default, rename = "stopCgp")]
    pub stop_cgp: Option<String>,
    /// The mover's spread at `stop_cgp`, and whether the mover is to move
    /// there.
    #[serde(default, rename = "stopSpread")]
    pub stop_spread: i32,
    #[serde(default, rename = "stopMoverToMove")]
    pub stop_mover_to_move: bool,
    /// The draw's own endgame, as a CGP: the position after the play and
    /// the draw, the bag empty, that the solve searched this draw from;
    /// `None` for a draw that leaves tiles in the bag (or an older engine).
    /// The solve may have looked only for a win there, or searched only a
    /// few moves deep: `Engine::solve_line` solves it exactly.
    #[serde(default, rename = "startCgp")]
    pub start_cgp: Option<String>,
    /// The mover's spread at `start_cgp`, and whether the mover is to move
    /// there.
    #[serde(default, rename = "startSpread")]
    pub start_spread: i32,
    #[serde(default, rename = "startMoverToMove")]
    pub start_mover_to_move: bool,
}

/// An endgame solved exactly (`Engine::solve_line`): its best line from a
/// pre-endgame draw's position, or from where a draw's line's search
/// stopped.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
pub struct SolvedLine {
    /// Whether the search finished (else its time ran out, and the line is
    /// the best it found).
    #[serde(default)]
    pub status: String,
    #[serde(default)]
    pub lines: Vec<EndgameLine>,
}

/// Inference settings: what the player who just moved most likely kept,
/// from the play they made.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct InferParams {
    #[serde(default)]
    pub options: EngineOptions,
    /// The rack of the player on turn, who watched the play inferred;
    /// `None` uses the record's. The belief network infers only with it
    /// known, and the record has none at its last turn.
    #[serde(default)]
    pub rack: Option<String>,
}

/// A play chosen as the play chooser chooses one in a game: a sim while
/// the bag is large, the pre-endgame solve while it is small and the
/// endgame solve once it is empty. How each searches is up to the chooser,
/// but where its own settings (`pcrlamc` and the like) in `options` say. Give
/// each every time: one left out isn't reset.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ChooseParams {
    /// A sim's seconds, when there is no clock.
    pub seconds: u64,
    /// A pre-endgame solve's and an endgame solve's; `None`: a sim's.
    #[serde(default)]
    pub peg_seconds: Option<u64>,
    #[serde(default)]
    pub endgame_seconds: Option<u64>,
    /// The chooser's clock: it budgets each play's time from what is left.
    #[serde(default)]
    pub clock: Option<ChooseClock>,
    /// The rack of the player to move; `None` uses the record's.
    pub rack: Option<String>,
    #[serde(default)]
    pub options: EngineOptions,
}

/// A player's clock, in seconds: what they have used of its total, and what
/// each of their plays adds to it. With all of it used, they are in overtime.
#[derive(Clone, Copy, Debug, Default, PartialEq, Serialize, Deserialize)]
pub struct ChooseClock {
    pub used: f64,
    pub total: f64,
    #[serde(default)]
    pub increment: u64,
}

/// Whether the player not on turn challenges a play the player on turn
/// announces, as the play chooser decides in a game: never a valid play,
/// and a phony only when the game is worth more to them with it taken off.
/// They know only the play's tiles of the rack.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct ChallengeParams {
    /// The play, in the engine's notation (its `ucgi`).
    #[serde(rename = "move")]
    pub mv: String,
    /// At most this many seconds, when there is no clock; 0 for the
    /// chooser's default (5).
    pub seconds: u64,
    /// The challenger's clock, as it runs while they decide: they take a
    /// part of the time for their next play, 2 seconds at most.
    #[serde(default)]
    pub clock: Option<ChooseClock>,
    /// The rack of the player who announces it; `None` uses the record's.
    pub rack: Option<String>,
    /// The challenger's own rack, which the game is worth to them by.
    /// Without it they can't judge a phony, and challenge every one.
    #[serde(default)]
    pub challenger_rack: Option<String>,
    #[serde(default)]
    pub options: EngineOptions,
}

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub enum AnalysisRequest {
    Sim(SimParams),
    Endgame(EndgameParams),
    Peg(PegParams),
    Infer(InferParams),
    Choose(ChooseParams),
    Challenge(ChallengeParams),
}

/// The play chooser's play, and the seconds it budgeted for its search.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct ChosenMove {
    pub mv: Move,
    pub budget: f64,
    pub report: ChooseReport,
}

/// How the play chooser chose a play, by its own account.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(default, rename_all = "camelCase")]
pub struct ChooseReport {
    /// "sim", "peg", "endgame", "static" (no time to search, or the search
    /// ended before it had chosen) or "book" (the opening book).
    pub search: String,
    pub seconds: f64,
    /// Whether it inferred the opponent's tiles for a sim, and whether the
    /// belief networks guessed them, for a sim or a pre-endgame.
    pub inferred: bool,
    pub belief: bool,
    /// A sim's size, rollouts and methods, and whether it ended early with
    /// every other play ruled out. No plays: there was only one legal play.
    pub plays: u32,
    pub plies: u32,
    pub rollouts: u64,
    pub lamc: bool,
    pub rlamc: bool,
    pub census: bool,
    pub stopped_early: bool,
    /// Whether a pre-endgame solve looked ahead again after plays that leave
    /// tiles in the bag.
    pub nested: bool,
    /// An endgame's depth, and whether it was solved to the end.
    pub depth: i32,
    pub solved: bool,
}

/// The play chooser's verdict on an announced play.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
pub struct ChallengeVerdict {
    /// Whether the play forms a word the chooser's lexicon lacks.
    pub phony: bool,
    /// Whether the chooser challenges it off.
    pub challenge: bool,
}

/// A leave the inferred player may have kept.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct InferredLeave {
    pub leave: String,
    /// For an exchange: the tiles thrown back.
    #[serde(default)]
    pub exchanged: Option<String>,
    /// How likely, in percent.
    pub pct: f64,
    /// How many draws give it.
    pub draws: u64,
    /// Its leave value, in points.
    pub equity: f64,
}

/// How likely a letter is among the inferred player's tiles.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct LetterOdds {
    pub letter: String,
    /// The chance they kept at least one, in percent, given their play.
    pub pct: f64,
    /// The same chance for a random draw.
    pub random_pct: f64,
}

/// What an inference found.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct Inference {
    /// The tiles they played, or empty for an exchange.
    pub played: String,
    /// How many they exchanged; 0 for a play.
    pub exchanged: u32,
    pub score: i32,
    /// How many racks fit the play; 0 when none does (their play was far
    /// from their best with every rack).
    pub racks: u64,
    pub leaves: Vec<InferredLeave>,
    pub letters: Vec<LetterOdds>,
    /// What it says of their tiles and of the bag, in a few measures; `None`
    /// when it weighed no racks, or from an engine that doesn't summarize.
    #[serde(default)]
    pub summary: Option<InferenceSummary>,
    /// Which inference made it: Zeroberry's belief network (`-ibelief`) or
    /// MAGPIE's own. `None` from an engine before the belief network, whose
    /// inferences are all MAGPIE's.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub source: Option<InferenceSource>,
    /// Why the belief network, turned on, wasn't used, in words: MAGPIE's
    /// own inference made it instead.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub fallback: Option<String>,
    /// The tiles the inferred player is known to hold from a phony they
    /// took back, as letters (`?` a blank); empty when none. With known
    /// tiles, `leaves` are whole racks that include them, and `letters`'
    /// chances are over the whole rack.
    #[serde(default, skip_serializing_if = "String::is_empty")]
    pub known: String,
}

/// Which inference made an [`Inference`].
#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum InferenceSource {
    /// Zeroberry's belief network (a C port of int3/zeroberry's; weights
    /// MIT, Jez Ng).
    Belief,
    /// MAGPIE's own inference.
    Magpie,
    /// A source this version doesn't know.
    #[serde(other)]
    Other,
}

impl Inference {
    /// Whether Zeroberry's belief network made it.
    pub fn by_belief(&self) -> bool {
        self.source == Some(InferenceSource::Belief)
    }

    /// The tiles known from a phony taken back, as letters.
    pub fn known_tiles(&self) -> Vec<String> {
        crate::letters::split_letters(&self.known)
    }
}

/// What an inference says of a group of the inferred player's tiles (the
/// ones kept, or the ones an exchange threw back), against as many tiles
/// drawn at random from the tiles they couldn't see.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct InferredTiles {
    /// How many tiles the group has.
    pub count: u32,
    /// Each letter's chance of being among them at least once, and a random
    /// draw's, in the letter distribution's order (for the tiles kept, as
    /// the inference's own `letters`).
    pub letters: Vec<LetterOdds>,
    /// Their mean value as a leave, in points, and a random draw's; `None`
    /// for a whole rack, which has no leave value.
    #[serde(default)]
    pub leave_value: Option<f64>,
    #[serde(default)]
    pub leave_value_random: Option<f64>,
    /// Their mean total face value, and a random draw's.
    pub face_value: f64,
    pub face_value_random: f64,
    /// Their mean number of vowels, and a random draw's.
    pub vowels: f64,
    pub vowels_random: f64,
}

/// A bag's tiles, by the tile.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct BagMeasures {
    pub tiles: u32,
    /// The mean value of a tile as a leave of one, in points.
    pub tile_value: f64,
    /// The mean face value of a tile.
    pub face_value: f64,
    /// The share of vowels, in percent.
    pub vowel_pct: f64,
}

/// What an inference says of the inferred player's tiles and of the bag it
/// leaves the player on turn, as the TUI shows it.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct InferenceSummary {
    /// How it weighed the racks: by softmax at this temperature, in points,
    /// or, when it is 0, by keeping those whose best play was within
    /// `margin` points of the play made.
    pub temperature: f64,
    pub margin: f64,
    /// How much the play told it about the rack, in bits: 1 more each time
    /// it halves the draws left. `None` when not known.
    #[serde(default)]
    pub telegraphed_bits: Option<f64>,
    /// The tiles kept; `None` for an exchange of the whole rack.
    #[serde(default)]
    pub kept: Option<InferredTiles>,
    /// The tiles an exchange threw back; `None` for a play.
    #[serde(default)]
    pub thrown: Option<InferredTiles>,
    /// The bag the player on turn draws from, `None` when it is empty, and a
    /// full bag to compare it with.
    #[serde(default)]
    pub bag: Option<BagMeasures>,
    pub full_bag: BagMeasures,
}

/// A move ranked by the pre-endgame solve.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct PegPlay {
    #[serde(flatten)]
    pub mv: Move,
    /// Its chance to win over the draw orders, in percent: an upper bound
    /// when `cut`; `None` before it has one.
    #[serde(default)]
    pub win_pct: Option<f64>,
    /// Its mean spread over the draw orders, in points, when known.
    #[serde(default)]
    pub spread: Option<f64>,
    /// Without `spread` (a solve that looks only for wins), the mean of the
    /// spreads its draws' lines end with: an estimate.
    #[serde(default)]
    pub spread_estimate: Option<f64>,
    /// How many draw orders it wins, ties and loses; `None` when cut.
    #[serde(default)]
    pub wins: Option<i64>,
    #[serde(default)]
    pub ties: Option<i64>,
    #[serde(default)]
    pub losses: Option<i64>,
    /// The endgame depth it was solved to, in moves; 0 for the quick first
    /// ranking.
    pub depth: i32,
    /// Stopped early, once it could not catch the best play.
    pub cut: bool,
    /// How far it is behind the best play by plain static equity (score and
    /// leave), in points: given once the solve finishes.
    #[serde(default)]
    pub plain_static_gap: Option<f64>,
}

/// Where a pre-endgame solve stands.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct PegStatus {
    /// The stage: 0 is the quick first ranking; each later one solves the
    /// best plays so far deeper. Negative before the first.
    pub stage: i32,
    /// The current stage's endgame depth.
    pub depth: i32,
    /// How many of the stage's plays it has solved, of how many.
    pub completed: u32,
    pub total: u32,
    pub done: bool,
    pub plays: Vec<PegPlay>,
    /// The play or plays being solved, and their draws; `None` between
    /// them and once done.
    #[serde(default)]
    pub working: Option<PegWorking>,
}

/// What a pre-endgame solve is working on: one play alone, with each of its
/// draws, or several plays at once (`at_once` of them), each with the draw
/// it is on.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct PegWorking {
    #[serde(default)]
    pub at_once: u32,
    /// The play solved alone, how long it has taken, its draws solved of
    /// all, and each draw.
    #[serde(default, rename = "move")]
    pub mv: Option<String>,
    #[serde(default)]
    pub seconds: f64,
    #[serde(default)]
    pub draws_done: u32,
    #[serde(default)]
    pub draws_total: u32,
    #[serde(default)]
    pub draws: Vec<PegDrawProgress>,
    /// The plays solved at once, the longest running first.
    #[serde(default)]
    pub plays: Vec<PegPlayProgress>,
}

/// A play solved at once with others: its draws solved of all, how long it
/// has taken, and the draw it is on, if any.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct PegPlayProgress {
    #[serde(rename = "move")]
    pub mv: String,
    #[serde(default)]
    pub draws_done: u32,
    #[serde(default)]
    pub draws_total: u32,
    #[serde(default)]
    pub seconds: f64,
    #[serde(default)]
    pub draw: Option<PegDrawProgress>,
}

/// One draw of a play being solved: its tiles (`-/W` for a pass, which
/// draws nothing and leaves W), whether it is queued, running, done or
/// stopped, its draw orders won and tied of all once done, its time, its
/// mean spread when known, and while running the endgame its search is in
/// (`depth`, root plays searched of all), or `nested` when it works through
/// later draws rather than one endgame.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct PegDrawProgress {
    pub draw: String,
    pub state: String,
    #[serde(default)]
    pub wins: i64,
    #[serde(default)]
    pub ties: i64,
    #[serde(default)]
    pub orderings: i64,
    #[serde(default)]
    pub seconds: Option<f64>,
    #[serde(default)]
    pub spread: Option<f64>,
    #[serde(default)]
    pub depth: Option<i32>,
    #[serde(default)]
    pub root_done: u32,
    #[serde(default)]
    pub root_total: u32,
    #[serde(default)]
    pub nested: bool,
}

/// A move of an endgame line.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct EndgameMove {
    #[serde(flatten)]
    pub mv: Move,
    /// Who plays it: 0 or 1.
    pub player: usize,
    /// On the move that ends the game: the tiles left on the other rack,
    /// and the points they give.
    #[serde(default)]
    pub opponent_rack: Option<String>,
    #[serde(default)]
    pub rack_points: Option<i32>,
}

/// One line of play from the position, best play for both sides.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct EndgameLine {
    /// The spread the player to move gains, in points.
    pub value: i32,
    /// How many of the moves the exact search found; the rest are a greedy
    /// playout past its depth.
    pub exact: usize,
    /// The depth of the search that valued it: the last depth completed
    /// while it is provisional, and the depth the solve reached once not.
    #[serde(default)]
    pub depth: i32,
    /// While the search may still change it: a line of the ranking at the
    /// last depth searched, not yet solved.
    #[serde(default)]
    pub provisional: bool,
    /// How far its first move is behind the best play by plain static equity
    /// (score, and going out's bonus or the tiles kept's penalty), in
    /// points: given once the solve finishes.
    #[serde(default)]
    pub plain_static_gap: Option<f64>,
    pub moves: Vec<EndgameMove>,
}

/// Where an endgame search stands.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct EndgameStatus {
    /// The depth fully searched; negative before the first.
    pub depth: i32,
    /// "running", "finished" (searched to the end) or "interrupted".
    pub status: String,
    /// How long the analysis has run, in seconds: the search's own time, in
    /// the snapshot's `seconds`, stops when it has searched to the end, and
    /// this goes on while the lines after the best are solved.
    #[serde(default)]
    pub elapsed: f64,
    /// While it runs, the best line so far and the rest of the ranking at
    /// the last depth searched, provisional; once searched, the best lines,
    /// each as it is solved, then the provisional rest until it finishes.
    pub lines: Vec<EndgameLine>,
    /// The played move's line, once the solve has valued it (review).
    #[serde(default)]
    pub played: Option<EndgameLine>,
}

/// A simulated move with its statistics.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct SimPlay {
    #[serde(flatten)]
    pub mv: Move,
    /// Win probability, in percent.
    pub win_pct: f64,
    pub win_pct_error: f64,
    /// Mean spread gained over the simulated plies, in points.
    pub sim_equity: f64,
    pub sim_equity_error: f64,
    /// The blended utility the sim ranks plays by (win% blended with the
    /// rollouts' spread), on win%'s scale of 0 to 100, and its standard
    /// error: given while the blend's spread weight is above 0.
    #[serde(default)]
    pub utility: Option<f64>,
    #[serde(default)]
    pub utility_error: Option<f64>,
    pub rollouts: u64,
    /// The `ucgi` of another play that is worth at least as much whatever
    /// happens (the same letters on the same squares with the same tiles),
    /// so that the sim hardly simmed this one.
    #[serde(default)]
    pub dominated_by: Option<String>,
    /// How far it is behind the best play by plain static equity (score and
    /// leave, without PAT or dynamic leave adjustments), in points: given
    /// once the sim finishes.
    #[serde(default)]
    pub plain_static_gap: Option<f64>,
    /// Each ply of its rollouts, from the reply to it on.
    #[serde(default)]
    pub plies: Vec<PlyStat>,
}

/// One ply of a simulated move's rollouts.
#[derive(Clone, Copy, Debug, Default, PartialEq, Serialize, Deserialize)]
pub struct PlyStat {
    /// The mean score of the play made at this ply.
    pub score: f64,
    /// How often that play is a bingo, in percent.
    pub bingo: f64,
    /// The standard error of `score`.
    #[serde(default, rename = "scoreError")]
    pub score_error: f64,
    /// The standard error of `bingo`, in percent.
    #[serde(default, rename = "bingoError")]
    pub bingo_error: f64,
}

/// The current ranking of a running analysis, best first: a sim's plays,
/// an endgame's lines, or a pre-endgame solve's plays.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
pub struct AnalysisSnapshot {
    pub iterations: u64,
    pub seconds: f64,
    pub plays: Vec<SimPlay>,
    pub endgame: Option<EndgameStatus>,
    pub peg: Option<PegStatus>,
    /// An inference's result, once it has finished.
    pub inference: Option<Inference>,
    /// How long a sim's inference took, which a time limit that counts it
    /// spends first.
    #[serde(default)]
    pub inference_seconds: Option<f64>,
    /// A sim's results came from the opening book, not a simulation (D20).
    #[serde(default)]
    pub from_book: bool,
    /// A play chooser's play, once it has chosen.
    #[serde(default)]
    pub chosen: Option<ChosenMove>,
    /// A challenge decision, once it is made.
    #[serde(default)]
    pub verdict: Option<ChallengeVerdict>,
}

impl AnalysisSnapshot {
    /// Whether it ranks anything yet.
    pub fn is_empty(&self) -> bool {
        self.plays.is_empty()
            && self.inference.is_none()
            && self.chosen.is_none()
            && self.verdict.is_none()
            && self.peg.as_ref().is_none_or(|peg| peg.plays.is_empty())
            && self
                .endgame
                .as_ref()
                .is_none_or(|endgame| endgame.lines.iter().all(|line| line.moves.is_empty()))
    }
}

/// A finished analysis.
#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
pub struct AnalysisResult {
    pub snapshot: AnalysisSnapshot,
}

#[derive(Clone, Debug, PartialEq)]
pub enum AnalysisEvent {
    /// The current ranking, about five times a second.
    Snapshot(AnalysisSnapshot),
    Finished(AnalysisResult),
    /// Stopped: the result at the stop, or `None` when the analysis had none
    /// yet (or never started).
    Stopped(Option<AnalysisResult>),
    Failed(String),
    Paused,
    Resumed,
}

impl AnalysisEvent {
    /// Whether no events follow this one.
    pub fn is_final(&self) -> bool {
        matches!(
            self,
            AnalysisEvent::Finished(_) | AnalysisEvent::Stopped(_) | AnalysisEvent::Failed(_)
        )
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn an_older_engines_inference_reads_as_magpies_with_nothing_known() {
        let json = r#"{"played":"ANT","exchanged":0,"score":6,"racks":120,
            "leaves":[{"leave":"ELRS","pct":12.5,"draws":4,"equity":11.0}],
            "letters":[{"letter":"E","pct":60.0,"randomPct":40.0}]}"#;
        let inference: Inference = serde_json::from_str(json).unwrap();
        assert_eq!(inference.source, None);
        assert_eq!(inference.fallback, None);
        assert!(inference.known.is_empty() && inference.known_tiles().is_empty());
        assert!(!inference.by_belief());
        // Written back as it came: no source, fallback or known.
        let written = serde_json::to_string(&inference).unwrap();
        assert!(!written.contains("source") && !written.contains("known"));
    }

    #[test]
    fn a_belief_inference_names_its_source_and_the_known_tiles() {
        let json = r#"{"played":"","exchanged":0,"score":0,"racks":4096,
            "source":"belief","known":"AGIOT",
            "leaves":[{"leave":"AGIOTXY","pct":3.5,"draws":140,"equity":0.0}],
            "letters":[{"letter":"A","pct":100.0,"randomPct":60.0}]}"#;
        let inference: Inference = serde_json::from_str(json).unwrap();
        assert!(inference.by_belief());
        assert_eq!(inference.known_tiles(), ["A", "G", "I", "O", "T"]);
        let fallback: Inference = serde_json::from_str(
            r#"{"played":"","exchanged":0,"score":0,"racks":0,"leaves":[],"letters":[],
                "source":"magpie","fallback":"the belief network doesn't read passes"}"#,
        )
        .unwrap();
        assert_eq!(fallback.source, Some(InferenceSource::Magpie));
        assert_eq!(
            fallback.fallback.as_deref(),
            Some("the belief network doesn't read passes")
        );
        // A source a later engine adds still reads.
        let other: Inference = serde_json::from_str(
            r#"{"played":"","exchanged":0,"score":0,"racks":0,"leaves":[],"letters":[],
                "source":"oracle"}"#,
        )
        .unwrap();
        assert_eq!(other.source, Some(InferenceSource::Other));
    }
}
