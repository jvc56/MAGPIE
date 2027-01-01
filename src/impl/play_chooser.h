#ifndef PLAY_CHOOSER_H
#define PLAY_CHOOSER_H

#include "../def/belief_defs.h"
#include "../ent/cube.h"
#include "../ent/cube_match_strategy.h"
#include "../ent/cube_style.h"
#include "../ent/endgame_results.h"
#include "../ent/game.h"
#include "../ent/game_history.h"
#include "../ent/game_timer.h"
#include "../ent/inference_args.h"
#include "../ent/inference_carry.h"
#include "../ent/inference_cube.h"
#include "../ent/inference_results.h"
#include "../ent/lamc_args.h"
#include "../ent/move.h"
#include "../ent/opening_book.h"
#include "../ent/play_chooser_settings.h"
#include "../ent/rlamc_args.h"
#include "../ent/sim_results.h"
#include "../ent/thread_control.h"
#include "../ent/win_pct.h"
#include "../util/io_util.h"
#include "cube_player.h"
#include "endgame.h"
#include "move_gen_base.h"
#include "peg.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// How the play chooser evaluates a position when deciding on a play (or
// when valuing the keep/challenge branches of a challenge decision).
typedef enum {
  // Best static-equity move from move generation. Effectively instant.
  PLAY_CHOOSER_EVAL_STATIC,
  // Monte Carlo simulation over the top static candidates. Requires
  // win_pcts. Respects the per-move time budget.
  PLAY_CHOOSER_EVAL_SIM,
  // Endgame solver. Only valid once the bag is empty. Respects the
  // per-move time budget.
  PLAY_CHOOSER_EVAL_ENDGAME,
  // Pre-endgame solver: enumerates the bag's draw scenarios and solves the
  // resulting (near-)endgames, ranking candidates by win probability. Valid
  // only while the bag holds [PEG_MIN_BAG, PEG_MAX_BAG] tiles; for larger bags
  // the chooser falls back to SIM (when win_pcts are set) or STATIC. Values a
  // position by the score+win utility in [0, 1] (see utility_w_spread below),
  // so keep/challenge branches are directly comparable. Respects the
  // per-move / per-decision time budget.
  PLAY_CHOOSER_EVAL_PEG,
} play_chooser_eval_t;

// Order of an endgame challenge decision's keep and challenge solves.
typedef enum {
  // Both at once, against a shared transposition table. Whichever finishes
  // exactly first interrupts the other, which a null-window solve around the
  // first one's value then resolves. Which one finishes first depends on
  // timing.
  PLAY_CHOOSER_CHALLENGE_ORDER_CONCURRENT,
  // For tests, so each side finishing first is covered every run: the keep
  // branch is solved first, and if it is exact the challenge branch is
  // resolved against it as though the keep branch had finished first.
  PLAY_CHOOSER_CHALLENGE_ORDER_KEEP_FIRST,
  // The same, with the challenge branch first.
  PLAY_CHOOSER_CHALLENGE_ORDER_CHALLENGE_FIRST,
} play_chooser_challenge_order_t;

// How a chooser spends its clock, for moves on one: with a flat or a
// generation budget alone, or no clock, none of this applies. Zero/unset, the
// clock is split evenly, and every search runs to the end of its slice and no
// further. Challenge decisions never use it.
typedef struct PlayChooserClockRules {
  // Whether a sim stops once every other play is out: shown to be worse than
  // the best, or no better by more than stop_margin (see
  // BAIPruneOptions.similar_margin). At 0, only plays like the best are ruled
  // out by a margin, by the default one.
  // Unless late_sims_stop, one with up to PLAY_CHOOSER_LATE_SIM_MAX_BAG tiles
  // in the bag never does.
  bool stop_early;
  bool late_sims_stop;
  double stop_margin;
  // A move that is still hard at the end of its slice may run on, to this many
  // slices, on time set aside for later moves. 0: none may. A sim is hard while
  // the best play's lead over its closest rival is under sim_hard_z (see
  // BAIOverrunOptions.hard_z), and never in a decided game (see
  // play_chooser_game_is_decided). A solver's move is, if the last stage or
  // depth it finished changed the best play or it finished none.
  double overrun_slices;
  double sim_hard_z;
  // How large the slices of late sims are, next to those of other moves. 0: the
  // same.
  double late_sim_weight;
} PlayChooserClockRules;

enum {
  // The most tiles in the bag at a late sim.
  PLAY_CHOOSER_LATE_SIM_MAX_BAG = 12,
};

// Describes how a computer player delegates its decisions. Examples:
//   static always:          pre_endgame_eval=STATIC, endgame_eval=STATIC
//   static until endgame:   pre_endgame_eval=STATIC, endgame_eval=ENDGAME
//   sim with endgame solve: pre_endgame_eval=SIM,    endgame_eval=ENDGAME
//   peg into endgame:       pre_endgame_eval=PEG,    endgame_eval=ENDGAME
typedef struct PlayChooserStrategy {
  // Evaluation used while the bag still has tiles: STATIC, SIM, or PEG. PEG
  // only runs in the low-bag pre-endgame ([PEG_MIN_BAG, PEG_MAX_BAG]); above
  // that it falls back to SIM (if win_pcts set) or STATIC.
  play_chooser_eval_t pre_endgame_eval;
  // Evaluation used once the bag is empty: STATIC or ENDGAME.
  play_chooser_eval_t endgame_eval;
  // The sim's plies and the most candidates it takes. Zero, the default,
  // leaves each to the sim's budget (see play_chooser_plan_sim).
  int sim_plies;
  int sim_max_candidates;
  // Rollouts each candidate gets before the sim focuses on the leaders;
  // 0 = default.
  int sim_min_play_iterations;
  // Maximum endgame solve depth in plies; 0 = solve as deep as the time
  // budget allows.
  int endgame_plies;
  // Per-move time budget in seconds. If > 0, a flat budget is used.
  // Otherwise, if game_timer is set and the game is timed, the budget is
  // the player's remaining clock split across an estimate of their
  // remaining plays. Otherwise a default flat budget is used. STATIC
  // evaluation ignores the budget.
  double fixed_seconds_per_move;
  // With fixed_seconds_per_move, what a pre-endgame solve and an endgame solve
  // take instead of it. Zero/unset: the same.
  double fixed_peg_seconds;
  double fixed_endgame_seconds;
  GameTimer *game_timer; // not owned; may be NULL
  PlayChooserClockRules clock_rules;
  // The seconds the clock gains after each play, which are shared out with it.
  double increment_seconds;
  // Length of an overtime penalty period. Once the main clock expires,
  // PlayChooser may spend time already covered by the current started period,
  // while reserving enough time to avoid starting the next one. Zero disables
  // overtime search and falls back to static play after flag fall.
  double overtime_period_seconds;
  // Whether play_chooser_decide_challenge considers challenging phonies
  // at all. When false it always advises against challenging.
  bool enable_challenges;
  // Time limit in seconds for the entire challenge/no-challenge decision.
  // This lets the chooser commit to a challenge decision well before it
  // knows what its own play will be post-challenge. With the endgame
  // solver the keep and challenge branches are solved concurrently
  // against a shared transposition table, each using the whole window;
  // other evaluations split the window sequentially, and two sims stop once
  // the verdict is clear. 0 = with a game_timer, a share of the time the
  // chooser's next play would have (with none to spare, or in overtime, a
  // phony is challenged at once), and otherwise the default.
  //
  // The shared transposition table persists into the next
  // play_chooser_choose_move call, so whichever branch the verdict
  // selects, the preliminary search seeds the move-choosing solve (the
  // post-verdict position is exactly that branch's root).
  double challenge_decision_seconds;
  // Order of the endgame decision's two solves; the default solves them
  // concurrently. The other orders are for tests.
  play_chooser_challenge_order_t challenge_order;
  // How the chooser plays the doubling cube, in a game with one.
  CubeStyle cube_style;
  // For the match the game is part of, or NULL without one (see cube_player.h).
  const CubeMatchStrategy *cube_match_strategy;
  WinPct *win_pcts; // required for SIM; not owned
  int num_threads;  // 0 = 1
  // PEG scenario stride: 1 = full enumeration, k > 1 = weight-stratified
  // sampling (faster, approximate), 0 = the solver's per-bag default. Only
  // used by PLAY_CHOOSER_EVAL_PEG.
  int peg_scenario_stride;
  // Options of the solves that choose a pre-endgame play; a challenge
  // decision's go without them. Zero/unset: none.
  // Look ahead again after a play that leaves tiles in the bag, one level deep
  // with the default schedule (PegArgs.nested_enabled), scoring what the other
  // side then chooses on the actual racks.
  bool peg_nested;
  // PegArgs.first_win_intermediate.
  bool peg_first_win;
  // Use either one, though not set above, where it was measured to help (see
  // play_chooser_nesting_helps).
  bool peg_nested_auto;
  bool peg_first_win_auto;
  // Assume the opponent's most harmful reply (PEG_OPP_PESSIMISTIC).
  bool peg_pessimistic;
  // Consider only the plays that leave at most
  // PLAY_CHOOSER_PEG_MAX_TILES_LEFT tiles in the bag, where there are any.
  bool peg_limit_tiles_left;
  // Find out first whether an endgame is won, and only then look for the most
  // spread. Only for a strategy without a limit on endgame_plies.
  bool endgame_win_first;
  // The shares of memory the chooser's endgame table and each pre-endgame
  // solve's tables take. Zero/unset: PLAY_CHOOSER_ENDGAME_TT_FRACTION and the
  // solver's own default (PegArgs.tt_fraction_of_mem).
  double endgame_tt_fraction;
  double peg_tt_fraction;
  // Optional: told of each candidate a pre-endgame solve finishes (see
  // PegArgs.on_cand_done), except in benchmark mode, which takes the callback.
  PegOnCandDone peg_on_cand_done;
  void *peg_on_cand_done_data;
  // Score+win utility for valuing a branch, identical to the simmer's
  // sim_utility_blend (see sim_args.h): the branch value is
  //   (w_winpct * win% + w_spread * sigmoid(spread / spread_scale))
  //   / (w_winpct + w_spread),
  // bounded in [0, 1]. win% is the branch's win probability (1 / 0 / 0.5 for a
  // decided game) and spread is its mean final spread, so equal-win% branches
  // are separated by margin, with diminishing returns. Used by
  // PLAY_CHOOSER_EVAL_PEG (its pre-endgame, endgame, and game-over branches).
  // Defaults match the simmer: both weights zero/unset is pure win%, and a
  // zero/unset spread_scale is 100.0. A zero w_winpct beside a w_spread is
  // spread alone.
  double utility_w_winpct;
  double utility_w_spread;
  double utility_spread_scale;
  // The player's rollout PAT settings for SIM evaluation (see
  // SimArgs.pat_rollout_disabled). Zero/unset: board-only PAT on, every
  // class.
  bool pat_rollout_disabled;
  uint32_t pat_rollout_disabled_classes_mask;
  bool pat_rollout_exact;
  // SimArgs.bag_cycle for the chooser's sims.
  bool sim_bag_cycle;
  // SimArgs.use_census_rollout and census_rollout_auto for the chooser's
  // sims (-scensus): whether the census steers their rollouts, or, auto,
  // whether it does when it fits in memory, the rollouts' PAT allows it and
  // the sim's time pays for it. Zero/unset: off.
  bool sim_use_census_rollout;
  bool sim_census_rollout_auto;
  // SimArgs.census_rollout_sims_at_once: the sims, each with a census of its
  // own, that share the memory auto allows. A chooser keeps its census from
  // one sim to the next, so choosers in use at once count even if they take
  // turns. Zero/unset: 1.
  int sim_census_rollout_sims_at_once;
  // SimArgs.finish_endgame, lamc_args and rlamc_args for the chooser's sims.
  // Zero/unset: no finish, LAMC and RLAMC off. With RLAMC on, the chooser's
  // sims still keep its time budget and minimum iterations.
  bool sim_finish_endgame;
  LamcArgs sim_lamc_args;
  // With sim_lamc_args.enabled unset, use LAMC where it was measured to help
  // (see play_chooser_lamc_helps).
  bool sim_lamc_auto;
  RlamcArgs sim_rlamc_args;
  // Inference for the sims that choose a play. With sim_use_inference set,
  // such a sim first infers the tiles the opponent kept from the play given
  // to play_chooser_set_previous_move, and draws the opponent's racks from
  // the result. sim_inference_args holds the inference's settings: its
  // margin, temperatures, cutoff optimization, steering and trust in the
  // opponent's use of the cube (see inference_args.h). The chooser fills in the
  // rest. With sim_inference_carry, the inferences carry over between the
  // opponent's turns (see inference_carry.h). The time an inference takes comes
  // out of the sim's budget, and its steering may take a quarter of that budget
  // at most. Zero/unset: the sims infer nothing.
  bool sim_use_inference;
  // Infer only where it was measured to help (see
  // play_chooser_inference_helps).
  bool sim_inference_auto;
  bool sim_inference_carry;
  InferenceArgs sim_inference_args;
  // With sim_use_inference, the belief networks that infer a tile placement
  // or an exchange of the opponent's in place of sim_inference_args, where
  // they can (belief_sim.h): in a game whose history the chooser was given
  // (play_chooser_set_game_history), with tiles left in the bag after the
  // move. Any other move is inferred as it is without them. NULL: none.
  // Borrowed.
  BeliefSim *sim_belief;
  // The thread control the searches for the chooser's own play run under,
  // so that another thread can interrupt them (THREAD_CONTROL_STATUS_
  // USER_INTERRUPT): the chooser then plays the best play found so far, or
  // its best static play. Not owned; NULL: each search has its own, which
  // nothing outside the chooser interrupts. A stop of it ends a challenge
  // decision's searches too.
  ThreadControl *thread_control;
  // The share of the sim's budget its inference and steering may take
  // together. An inference predicted to take more is skipped, and one that
  // does take more is thrown away; the sim then infers nothing. Zero/unset:
  // half. INFINITY: no limit.
  double sim_inference_share;
  // The opening book, made for the chooser's game, or NULL; not owned. With
  // use_book, its best play is the chooser's on the first turn of a game.
  const OpeningBook *opening_book;
  bool use_book;
  uint64_t seed;
  // Optional: the thread control of the run the chooser plays in, not owned.
  // A stop requested on it stops the search underway, and that move and every
  // later one is then the best static play. NULL: nothing stops a search early
  // but its budget.
  ThreadControl *run_thread_control;
  // Keep what the search behind each play found, for
  // play_chooser_get_analysis.
  bool keep_analysis;
  // For tests: records the sims that choose a play, which then run on for this
  // many seconds after their budget. NULL: none; not owned.
  BAIRecorder *sim_recorder;
  double sim_recorder_extra_seconds;
} PlayChooserStrategy;

// Sets every field of strategy that one of PlayChooser's own settings controls:
// to the player's value, or to PlayChooser's own choice where it is auto. Call
// it last, once the fields that are not settings hold their values: a census
// is left out where the rollouts' PAT does not allow it, and of
// sim_inference_args only the steering is set.
void play_chooser_strategy_apply_settings(PlayChooserStrategy *strategy,
                                          const PlayChooserSettings *settings);

typedef struct PlayChooser PlayChooser;

// Aggregate work completed by PlayChooser while benchmark collection is
// enabled. Timed searches should be compared by this work, not by wall time:
// their wall time is intentionally bounded by the same clock.
typedef struct PlayChooserBenchmarkStats {
  uint64_t static_moves;
  uint64_t fallback_moves;
  uint64_t sim_calls;
  uint64_t sim_iterations;
  uint64_t sim_nodes;
  // The sims that inferred from the opponent's play first.
  uint64_t sim_inferences;
  // The sims whose rollouts the census steered.
  uint64_t sim_census_rollouts;
  uint64_t peg_calls;
  uint64_t peg_candidate_completions;
  uint64_t peg_candidate_events_dropped;
  uint64_t peg_completed_stages;
  uint64_t peg_final_candidates;
  uint64_t peg_final_scenarios;
  uint64_t peg_partial_calls;
  uint64_t endgame_calls;
  uint64_t endgame_nodes;
  uint64_t endgame_depth;
} PlayChooserBenchmarkStats;

// One completed PEG candidate. A call index identifies the PEG solve and the
// elapsed time is measured from the start of that solve. Stage indices and
// candidate ranks are zero-based. Events can arrive concurrently and are kept
// in callback order; elapsed_ns provides the actual within-call completion
// timeline, including useful work completed before a time limit interrupts a
// stage.
typedef struct PlayChooserPegCandidateEvent {
  uint64_t call_index;
  uint64_t elapsed_ns;
  int stage_index;
  int candidate_rank;
  int scenarios_completed;
} PlayChooserPegCandidateEvent;

typedef struct ChallengeDecision {
  // True if the move forms at least one word that is invalid in the
  // chooser's lexicon. The chooser never advises challenging valid plays.
  bool move_is_phony;
  bool should_challenge;
  // Diagnostic branch values from the chooser's perspective, always comparable
  // to each other within a single decision. When the two branches are in mixed
  // stages they are valued by each stage's method and projected onto the
  // score+win utility in [0, 1]. Two exceptions report final-spread points
  // instead: a STATIC decision (the fallback with no win model), and a
  // both-endgame decision (whose exact-spread verdict equals the utility
  // verdict, since the utility is monotonic in spread).
  double keep_value;
  double challenge_value;
  // How a both-endgame decision was reached, for diagnostics:
  // - *_exact: the branch's own solve completed every ply. A branch whose
  //   sibling finished exactly first is interrupted, so it is not exact.
  // - *_valid: the branch's own solve produced a value at all.
  // - resolve_completed: when exactly one branch was exact, the other was
  //   resolved with a null window around its value, and this proof finished.
  bool keep_exact;
  bool keep_valid;
  bool challenge_exact;
  bool challenge_valid;
  bool resolve_completed;
} ChallengeDecision;

// What the chooser did to choose its last play.
typedef struct PlayChooserReport {
  // The play came from the opening book, with no search.
  bool used_book;
  // How the play was chosen: static also when a search was due and there was no
  // time for it or it chose nothing (fell_back).
  play_chooser_eval_t eval;
  bool fell_back;
  // The seconds the move was given, INFINITY without a time limit, and those it
  // took.
  double planned_seconds;
  double used_seconds;
  // How much longer it could have taken if hard, and whether it ran on (see
  // PlayChooserClockRules).
  double overrun_seconds;
  bool ran_on;

  // The inference before a sim, if there was a play to infer from: whether it
  // ran and served the sim, was left out because it was expected to take more
  // than its share or not to help, or was stopped at that share and thrown
  // away.
  bool inferred;
  bool steered;
  // Whether the inference is the belief networks', which need no steering.
  bool used_belief;
  bool inference_skipped;
  bool inference_stopped;
  double predicted_inference_seconds;
  double inference_seconds;

  // A sim: the thread-seconds left for it after the inference, INFINITY without
  // a limit, its size, its rollouts, and what it ran with.
  double sim_thread_seconds;
  int sim_plays;
  int sim_plies;
  uint64_t sim_rollouts;
  // Whether it stopped with every other play ruled out, and whether the game
  // was decided, which is only asked where the clock rules need it.
  bool sim_stopped_early;
  bool sim_decided_game;
  bool used_lamc;
  double lamc_seconds;
  bool used_rlamc;
  bool used_census;

  // A pre-endgame solve: the stages it finished after the quick first pass, -1
  // if not even that, whether the next was cut short, and the best play's win%
  // from 0 to 1.
  int peg_stages;
  bool peg_partial;
  int peg_candidates;
  double peg_win_pct;
  // Whether it nested, and whether its early stages were first-win.
  bool peg_nested;
  bool peg_first_win;
  // Whether it weighed the bags by the belief networks' guess.
  bool peg_used_belief;

  // An endgame solve: its depth, whether that proved the value, and whether it
  // found the position won first (see endgame_win_first).
  int endgame_depth;
  bool endgame_solved;
  bool endgame_won_first;
} PlayChooserReport;

PlayChooser *play_chooser_create(const PlayChooserStrategy *strategy);
void play_chooser_destroy(PlayChooser *play_chooser);

// What the chooser's last play_chooser_choose_move did; all zero before one.
const PlayChooserReport *
play_chooser_get_report(const PlayChooser *play_chooser);

// The results of the chooser's last simulation, for tests and diagnostics.
const SimResults *play_chooser_get_sim_results(const PlayChooser *play_chooser);

// What the search that chose the chooser's last play found. At most one of
// sim_results, peg_result and endgame_results is set, the one that chose it;
// none is when no search did: the play came from the book, was the only one, or
// is the best static play. Results a search left behind that did not choose the
// play, or from an earlier turn, are never here.
typedef struct PlayChooserAnalysis {
  SimResults *sim_results;
  // The inference the sim drew from, or NULL if it had none.
  InferenceResults *inference_results;
  const PegResult *peg_result;
  const EndgameResults *endgame_results;
  // Of the endgame solve.
  const EndgameCtx *endgame_ctx;
} PlayChooserAnalysis;

// Only for a chooser with the strategy's keep_analysis. The results are the
// chooser's, and hold until its next play_chooser_choose_move.
PlayChooserAnalysis play_chooser_get_analysis(const PlayChooser *play_chooser);

// Enable/reset, snapshot, and disable the process-wide benchmark counters.
// Counters are atomic because autoplay may run chooser games concurrently.
// Collection is disabled by default and has only one predictable branch per
// chooser operation when unused. Reset, event copying, and stopping require
// all chooser operations to have finished (including their worker threads);
// disabling collection does not wait for callbacks already in flight.
void play_chooser_benchmark_reset(void);
void play_chooser_benchmark_get(PlayChooserBenchmarkStats *stats);
// Copies up to capacity PEG candidate events into events and returns the
// number copied. With a NULL events pointer or zero capacity, returns the
// number currently retained without copying. The stats snapshot reports any
// events dropped because the fixed process-wide event buffer filled.
size_t play_chooser_benchmark_get_peg_candidate_events(
    PlayChooserPegCandidateEvent *events, size_t capacity);
void play_chooser_benchmark_stop(void);

// Choose a move for the player on turn in game, delegating to static
// eval, sim, or the endgame solver per the strategy. Any tiles known to
// be on the opponent's rack (via player_get_known_rack_from_phonies) are
// passed along to the simulation.
void play_chooser_choose_move(PlayChooser *play_chooser, Game *game,
                              Move *out_move, ErrorStack *error_stack);

// Tells the chooser the play the opponent made to reach the position of the
// next play_chooser_choose_move call: move, which was played on
// game_before_move. A chooser whose sims infer (see the strategy's
// sim_use_inference) infers from it in that call. Both are borrowed until
// that call returns, which forgets them. A call the chooser was not told the
// opponent's play for infers nothing and ends what the chooser carried over
// from the opponent's earlier plays, so tell it of passes and exchanges too,
// but never of a play that was challenged off.
void play_chooser_set_previous_move(PlayChooser *play_chooser,
                                    const Game *game_before_move,
                                    const Move *move);

// Tells the chooser what the opponent did with the doubling cube while they
// held the rack of the play given to play_chooser_set_previous_move, for the
// same call: how far its inference goes by that is in the strategy's
// sim_inference_args. The position in it is borrowed until that call returns. A
// chooser that has the game's history finds it there itself.
void play_chooser_set_previous_cube_action(
    PlayChooser *play_chooser, const InferenceCubeAction *cube_action);

// Tells a chooser made for one play (the choose command) the game it plays
// in, for the next play_chooser_choose_move call: game_history, whose last
// play is the one given to play_chooser_set_previous_move. Its inference of
// that play then carries over from the opponent's earlier plays as a chooser
// that lasts the game does: it brings the carry-over in carry up to date
// from the history, inferring earlier plays again where it has to (see
// inference_carry.h), and leaves it up to date with this play for the next
// call. carry, NULL for no carry-over, is used instead of the chooser's own.
// Both are borrowed until that call returns, which forgets them.
void play_chooser_set_game_history(PlayChooser *play_chooser,
                                   GameHistory *game_history,
                                   InferenceCarry *carry);

// Does what play_chooser_choose_move does with the opponent's play before a
// sim, and no more: infers from it as a move in game would, within the same
// limits, and carries the result over. For a chooser that takes over a game
// underway, once for each of its turns gone by, in order.
void play_chooser_infer_without_choosing(PlayChooser *play_chooser,
                                         const Game *game,
                                         ErrorStack *error_stack);

// Forgets what the chooser carried over from the opponent's plays. A chooser
// whose sims infer with carry-over must be told when it is used for another
// game.
void play_chooser_start_new_game(PlayChooser *play_chooser);

// The seconds an inference from move, which left bag_letters tiles in the bag,
// is expected to take on num_threads threads without steering. A play that
// keeps more tiles has more racks to weigh, and an exchange has the most, but
// late in the game even those are few.
double play_chooser_predict_inference_seconds(const Move *move, int bag_letters,
                                              int num_threads);

// Whether inferring first was measured to help a sim whose slice is this many
// thread-seconds, INFINITY for no limit.
bool play_chooser_inference_helps(double slice_thread_seconds);

// Whether LAMC was measured to help a sim with bag_letters tiles in the bag
// that has this many thread-seconds left after inferring, INFINITY for no
// limit.
bool play_chooser_lamc_helps(int bag_letters, double thread_seconds_left);

// Whether nesting and first-win early stages were measured to help a
// pre-endgame solve with bag_letters tiles in the bag that may take this many
// thread-seconds, INFINITY for no limit.
bool play_chooser_nesting_helps(int bag_letters, double thread_seconds);

// The time for a move.
typedef struct PlayChooserMoveTime {
  // The search budget. Zero means there is not enough safely spendable clock
  // for a non-static search, INFINITY that there is no time limit.
  double seconds;
  // Whether the budget is a slice of the player's own clock.
  bool on_clock;
  // How much longer the search may run if the move is hard.
  double overrun_seconds;
} PlayChooserMoveTime;

// Returns the time for the current move of the player on turn.
PlayChooserMoveTime
play_chooser_get_move_time(const PlayChooserStrategy *strategy,
                           const Game *game);

// Returns the seconds of play_chooser_get_move_time.
double play_chooser_get_seconds_for_move(const PlayChooserStrategy *strategy,
                                         const Game *game);

// Whether the win% table gives the game to the same side whichever of the best
// static plays in move_list, best first, is played.
bool play_chooser_game_is_decided(const PlayChooserStrategy *strategy,
                                  const Game *game, const MoveList *move_list);

// How wide and how deep a sim looks.
typedef struct PlayChooserSimSize {
  int max_candidates;
  int plies;
} PlayChooserSimSize;

// How a sim searches.
typedef struct PlayChooserSimPlan {
  PlayChooserSimSize size;
  // The rollouts each candidate gets before the sim samples adaptively.
  int min_play_iterations;
  // The share of what the sim has left that LAMC's search takes; 0: the sim
  // goes without LAMC.
  double lamc_share;
  bool use_rlamc;
} PlayChooserSimPlan;

// Returns the thread-seconds that budget_seconds on the strategy's threads and
// the generations left in movegen_budget pay a sim for, whichever run out
// first: generations go by at a rate that depends on the bag. A budget of zero
// seconds is no time limit, and a NULL movegen_budget no limit on generations:
// INFINITY without either.
double play_chooser_get_sim_thread_seconds(const PlayChooserStrategy *strategy,
                                           int bag_letters,
                                           double budget_seconds,
                                           const MovegenBudget *movegen_budget);

// Returns how a sim with bag_letters tiles in the bag searches, when the move
// began with slice_thread_seconds and has thread_seconds_left of them.
// LAMC's search is cut so that the rollouts keep their share of the slice, and
// left out if little is then left for it. The size follows the time left after
// that search: more time never makes the sim narrower or shallower. An RLAMC
// sim has one size at every budget. What the strategy sets itself
// (sim_max_candidates, sim_plies, sim_min_play_iterations) holds at every
// budget. A sim that is not choosing_play, but valuing a branch of a challenge
// decision, goes without LAMC and RLAMC, and without a size that depends on the
// bag: the branches' bags differ, and with them the values of the two would not
// compare.
PlayChooserSimPlan play_chooser_plan_sim(const PlayChooserStrategy *strategy,
                                         int bag_letters,
                                         double slice_thread_seconds,
                                         double thread_seconds_left,
                                         bool choosing_play);

// Decide whether opp_move, announced by the player on turn in
// game_before_move, should be challenged off. game_before_move must be
// the position before opp_move is played. The decision is made within
// strategy->challenge_decision_seconds by comparing the value of the
// position with the play kept on the board against the value with the
// play challenged off — without choosing the chooser's own follow-up
// play. A low-scoring phony that opens up a large play (for example a
// triple-triple) or a favorable endgame sequence for the chooser will be
// left on the board.
void play_chooser_decide_challenge(PlayChooser *play_chooser,
                                   const Game *game_before_move,
                                   const Move *opp_move,
                                   ChallengeDecision *decision,
                                   ErrorStack *error_stack);

// Decide whether the chooser, on turn in game, doubles the cube before playing.
// The cube must let them (see cube_get_double_status). With tiles in the bag
// the decision follows the cube player (see cube_player.h), which takes one
// move generation and no search. Once the bag is empty, a strategy that solves
// endgames solves this one for the result, in as long as a challenge decision
// may take (see challenge_decision_seconds); the solve then serves the
// chooser's play too.
void play_chooser_decide_double(PlayChooser *play_chooser, Game *game,
                                const Cube *cube, CubeDecision *decision,
                                ErrorStack *error_stack);

// Decide, in the same way, whether the chooser accepts the pending double of
// the opponent, who is on turn in game.
void play_chooser_decide_accept(PlayChooser *play_chooser, Game *game,
                                const Cube *cube, CubeDecision *decision,
                                ErrorStack *error_stack);

// Remove a successfully challenged move from the board and record the
// returned letters in the offending player's known rack from phonies (the
// full rack becomes known when the bag is empty). The challenged move
// must be the last move played on game, played with
// play_move_without_drawing_tiles under BACKUP_MODE_GCG. Like that function,
// this leaves the end rack penalties to the caller when the lost turn ends the
// game.
void play_chooser_challenge_off(Game *game, const Move *challenged_move);

#endif
