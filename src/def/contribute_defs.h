#ifndef CONTRIBUTE_DEFS_H
#define CONTRIBUTE_DEFS_H

#include "thread_control_defs.h"

// JSON key names for what MAGPIE exchanges with the birdtest server as a
// contribute worker -- both the task requests it reads and the result
// payloads it submits. These keys are part of the wire contract between the
// server and this client, so every reader and writer uses these constants
// instead of a raw string literal -- this is the one place to look, or
// change, the name of a key.

// The HTTP client's retry budget for a transport failure or a 5xx: this many
// retries, waiting 1, 2, 4, ... seconds and never more than the ceiling between
// attempts -- about fifteen minutes in all. Sized to outlast a birdtest
// deployment, which stops the one server instance before it starts the next;
// see http_client_backoff_seconds. Here rather than in http_client.c so the
// test that holds the budget to that purpose can read it.
enum {
  HTTP_CLIENT_MAX_TRANSIENT_RETRIES = 20,
  HTTP_CLIENT_MAX_BACKOFF_SECONDS = 60,
  HTTP_CLIENT_MAX_RATE_LIMIT_WAIT_SECONDS = 60,
};

// The longest a worker waits between claims while the server's leave KLV is
// missing or does not match its recorded hash (the wait doubles from the idle
// interval up to this); see contribute_decline_derived_mismatch.
enum { CONTRIBUTE_BAD_ARTIFACT_MAX_WAIT_SECONDS = 600 };

// The most threads a task runs on. Move generation keeps a pool of MAX_THREADS
// per-thread generators, each held until its thread exits. A task at N threads
// plays G games at once, G <= N (pgp: a game per thread; igp with a simming
// player: one game simulating on all N), each on its autoplay worker thread.
// A turn runs one simulation, inference or solve at a time, and its threads
// come on top of the worker's: a simulation or inference shares the N with the
// other games' (1 each under pgp, all N under igp), and an endgame or PEG solve
// gets N/G of them (at least 1) -- an endgame N/G threads, a PEG its pool of
// N/G and at most N/G - 1 endgame helpers it lends idle cores to. So the games
// hold at most 2N generators, and with the contribute thread, which keeps its
// generator across tasks, and possibly the thread that called contribute,
// 2N+2. Past the pool, magpie exits on the task.
enum { CONTRIBUTE_MAX_THREADS = (MAX_THREADS - 1) / 2 };

// The best plays of an opening rack that someone watching the run is shown.
enum { CONTRIBUTE_WATCHED_PLAYS = 5 };

// Assignment fields beside the task request, read in contribute.c: the job's
// name, for the started/finished lines a run prints, and the longest a task
// may run in seconds. A task still running then is stopped and handed back
// with the decline reason CONTRIBUTE_DECLINE_TIME_LIMIT.
#define CONTRIBUTE_KEY_JOB_NAME "job_name"
#define CONTRIBUTE_KEY_MAX_TASK_SECONDS "max_task_seconds"
#define CONTRIBUTE_DECLINE_TIME_LIMIT "time_limit"

// Task request fields, read in config.c's config_contribute_* functions.
#define CONTRIBUTE_KEY_LEXICON "lexicon"
#define CONTRIBUTE_KEY_VARIANT "variant"
#define CONTRIBUTE_KEY_SEED "seed"
#define CONTRIBUTE_KEY_NUM_GAMES "num_games"
#define CONTRIBUTE_KEY_PLAYER "player"
#define CONTRIBUTE_KEY_PLAYER1 "player1"
#define CONTRIBUTE_KEY_PLAYER2 "player2"
#define CONTRIBUTE_KEY_LEAVES "leaves"
#define CONTRIBUTE_KEY_RECORDER_TYPE "recorder_type"
#define CONTRIBUTE_KEY_SORT_STRATEGY "sort_strategy"
#define CONTRIBUTE_KEY_MAX_ITERATIONS "max_iterations"
// How many plies to simulate (-pl1/-pl2) and how many plays to generate and
// simulate (-np1/-np2). These were once read as "plies" and "top_plays",
// which birdtest never sent, so every simming player silently ran on the
// worker's own ambient plies and play count.
#define CONTRIBUTE_KEY_NUM_PLIES "num_plies"
#define CONTRIBUTE_KEY_NUM_PLAYS "num_plays"
// How many plies to report (shplies). Read from player1, like
// num_plays_recorded: MAGPIE has one value for the whole run.
#define CONTRIBUTE_KEY_NUM_PLIES_RECORDED "num_plies_recorded"
// The job's pinned letter distribution (-ld) and board layout (-bdn), whose
// digests the worker verifies before running the task.
#define CONTRIBUTE_KEY_LETTER_DISTRIBUTION "letter_distribution"
#define CONTRIBUTE_KEY_BOARD_LAYOUT "board_layout"
#define CONTRIBUTE_KEY_STOPPING_PCT "stopping_pct"
#define CONTRIBUTE_KEY_USE_INFERENCE "use_inference"
#define CONTRIBUTE_KEY_TIME_LIMIT_SECS "time_limit_secs"
// A player's movegen budget for one move (-mb1, -mb2): stated by every
// player, null for none.
#define CONTRIBUTE_KEY_MOVEGENS_PER_MOVE "movegens_per_move"
#define CONTRIBUTE_KEY_CAPTURE_POSITIONS "capture_positions"
// A game_pairs task with capture_positions: keep only each pair's first
// divergence -- both games' positions at the first turn the two games play
// different moves, and nothing from a pair played identically.
#define CONTRIBUTE_KEY_CAPTURE_FIRST_DIVERGENCE "capture_first_divergence"
#define CONTRIBUTE_KEY_NUM_PLAYS_RECORDED "num_plays_recorded"
// Run-wide settings a request states once for the whole task rather than per
// player: the bingo bonus (-bb) every job type scores with, and the
// simulation cutoff (-cutoff) of the job types that can simulate. Stated
// rather than left to this build's compile-time defaults, so a task means the
// same thing on every MAGPIE release.
#define CONTRIBUTE_KEY_BINGO_BONUS "bingo_bonus"
#define CONTRIBUTE_KEY_SIM_CUTOFF "sim_cutoff"
// How a games or game_pairs task shares its threads when a player simulates:
// one game at a time with every thread on its simulations (igp, the default
// when absent), or a game per thread (pgp). See multi_threading_mode_t.
#define CONTRIBUTE_KEY_THREADING_MODE "threading_mode"

// Remaining per-player options (-l1/-l2, -w1/-w2, -mi1/-mi2, -th1/-th2,
// -sa1/-sa2, -im1/-im2, -uwin1/-uwin2, -uspread1/-uspread2,
// -uspreadscale1/-uspreadscale2), sent inside "player"/"player1"/"player2"
// alongside the existing keys above. Older servers also send "use_wit", for
// the retired word info table, and "use_rit" and "rit_name", for the retired
// rack info table: none of them is read.
#define CONTRIBUTE_KEY_PLAYER_LEXICON "lexicon"
#define CONTRIBUTE_KEY_USE_WORDMAP "use_wordmap"
#define CONTRIBUTE_KEY_MIN_PLAY_ITERATIONS "min_play_iterations"
#define CONTRIBUTE_KEY_THRESHOLD "threshold"
#define CONTRIBUTE_KEY_SAMPLING_RULE "sampling_rule"
#define CONTRIBUTE_KEY_INFERENCE_MARGIN "inference_margin"
#define CONTRIBUTE_KEY_UTILITY_W_WINPCT "utility_w_winpct"
#define CONTRIBUTE_KEY_UTILITY_W_SPREAD "utility_w_spread"
#define CONTRIBUTE_KEY_UTILITY_SPREAD_SCALE "utility_spread_scale"

// Options that are one shared MAGPIE setting for the whole run rather than
// per-player, but which birdtest still sends once per player (validated
// equal between player1/player2 server-side) so nothing about play is left
// to a worker's own ambient config. Read from player1's object; see
// config_contribute_apply_shared_settings.
#define CONTRIBUTE_KEY_WIN_PCT_MODEL "win_pct_model"
#define CONTRIBUTE_KEY_MOVEGEN_MARGIN "movegen_margin"

// Endgame and pre-endgame (PEG) solving, per player, for games and game-pairs
// tasks (see AutoplaySolverSettings). endgame_plies and peg_max_bag are stated
// by every player, if only as 0; endgame_plies 0 turns off both solvers. The
// PEG keys are stated exactly when peg_max_bag > 0, and the nested keys
// exactly when peg_nested is true.
#define CONTRIBUTE_KEY_ENDGAME_PLIES "endgame_plies"
#define CONTRIBUTE_KEY_PEG_MAX_BAG "peg_max_bag"
#define CONTRIBUTE_KEY_PEG_STAGE_TOP_K "peg_stage_top_k"
#define CONTRIBUTE_KEY_PEG_SCENARIO_STRIDE "peg_scenario_stride"
#define CONTRIBUTE_KEY_PEG_OPP_MODEL "peg_opp_model"
#define CONTRIBUTE_KEY_PEG_NESTED "peg_nested"
#define CONTRIBUTE_KEY_PEG_NESTED_CAND_CAPS "peg_nested_cand_caps"
#define CONTRIBUTE_KEY_PEG_NESTED_MAX_DEPTH "peg_nested_max_depth"
// One stride per inner bag size, bags 1..PEG_MAX_BAG in order.
#define CONTRIBUTE_KEY_PEG_NESTED_STRIDES "peg_nested_strides"
#define CONTRIBUTE_PEG_OPP_MODEL_RATIONAL "rational"
#define CONTRIBUTE_PEG_OPP_MODEL_PESSIMISTIC "pessimistic"

// How a simulating player's rollouts play, per player: the rollout finish
// (-sfinish1/-sfinish2, a bool), the LAMC search (-lamc1/-lamc2 and the
// -lamc* settings) and recursive rollouts (-rlamc1/-rlamc2 and the -rlamc*
// settings). Required of a simulating player, null for a static one. lamc and
// rlamc are objects: {"enabled": false} when off, and when on every one of
// their settings besides, in the CLI's ranges (see
// config_contribute_apply_rollout_search).
#define CONTRIBUTE_KEY_SIM_FINISH "sim_finish"
#define CONTRIBUTE_KEY_LAMC "lamc"
#define CONTRIBUTE_KEY_RLAMC "rlamc"
#define CONTRIBUTE_KEY_ENABLED "enabled"
// The opening book a games or game_pairs player opens each game with (-book1/
// -book2 on the book -obook loads), by name, or null for none; absent is none
// too, since a server that sends no key pins no book. The book's bytes are a
// file of role "book" in the claim's expected_data. Refused in any other
// request type (see config_contribute_apply_opening_books).
#define CONTRIBUTE_KEY_OPENING_BOOK "opening_book"
// A games or game_pairs player whose plays PlayChooser chooses, on its movegen
// budget alone. `book` is the opening book it plays from if this contributor
// has it, or null.
#define CONTRIBUTE_KEY_PLAY_CHOOSER "play_chooser"
#define CONTRIBUTE_KEY_BOOK "book"
// The small tables a games or game_pairs player plays with, each the name of a
// file the claim pins, or null for none.
#define CONTRIBUTE_KEY_PAT "pat"
#define CONTRIBUTE_KEY_INFERENCE_TEMPERATURES "inference_temperatures"
#define CONTRIBUTE_KEY_PEG_ADJUST "peg_adjust"
// Whether short sims steer a simulating player's inferences, and how.
#define CONTRIBUTE_KEY_INFERENCE_STEER "inference_steer"
#define CONTRIBUTE_KEY_STEER_RACKS "racks"
#define CONTRIBUTE_KEY_STEER_ROLLOUTS "rollouts"
#define CONTRIBUTE_KEY_STEER_MAX_BAG "max_bag"
// The lamc object's settings: -lamcpool, -lamckeep, -lamcseed, -lamcshallow,
// -lamcrounds, -lamcstable, -lamcexplore, -lamcuniverse, -lamcevaluated,
// -lamcmaxbag, -lamcfinal, -lamcfinalstatic, -lamcrefine, -lamctwins,
// -lamclength, -lamcbeta and -lamcfeatures (an array of feature names).
#define CONTRIBUTE_KEY_LAMC_POOL_SIZE "pool_size"
#define CONTRIBUTE_KEY_LAMC_KEEP "keep"
#define CONTRIBUTE_KEY_LAMC_SEED_PLAYS "seed_plays"
#define CONTRIBUTE_KEY_LAMC_SHALLOW_SAMPLES "shallow_samples"
#define CONTRIBUTE_KEY_LAMC_MAX_ROUNDS "max_rounds"
#define CONTRIBUTE_KEY_LAMC_STABLE_ROUNDS "stable_rounds"
#define CONTRIBUTE_KEY_LAMC_EXPLORE_SHARE "explore_share"
#define CONTRIBUTE_KEY_LAMC_MAX_UNIVERSE "max_universe"
#define CONTRIBUTE_KEY_LAMC_MAX_EVALUATED "max_evaluated"
#define CONTRIBUTE_KEY_LAMC_MAX_BAG "max_bag"
#define CONTRIBUTE_KEY_LAMC_NUM_FINALISTS "num_finalists"
#define CONTRIBUTE_KEY_LAMC_STATIC_FINALISTS "static_finalists"
#define CONTRIBUTE_KEY_LAMC_REFINE "refine"
#define CONTRIBUTE_KEY_LAMC_SKIP_TWINS "skip_twins"
#define CONTRIBUTE_KEY_LAMC_LENGTH_SCALE "length_scale"
#define CONTRIBUTE_KEY_LAMC_UCB_BETA "ucb_beta"
#define CONTRIBUTE_KEY_LAMC_FEATURES "features"
// The rlamc object's settings: -rlamcdepth, -rlamcpeg (first level only, so
// stated once) and one object per level, in levels, with -rlamcplies,
// -rlamck, -rlamcsamples, -rlamchorizon, -rlamcmargin, -rlamccache,
// -rlamcsearch ("lamc" or "topk"), -rlamcpool, -rlamcrounds and -rlamcfinish.
#define CONTRIBUTE_KEY_RLAMC_DEPTH "depth"
#define CONTRIBUTE_KEY_RLAMC_PRE_ENDGAME "pre_endgame"
#define CONTRIBUTE_KEY_RLAMC_LEVELS "levels"
#define CONTRIBUTE_KEY_RLAMC_LAST_PLY "last_ply"
#define CONTRIBUTE_KEY_RLAMC_NUM_CANDIDATES "num_candidates"
#define CONTRIBUTE_KEY_RLAMC_NUM_SAMPLES "num_samples"
#define CONTRIBUTE_KEY_RLAMC_HORIZON_PLIES "horizon_plies"
#define CONTRIBUTE_KEY_RLAMC_MARGIN "margin"
#define CONTRIBUTE_KEY_RLAMC_DECISION_CACHE "decision_cache"
#define CONTRIBUTE_KEY_RLAMC_SEARCH "search"
#define CONTRIBUTE_KEY_RLAMC_POOL_SIZE "pool_size"
#define CONTRIBUTE_KEY_RLAMC_ROUNDS "rounds"
#define CONTRIBUTE_KEY_RLAMC_FINISH "finish"
#define CONTRIBUTE_RLAMC_SEARCH_LAMC "lamc"
#define CONTRIBUTE_RLAMC_SEARCH_TOPK "topk"
// A games or game_pairs task's -apstaticbag (AutoplayArgs.static_until_bag):
// until the bag holds this many tiles or fewer, both players play the top
// static-equity play. 0 is never. Required of those two job types.
#define CONTRIBUTE_KEY_AUTOPLAY_STATIC_BAG "autoplay_static_bag"

// Game recorder ("games" job type): written once per GameData set
// (all_games, and divergent_games for a paired run).
#define CONTRIBUTE_KEY_ALL_GAMES "all_games"
#define CONTRIBUTE_KEY_DIVERGENT_GAMES "divergent_games"
#define CONTRIBUTE_KEY_GAMES "games"
#define CONTRIBUTE_KEY_WINS "wins"
#define CONTRIBUTE_KEY_LOSSES "losses"
#define CONTRIBUTE_KEY_TIES "ties"
#define CONTRIBUTE_KEY_P1_SCORE_MEAN "p1_score_mean"
#define CONTRIBUTE_KEY_P1_SCORE_SD "p1_score_sd"
#define CONTRIBUTE_KEY_P2_SCORE_MEAN "p2_score_mean"
#define CONTRIBUTE_KEY_P2_SCORE_SD "p2_score_sd"
// Paired runs only: the pentanomial distribution over completed pairs. Five
// counts, indexed by player 1's score across the pair in half-points, so
// index 0 is "player 1 lost both games" and index 4 is "player 1 won both".
// Every completed pair lands in exactly one bucket, including the pairs whose
// two games played identically -- those are guaranteed 1-1 ties and land in
// index 2. A consumer that drops them is conditioning on the outcome and will
// badly overstate the difference between the players.
#define CONTRIBUTE_KEY_PENTANOMIAL "pentanomial"

// Positions recorder ("positions" autoplay option) and opening-rack
// analysis, which share the same per-move shape.
#define CONTRIBUTE_KEY_POSITIONS "positions"
#define CONTRIBUTE_KEY_GAME_INDEX "game_index"
#define CONTRIBUTE_KEY_TURN_NUMBER "turn_number"
// Which player moved from a captured position: 1 or 2, as the request's
// player1 and player2.
#define CONTRIBUTE_KEY_POSITION_PLAYER "player"
#define CONTRIBUTE_KEY_RACK "rack"
#define CONTRIBUTE_KEY_RACKS "racks"
// An opening-rack request's optional per-rack candidate moves: an array
// parallel to "racks", each element the moves to rank for that rack, in the
// form a ranked play's "move" is reported. Sent for a rack's later passes,
// which rank only the leaders of its first.
#define CONTRIBUTE_KEY_CANDIDATES "candidates"
#define CONTRIBUTE_KEY_POSITION "position"
#define CONTRIBUTE_KEY_PREVIOUS_MOVE "previous_move"
#define CONTRIBUTE_KEY_PREVIOUS_MOVE_SCORE "previous_move_score"
#define CONTRIBUTE_KEY_PLAYED_MOVE "played_move"
#define CONTRIBUTE_KEY_PLAYED_MOVE_SCORE "played_move_score"
#define CONTRIBUTE_KEY_NUM_MOVES "num_moves"
#define CONTRIBUTE_KEY_MOVES "moves"
#define CONTRIBUTE_KEY_MOVE "move"
#define CONTRIBUTE_KEY_SCORE "score"
#define CONTRIBUTE_KEY_EQUITY "equity"
#define CONTRIBUTE_KEY_WIN_PERCENTAGE "win_percentage"
#define CONTRIBUTE_KEY_BLENDED_UTILITY "blended_utility"
#define CONTRIBUTE_KEY_ITERATIONS "iterations"
#define CONTRIBUTE_KEY_PLIES "plies"
#define CONTRIBUTE_KEY_PLY "ply"
#define CONTRIBUTE_KEY_BINGO_PERCENTAGE "bingo_percentage"
#define CONTRIBUTE_KEY_AVERAGE_SCORE "average_score"
// How a captured in-game position was analysed: one of the
// CONTRIBUTE_ANALYSIS_* names. A PEG or endgame position's moves carry the
// solver's mean_spread (the mover's projected final spread, in points) and
// fidelity_plies (the depth the move was ranked at).
#define CONTRIBUTE_KEY_ANALYSIS "analysis"
#define CONTRIBUTE_KEY_MEAN_SPREAD "mean_spread"
#define CONTRIBUTE_KEY_FIDELITY_PLIES "fidelity_plies"
// A simmed in-game position whose player inferred the opponent's leave from
// their previous move: how many distinct leaves the inference found, how many
// it drew in all, their mean equity, and the most drawn of them, each with its
// draws and equity, most drawn first. Absent on any other position.
#define CONTRIBUTE_KEY_INFERENCE "inference"
#define CONTRIBUTE_KEY_NUM_LEAVES "num_leaves"
#define CONTRIBUTE_KEY_TOTAL_DRAWS "total_draws"
#define CONTRIBUTE_KEY_AVERAGE_EQUITY "average_equity"
#define CONTRIBUTE_KEY_LEAVES "leaves"
#define CONTRIBUTE_KEY_LEAVE "leave"
#define CONTRIBUTE_KEY_DRAWS "draws"
// The leave's part, from 0 to 1, of the likelihood of every leave together.
// Only for an inference with temperatures, whose leaves are then listed by it
// and not by their draws.
#define CONTRIBUTE_KEY_SHARE "share"
#define CONTRIBUTE_ANALYSIS_STATIC "static"
#define CONTRIBUTE_ANALYSIS_SIM "sim"
#define CONTRIBUTE_ANALYSIS_PEG "peg"
#define CONTRIBUTE_ANALYSIS_ENDGAME "endgame"

// Leave generation ("leave_generation" job type).
#define CONTRIBUTE_KEY_FORCED_RACKS "forced_racks"
#define CONTRIBUTE_KEY_PREVIOUS_ARTIFACT_KEY "previous_artifact_key"
#define CONTRIBUTE_KEY_PREVIOUS_ARTIFACT_SHA256 "previous_artifact_sha256"
// There is deliberately no target_rack_count: the generation's rack target is
// server-only state (see config_contribute_leave_gen), and a task ends on
// num_games alone.
#define CONTRIBUTE_KEY_COUNT "count"
#define CONTRIBUTE_KEY_MEAN "mean"

#endif
