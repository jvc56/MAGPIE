#include "config.h"

#include "../compat/cfile.h"
#include "../compat/chttp.h"
#include "../compat/cpath.h"
#include "../compat/cpthread.h"
#include "../compat/cpthread_defs.h"
#include "../compat/ctime.h"
#include "../compat/memory_info.h"
#include "../def/autoplay_defs.h"
#include "../def/bai_defs.h"
#include "../def/belief_defs.h"
#include "../def/board_defs.h"
#include "../def/builder_defs.h"
#include "../def/config_defs.h"
#include "../def/contribute_defs.h"
#include "../def/equity_defs.h"
#include "../def/exec_defs.h"
#include "../def/game_defs.h"
#include "../def/game_history_defs.h"
#include "../def/inference_defs.h"
#include "../def/lamc_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/move_defs.h"
#include "../def/pat_defs.h"
#include "../def/peg_defs.h"
#include "../def/play_chooser_setting_defs.h"
#include "../def/play_feature_defs.h"
#include "../def/players_data_defs.h"
#include "../def/rack_defs.h"
#include "../def/sim_defs.h"
#include "../def/static_eval_defs.h"
#include "../def/thread_control_defs.h"
#include "../def/validated_move_defs.h"
#include "../ent/autoplay_results.h"
#include "../ent/autoplay_solver_settings.h"
#include "../ent/bag.h"
#include "../ent/board.h"
#include "../ent/board_layout.h"
#include "../ent/client_state.h"
#include "../ent/conversion_results.h"
#include "../ent/cube.h"
#include "../ent/cube_style.h"
#include "../ent/data_filepaths.h"
#include "../ent/endgame_results.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/game_history.h"
#include "../ent/game_timer.h"
#include "../ent/heat_map.h"
#include "../ent/inference_args.h"
#include "../ent/inference_carry.h"
#include "../ent/inference_results.h"
#include "../ent/klv.h"
#include "../ent/klv_csv.h"
#include "../ent/kwg.h"
#include "../ent/lamc_args.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/opening_book.h"
#include "../ent/pat.h"
#include "../ent/pat_lexicon.h"
#include "../ent/pat_utility.h"
#include "../ent/play_chooser_settings.h"
#include "../ent/player.h"
#include "../ent/players_data.h"
#include "../ent/pool_shift.h"
#include "../ent/rack.h"
#include "../ent/rack_value_table.h"
#include "../ent/rlamc_args.h"
#include "../ent/sim_args.h"
#include "../ent/sim_results.h"
#include "../ent/thread_control.h"
#include "../ent/transposition_table.h"
#include "../ent/trie.h"
#include "../ent/validated_move.h"
#include "../ent/win_pct.h"
#include "../str/endgame_string.h"
#include "../str/game_string.h"
#include "../str/inference_string.h"
#include "../str/move_string.h"
#include "../str/opening_book_string.h"
#include "../str/peg_string.h"
#include "../str/rack_string.h"
#include "../str/sim_string.h"
#include "../str/validated_moves_string.h"
#include "../util/hash.h"
#include "../util/io_util.h"
#include "../util/json.h"
#include "../util/string_util.h"
#include "analyze.h"
#include "autoplay.h"
#include "belief_sim.h"
#include "census_gen.h"
#include "cgp.h"
#include "contribute.h"
#include "contribute_tables.h"
#include "convert.h"
#include "cube_player.h"
#include "data_fetch.h"
#include "endgame.h"
#include "gameplay.h"
#include "gcg.h"
#include "get_gcg.h"
#include "help_table.h"
#include "inference.h"
#include "inference_temperature_fit.h"
#include "leave_blend.h"
#include "move_gen.h"
#include "move_gen_base.h"
#include "move_gen_threats.h"
#include "peg.h"
#include "peg_fit.h"
#include "play_chooser.h"
#include "play_feature_registry.h"
#include "rack_draw.h"
#include "simmer.h"
#include "task_watch.h"
#include <assert.h>
#include <ctype.h>
#include <float.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum {
#ifdef MAGPIE_BIG
  // The bytes a wordmap takes for each word: 35 (CSW24) to 40 (OSPS49).
  CONFIG_WORDMAP_BYTES_PER_WORD = 40,
#else
  // About 700: 640-700 for the English and German lexica, 420-520 for Catalan
  // and French.
  CONFIG_WORDMAP_BYTES_PER_WORD = 700,
#endif
};

// The share of a sim's time limit that the steering of its inference may
// take, when the limit counts the inference (-tliminfer), as autoplay's play
// chooser gives it of a turn's budget.
static const double SIM_STEER_BUDGET_FRACTION = 0.25;

enum {
  // The options of a PlayChooser setting: both players, player 1, player 2.
  PLAY_CHOOSER_FORMS_PER_SETTING = 3,
  // The most plays threats generates, however many are asked for: it
  // allocates a move for each up front.
  CONFIG_MAX_THREATS = 100,
  HELP_INDENT = 10,
  // The most usage or example lines a help entry has, plus its NULL ending.
  HELP_MAX_LINES = 10,
  // Option names wider than this take a line of their own in a list.
  HELP_OPTION_NAME_WIDTH = 30,
  HELP_COMMAND_NAME_WIDTH = 20,
  // Upper bound on the number of per-stage counts the -pegtopk CLI arg accepts.
  // This caps only the parse buffer; the solver itself imposes no stage limit.
  CONFIG_PEG_MAX_STAGES = 16,
  // The pre-endgame solver's endgame depth when it keeps every candidate
  // (-pegplies). On 41 positions with the player on turn 20 to 40 points
  // behind, 2 plies picked the same best play as 3 on 33 of the 34 both
  // finished in 15 minutes, but put its win% higher on 15 and never lower,
  // by up to 12.5 points; the end of the game agreed with 3 plies on every
  // one it could check. 3 plies took a median 2.7 times as long.
  CONFIG_DEFAULT_PEG_PLIES = 3,
  // The largest bag at which analyze's sim turns use RLAMC (-arlamcbag), and
  // the most the option takes: more than any bag holds.
  CONFIG_DEFAULT_ANALYZE_RLAMC_MAX_BAG = 14,
  CONFIG_ANALYZE_RLAMC_MAX_BAG_LIMIT = 1000,
  // The format -savesettings writes as -fileversion. Raise it whenever a
  // default that settings files record changes, and list the setting in
  // config_stale_settings.
  CONFIG_SETTINGS_VERSION = 3,
  // The table types that can be auto (the WMP), and the most tables a load
  // weighs: one of each for each player.
  CONFIG_AUTO_TABLE_ROLES = 1,
  CONFIG_AUTO_TABLE_MAX = 2,
  // The largest -apstaticbag, and autoplay_static_bag a task may state.
  CONFIG_MAX_AUTOPLAY_STATIC_BAG = 1000,
};

typedef void (*command_exec_func_t)(Config *, ErrorStack *);
typedef char *(*command_api_func_t)(Config *, ErrorStack *);
typedef char *(*command_status_func_t)(Config *);

typedef struct ParsedArg {
  char *name;
  char *shortest_unambiguous_name;
  char **values;
  int num_req_values;
  int num_values;
  int num_set_values;
  command_exec_func_t exec_func;
  command_api_func_t api_func;
  command_status_func_t status_func;
  bool is_hotkey;
  bool is_command;
} ParsedArg;

// How one player's inferences are steered (see -isteer).
typedef struct ConfigInferenceSteer {
  bool enabled;
  int racks;
  int rollouts;
  int max_bag;
} ConfigInferenceSteer;

// Its fields are in groups by what they are for, not by size: there is one of
// it.
// NOLINTNEXTLINE(clang-analyzer-optin.performance.Padding)
struct Config {
  char *data_paths;
  // See ConfigArgs.
  bool build_missing_wordmaps;
  // See ConfigArgs.
  bool auto_tables;
  // Per table type and player: set to auto. A wordmap (-wmp auto) is then
  // used when this machine has room for it, and the PAT weights (-pat auto),
  // the pre-endgame adjustments (-pegadjust auto) and the inference
  // temperatures are the player's own where the data has them. Only these
  // types' entries are used.
  bool table_auto[NUMBER_OF_DATA][2];
  // Per player: the pool shift is set to auto (-poolshift auto), the exact
  // leave values where the leaves have a rack value table.
  bool pool_shift_auto[2];
  int64_t auto_table_cap_bytes;
  // What config_choose_auto_tables last said it decided, so it says it again
  // only when that changes, not with every move in the memory free.
  char *auto_table_report;
  // Per table type and player, the key of the table auto last left out
  // (config_table_left_out_key), so it is passed over, unread and unsaid,
  // until something about it changes.
  char *table_left_out[NUMBER_OF_DATA][2];
  // The last peg solve's positionals (the candidate set and the move list,
  // NULL when not given), so that `peg resume` repeats them.
  char *peg_last_set_str;
  char *peg_last_moves_str;
  uint64_t max_iterations;
  // Each command's movegen budget (gen_start_movegen_limit); 0 is none.
  uint64_t movegen_limit;
  uint64_t min_play_iterations;
  double stop_cond_pct;
  double cutoff;
  // When a sim may stop or drop a play before it is beaten: the shared
  // settings, and each player's for autoplay.
  BAIPruneOptions prune_options;
  BAIPruneOptions player_prune_options[2];
  double utility_w_winpct;
  double utility_w_spread;
  double utility_spread_scale;
  char *record_filepath;
  char *settings_filename;
  double tt_fraction_of_mem;
  // The sim time limit. Each solver has its own, which no other reads; 0 is
  // unlimited for all of them.
  double time_limit_seconds;
  double endgame_time_limit_seconds;
  double peg_time_limit_seconds;
  uint64_t seed;
  double p1_stop_cond_pct;
  double p2_stop_cond_pct;
  uint64_t p1_max_iterations;
  uint64_t p2_max_iterations;
  uint64_t p1_min_play_iterations;
  uint64_t p2_min_play_iterations;
  double p1_time_limit_seconds;
  double p2_time_limit_seconds;
  // Whether the user has set the sim's per-play minimum and time limit (for
  // every sim, and each player's in autoplay): a sim with RLAMC on takes
  // RLAMC's own defaults for the ones not set (config_set_sim_args_rlamc).
  bool min_play_iterations_set;
  bool time_limit_set;
  bool p1_min_play_iterations_set;
  bool p2_min_play_iterations_set;
  bool p1_time_limit_set;
  bool p2_time_limit_set;
  // Whether the user has set -lamcevaluated and -lamcrounds (and -lamcfinal,
  // lamc_num_finalists_set): a sim with RLAMC on takes RLAMC's own depth 0
  // defaults for the ones not set.
  bool lamc_max_evaluated_set;
  bool lamc_max_rounds_set;
  // Each player's movegen budget for one move (-movebudget, -mb1, -mb2), and
  // the one a single player's analysis uses; 0 is none.
  uint64_t movegen_budget;
  uint64_t p1_movegen_budget;
  uint64_t p2_movegen_budget;
  // The last choose command's play and its search budget in seconds, and the
  // last decidechallenge command's verdict.
  Move chosen_move;
  double chosen_move_seconds;
  PlayChooserReport choose_report;
  bool has_chosen_move;
  bool challenge_move_is_phony;
  bool challenge_should_challenge;
  // Whether each player plays the opening book's best play on turn 0
  // (-book, -book1, -book2), from the book -obook loaded.
  bool use_book;
  bool p1_use_book;
  bool p2_use_book;
  // -sbook: see opening_book.
  bool sim_use_book;
  // The opening book -obook loaded, or NULL. A sim of the game's first move
  // shows its record instead of simulating, unless -sbook is false.
  OpeningBook *opening_book;
  // The record shown for the current position and moves, or NULL; anything
  // that resets the moves clears it.
  const OpeningBookRecord *opening_book_record;
  // Milliseconds per game. Negative disables PlayChooser; zero enables it
  // without a clock.
  double p1_play_chooser_time_ms;
  double p2_play_chooser_time_ms;
  // Each player's own settings of PlayChooser (-pcrlamc and the like).
  PlayChooserSettings play_chooser_settings[2];
  double overtime_period_ms;
  double p1_utility_w_winpct;
  double p2_utility_w_winpct;
  double p1_utility_w_spread;
  double p2_utility_w_spread;
  double p1_utility_spread_scale;
  double p2_utility_spread_scale;
  // Each player's autoplay endgame and pre-endgame solving.
  AutoplaySolverSettings solver_settings[2];
  WinPct *win_pcts;
  // The table named by -winpct, owned; NULL means the default for the
  // current letter distribution (see config_win_pct_target_name).
  char *win_pct_explicit_name;
  BoardLayout *board_layout;
  LetterDistribution *ld;
  PlayersData *players_data;
  ThreadControl *thread_control;
  Game *game;
  Game *game_backup;
  GameHistory *game_history;
  GameHistory *game_history_backup;
  MoveList *move_list;
  // The plays addmoves added to move_list since it was last reset, each
  // once, which a sim with LAMC simulates whatever the search picks (SimArgs.
  // added_play_indices); and for each, whether addmoves put it in the list,
  // which held it already otherwise.
  Move *added_moves;
  bool *added_moves_new;
  int num_added_moves;
  int added_moves_capacity;
  // How the next sims treat some of their plays besides playing them (a
  // challenge bonus, or challenged off): SimArgs.candidate_adjustments.
  // Cleared with the move list.
  SimCandidateAdjustment *sim_adjustments;
  int num_sim_adjustments;
  // The bingo bonus the entries in endgame_ctx's TT were found under.
  int endgame_tt_bingo_bonus;
  EndgameCtx *endgame_ctx;
  SimResults *sim_results;
  InferenceResults *inference_results;
  // -icarry: whether a softmax inference carries over what the opponent's
  // earlier plays said about the tiles they kept (see inference_carry.h),
  // and the tables of the game history's inferences.
  bool inference_carry;
  // -ibelief: whether a sim infers the opponent's last tile placement or
  // exchange with the belief networks of the players' lexicon
  // (belief_sim.h) instead of the inference of inference.h. belief_sim is
  // the networks, or NULL while the option is off or they cannot be used,
  // and belief_sim_key names what they were last looked for with, so that
  // they are looked for, and their absence said, once.
  // With inference_belief_auto (-ibelief auto), only where the lexicon has
  // networks that fit the game, without a line that says so elsewhere.
  bool inference_belief;
  bool inference_belief_auto;
  BeliefSim *belief_sim;
  char *belief_sim_key;
  // Why there are no networks for belief_sim_key, or NULL.
  char *belief_sim_unavailable;
  // The line that says so, or NULL once it was printed.
  char *belief_sim_untold;
  // What the networks made of the inference last written to
  // inference_results by infer or a sim, for the engine's report: whether
  // -ibelief was on for it, and when it was, what they said.
  bool belief_report_on;
  BeliefSimReport belief_report;
  // -isteer: whether a softmax inference of a tile placement is steered by a
  // simulation of a sample of the racks (see inference_steer.h), with
  // -isteerracks racks and -isteerrollouts rollouts of each play, when the
  // bag before the play held -isteerbag tiles or fewer.
  bool inference_steer;
  int inference_steer_racks;
  int inference_steer_rollouts;
  int inference_steer_max_bag;
  // The same for each autoplay player's own inferences. The -isteer options set
  // both players; a contribute task states each player's.
  ConfigInferenceSteer player_inference_steer[2];
  InferenceCarry *inference_carry_tables;
  EndgameResults *endgame_results;
  PegPoll *peg_poll;
  // Held by status while it draws the game, and by a solve while it updates the
  // game and arms the poll: after that the solve leaves the game alone.
  cpthread_mutex_t peg_status_mutex;
  AutoplayResults *autoplay_results;
  ConversionResults *conversion_results;
  GameStringOptions *game_string_options;
  GetGCGResult gcg_result;
  PegResult peg_result;
  PegCheckpoint *peg_checkpoint;
  Board *peg_outcomes_board;
  LetterDistribution *peg_outcomes_ld;
  ParsedArg *pargs[NUMBER_OF_ARG_TOKENS];
  arg_token_t exec_parg_token;
  exec_mode_t exec_mode;
  int bingo_bonus;
  int challenge_bonus;
  // The doubling cube's limit in new games (see cube.h), and how each computer
  // player plays it.
  int cube_limit;
  CubeStyle cube_styles[2];
  // The cube players autoplay's cubestyles recorder compares.
  CubeStyleList compared_cube_styles;
  gcg_scores_t gcg_scores;
  int num_plays;
  int max_num_display_plays;
  // Each seat's cap on the ranked plays a captured position keeps, set by a
  // contribute task from each player's num_plays_recorded; 0 is
  // max_num_display_plays.
  int position_play_caps[2];
  int num_small_plays;
  int plies;
  int shplies;
  int endgame_plies;
  int endgame_top_k;
  // The endgame solver's best-reply shortcuts (-ebestreply); see
  // EndgameArgs.disable_best_reply_shortcuts.
  bool endgame_best_reply_shortcuts;
  // PEG scenario-sampling stride (halving stages, bag >= 3). 0 = solver
  // default.
  int peg_num_stages;
  // The endgame depth of a solve that keeps every candidate (-pegplies); 0 =
  // to the end of the game.
  int peg_plies;
  int peg_scenario_stride;
  // AUTOPLAY_TYPE_LEAVE_GEN only: see AutoplayArgs.leavegen_max_games, which
  // this feeds via config_fill_autoplay_args. 0 = unbounded (the CLI
  // leavegen command's default, since leavegen is bounded by its rack
  // targets rather than by a game count); only the contribute
  // leave_generation executor sets this.
  uint64_t leavegen_max_games;
  // AUTOPLAY_TYPE_LEAVE_GEN only: see AutoplayArgs.leavegen_write_files. True
  // except while the contribute leave_generation executor runs.
  bool leavegen_write_files;
  // Outcomes-column wrapping: max whole-line width (-pegoutwidth, clamped up so
  // the cell always fits the label + a worst-case token) and max wrapped lines
  // per cell (-pegoutlines, 0 = unlimited). When a cell is truncated, the full
  // chart is written to a timestamped file under data/pegcharts/.
  int peg_out_width;
  int peg_out_lines;
  Equity eq_margin_inference;
  Equity inference_temperature;
  Equity eq_margin_movegen;
  int num_threads;
  int print_interval;
  bai_sampling_rule_t sampling_rule;
  bai_threshold_t threshold;
  game_variant_t game_variant;
  int p1_sim_plies;
  int p2_sim_plies;
  int p1_num_plays;
  int p2_num_plays;
  int overtime_penalty_points;
  bai_threshold_t p1_threshold;
  bai_threshold_t p2_threshold;
  bai_sampling_rule_t p1_sampling_rule;
  bai_sampling_rule_t p2_sampling_rule;
  Equity p1_eq_margin_inference;
  Equity p1_inference_temperature;
  Equity p2_eq_margin_inference;
  Equity p2_inference_temperature;
  // How far inferences trust the opponent's use of the doubling cube
  // (-icube): the run-wide ones, and each player's own.
  double inference_cube_trust;
  double player_inference_cube_trust[2];
  multi_threading_mode_t multi_threading_mode;
  // PEG per-stage candidate counts (halving stages 1..N), parsed from -pegtopk.
  // peg_num_stages == 0 means "use the solver's built-in default schedule".
  // CONFIG_PEG_MAX_STAGES bounds only the CLI parse buffer, not the solver.
  int peg_stage_top_k[CONFIG_PEG_MAX_STAGES];
  bool ld_changed;
  // Show the blended utility (BU) column when printing sim results.
  bool show_bu;
  // PEG pessimistic opponent model (-pegpess, the default); else rational.
  bool peg_pessimistic;
  // PEG solves every endgame for its exact spread, which breaks ties in win%
  // (-pegspread); else it looks only for wins.
  bool peg_rank_spread;
  // Whether -pegncaps, -pegndepth and -pegnstrides were given. They set the
  // nested schedule of both autoplay players (solver_settings) and of the peg
  // command and analyze; until they are given, peg and analyze use the
  // schedule that suits the solve (config_fill_peg_args).
  bool peg_nested_cand_caps_set;
  bool peg_nested_depth_set;
  bool peg_nested_strides_set;
  // PEG nested inner-peg lookahead for non-emptier leaves (-pegnested). On by
  // default (depth 1); off restores the flat greedy/pessimistic rollout.
  bool peg_nested;
  // Show per-scenario outcomes column for the best candidate (-pegoutcomes).
  bool peg_show_outcomes;
  bool use_game_pairs;
  bool human_readable;
  bool peg_json;
  bool show_mistakes;
  // The largest bag analyze solves with PEG (-apegmaxbag); 0 = none.
  int analyze_peg_max_bag;
  // The largest bag at which analyze's sim turns use RLAMC (-arlamcbag); 0 =
  // none.
  int analyze_rlamc_max_bag;
  // Whether -eplies was given; until then analyze searches its endgame
  // turns to the end of the game.
  bool endgame_plies_set;
  // Whether analyze's endgame turns are solved with a full window, for their
  // exact spreads (-aegspread), rather than first-win.
  bool analyze_endgame_spread;
  bool use_small_plays;
  bool sim_with_inference;
  bool sim_margin_forecast;
  bool sim_bag_cycle;
  // -tliminfer: whether a sim's time limit (-tlim) counts the inference
  // before it. Off, as the limit has always meant only the sim.
  bool sim_time_limit_includes_inference;
  // -scensus: true or false, or auto (sim_census_rollout_auto, with
  // sim_census_rollout set), which steers a sim's rollouts with the census
  // when it fits in this machine's memory and the sim's rollouts pay for its
  // build (census_rollout_auto_fits, census_rollout_prepare_if_it_pays).
  bool sim_census_rollout;
  // Who searches with LAMC (see lamc_args).
  bool sim_lamc;
  bool p1_sim_lamc;
  bool p2_sim_lamc;
  // Whether the user has set -lamcfinal (see lamc_max_evaluated_set).
  bool lamc_num_finalists_set;
  // The LAMC settings: the run-wide ones (-lamc*), and each player's in
  // autoplay, which the -lamc* settings set too but a contribute task states
  // per player. Their enabled is unused: the three flags above say who
  // searches.
  LamcArgs lamc_args;
  LamcArgs p1_lamc_args;
  LamcArgs p2_lamc_args;
  // -rlamc, and the per-player -rlamc1 and -rlamc2, which default to it.
  RlamcArgs sim_rlamc;
  RlamcArgs p1_sim_rlamc;
  RlamcArgs p2_sim_rlamc;
  // -apstaticbag (see AutoplayArgs.static_until_bag).
  int autoplay_static_bag;
  // -sfinish (see SimArgs.finish_endgame), and the per-player -sfinish1 and
  // -sfinish2 for autoplay, which default to it.
  bool sim_finish;
  bool p1_sim_finish;
  bool p2_sim_finish;
  bool sim_census_rollout_auto;
  bool use_heat_map;
  bool print_boards;
  // A config contribute's tasks run in (config_create_for_contribute): its
  // autoplay prints no results, which go to the server instead.
  bool contribute_task;
  // What contribute tells someone watching it of its tasks, and the settings
  // file it reads when its command names none (config_set_contribute_run). Both
  // are the caller's; NULL, and nothing is told, for a run no one watches.
  TaskWatch *task_watch;
  const char *contribute_settings_path;
  bool print_on_finish;
  bool show_game_with_moves;
  bool show_prompt;
  bool save_settings;
  // Whether the players start on -poolshift auto (see
  // ConfigArgs.auto_pool_shift).
  bool pool_shift_starts_auto;
  // Each player's pool shift weight (-poolshift, -poolshift1, -poolshift2),
  // in thousandths: what the players' data is given, except while a command
  // that trains static values runs (see config_update_pool_shift). A player
  // set to auto has no weight of its own: its entry is 0 and unread.
  int pool_shift_weights[2];
  // Per player, what was last said of a rack value table auto could not use,
  // so that it is said once and not with every command.
  char *pool_shift_reports[2];
  // The full racks' values a player's exact leave values read (-poolshift
  // exact): loaded by the name of the player's leaves. The second player's
  // is the first's when both read the same.
  RackValueTable *exact_leave_values[2];
  // The identity (get_file_identity) of the file each player's lexical data
  // was read from, as of the last contribute load; NULL for data that load
  // did not read or could not stat. See config_contribute_evict_changed_data.
  char *contribute_loaded_identities[NUMBER_OF_DATA][2];
  // The same for the letter distribution and the board layout, which are
  // cached by name as well (config_contribute_reload_changed_ld_and_layout).
  char *contribute_ld_identity;
  char *contribute_layout_identity;
  bool autosave_gcg;
  bool fg_required;
  // Plies of net result a PAT training label spans.
  int pat_label_plies;
  bool p1_sim_with_inference;
  bool p2_sim_with_inference;
  bool p1_sim_margin_forecast;
  bool p2_sim_margin_forecast;
  bool p1_sim_bag_cycle;
  bool p2_sim_bag_cycle;
  // Set when the most recent sim ran inference internally and it completed
  // (not interrupted). Separate from inference_results's own valid flag,
  // which a sim-driven inference deliberately does not set so that an
  // explicit "infer" command's display isn't clobbered by a sim side
  // effect; this flag lets config_save_live_results_to_game_event still
  // archive that inference alongside the sim's results. Cleared whenever
  // sim_results is invalidated.
  bool sim_used_valid_inference;
  // Whether the next sims that infer use the inference already in
  // inference_results rather than inferring again: set by a caller that knows
  // those results are a finished sim inference of the same position with the
  // same inference settings (engine_dispatch.c, a sim run again).
  bool sim_reuse_inference;
  // Whether the next sims list their plays while they infer
  // (SimArgs.list_plays_during_inference).
  bool sim_lists_plays_during_inference;
  // Whether a settings file is being loaded, while which a player set to auto
  // has no pool shift (see config_load_settings).
  bool pool_shift_auto_waits;
};

void parsed_arg_create(Config *config, arg_token_t arg_token, const char *name,
                       int num_req_values, int num_values,
                       command_exec_func_t command_exec_func,
                       command_api_func_t command_api_func,
                       command_status_func_t command_status_func,
                       const bool is_hotkey, const bool is_command) {
  ParsedArg *parsed_arg = malloc_or_die(sizeof(ParsedArg));
  parsed_arg->num_req_values = num_req_values;
  parsed_arg->num_values = num_values;
  parsed_arg->values = malloc_or_die(sizeof(char *) * parsed_arg->num_values);
  for (int i = 0; i < parsed_arg->num_values; i++) {
    parsed_arg->values[i] = NULL;
  }
  parsed_arg->name = string_duplicate(name);
  parsed_arg->num_set_values = 0;
  parsed_arg->exec_func = command_exec_func;
  parsed_arg->api_func = command_api_func;
  parsed_arg->status_func = command_status_func;
  parsed_arg->is_hotkey = is_hotkey;
  parsed_arg->is_command = is_command;

  config->pargs[arg_token] = parsed_arg;
}

void parsed_arg_destroy(ParsedArg *parsed_arg) {
  if (!parsed_arg) {
    return;
  }

  free(parsed_arg->name);
  free(parsed_arg->shortest_unambiguous_name);

  if (parsed_arg->values) {
    for (int i = 0; i < parsed_arg->num_values; i++) {
      free(parsed_arg->values[i]);
    }
    free(parsed_arg->values);
  }

  free(parsed_arg);
}

// Parsed arg getters

ParsedArg *config_get_parg(const Config *config, arg_token_t arg_token) {
  return config->pargs[arg_token];
}

command_exec_func_t config_get_parg_exec_func(const Config *config,
                                              arg_token_t arg_token) {
  return config_get_parg(config, arg_token)->exec_func;
}

command_api_func_t config_get_parg_api_func(const Config *config,
                                            arg_token_t arg_token) {
  return config_get_parg(config, arg_token)->api_func;
}

command_status_func_t config_get_parg_status_func(const Config *config,
                                                  arg_token_t arg_token) {
  return config_get_parg(config, arg_token)->status_func;
}

const char *config_get_parg_name(const Config *config, arg_token_t arg_token) {
  return config_get_parg(config, arg_token)->name;
}

const char *config_get_current_exec_name(const Config *config) {
  if (config->exec_parg_token == NUMBER_OF_ARG_TOKENS) {
    return NULL;
  }
  return config_get_parg_name(config, config->exec_parg_token);
}

// Returns NULL if the value was not set in the most recent config load call.
const char *config_get_parg_value(const Config *config, arg_token_t arg_token,
                                  int value_index) {
  ParsedArg *parg = config_get_parg(config, arg_token);
  if (value_index >= parg->num_values) {
    log_fatal("value index exceeds number of values for %d: %d >= %d",
              arg_token, value_index, parg->num_values);
  }
  const char *ret_val = NULL;
  if (value_index < parg->num_set_values) {
    ret_val = parg->values[value_index];
  }
  return ret_val;
}

int config_get_parg_num_set_values(const Config *config,
                                   arg_token_t arg_token) {
  return config_get_parg(config, arg_token)->num_set_values;
}

int config_get_parg_num_req_values(const Config *config,
                                   arg_token_t arg_token) {
  return config_get_parg(config, arg_token)->num_req_values;
}

// Config getters

const char *config_get_data_paths(const Config *config) {
  return config->data_paths;
}

exec_mode_t config_get_exec_mode(const Config *config) {
  return config->exec_mode;
}

int config_get_bingo_bonus(const Config *config) { return config->bingo_bonus; }

gcg_scores_t config_get_gcg_scores(const Config *config) {
  return config->gcg_scores;
}

int config_get_num_plays(const Config *config) { return config->num_plays; }

int config_get_num_small_plays(const Config *config) {
  return config->num_small_plays;
}
int config_get_plies(const Config *config) { return config->plies; }

int config_get_shplies(const Config *config) { return config->shplies; }

bool config_get_show_bu(const Config *config) { return config->show_bu; }

int config_get_endgame_plies(const Config *config) {
  return config->endgame_plies;
}

int config_get_endgame_top_k(const Config *config) {
  return config->endgame_top_k;
}

uint64_t config_get_player_movegen_budget(const Config *config,
                                          int player_index) {
  return player_index == 0 ? config->p1_movegen_budget
                           : config->p2_movegen_budget;
}

uint64_t config_get_movegen_limit(const Config *config) {
  return config->movegen_limit;
}

uint64_t config_get_max_iterations(const Config *config) {
  return config->max_iterations;
}

double config_get_stop_cond_pct(const Config *config) {
  return config->stop_cond_pct;
}

int config_get_player_inference_steer_racks(const Config *config,
                                            int player_index) {
  const ConfigInferenceSteer *steer =
      &config->player_inference_steer[player_index];
  return steer->enabled ? steer->racks : 0;
}

uint64_t config_get_seed(const Config *config) { return config->seed; }

double config_get_tt_fraction_of_mem(const Config *config) {
  return config->tt_fraction_of_mem;
}

double config_get_utility_w_winpct(const Config *config) {
  return config->utility_w_winpct;
}
double config_get_utility_w_spread(const Config *config) {
  return config->utility_w_spread;
}
double config_get_utility_spread_scale(const Config *config) {
  return config->utility_spread_scale;
}
double config_get_p1_utility_w_winpct(const Config *config) {
  return config->p1_utility_w_winpct;
}
double config_get_p1_utility_w_spread(const Config *config) {
  return config->p1_utility_w_spread;
}
double config_get_p1_utility_spread_scale(const Config *config) {
  return config->p1_utility_spread_scale;
}
double config_get_p2_utility_w_winpct(const Config *config) {
  return config->p2_utility_w_winpct;
}
double config_get_p2_utility_w_spread(const Config *config) {
  return config->p2_utility_w_spread;
}
double config_get_p2_utility_spread_scale(const Config *config) {
  return config->p2_utility_spread_scale;
}

BoardLayout *config_get_board_layout(const Config *config) {
  return config->board_layout;
}

game_variant_t config_get_game_variant(const Config *config) {
  return config->game_variant;
}

WinPct *config_get_win_pcts(const Config *config) { return config->win_pcts; }

multi_threading_mode_t config_get_multi_threading_mode(const Config *config) {
  return config->multi_threading_mode;
}

bool config_get_use_game_pairs(const Config *config) {
  return config->use_game_pairs;
}

bool config_get_use_small_plays(const Config *config) {
  return config->use_small_plays;
}

bool config_get_human_readable(const Config *config) {
  return config->human_readable;
}

void config_set_human_readable(Config *config, bool human_readable) {
  config->human_readable = human_readable;
}

void config_set_leavegen_write_files(Config *config, bool write_files) {
  config->leavegen_write_files = write_files;
}

bool config_get_show_mistakes(const Config *config) {
  return config->show_mistakes;
}

bool config_get_show_prompt(const Config *config) {
  return config->show_prompt;
}

bool config_get_save_settings(const Config *config) {
  return config->save_settings;
}

bool config_get_fg_required(const Config *config) {
  return config->fg_required;
}

PlayersData *config_get_players_data(const Config *config) {
  return config->players_data;
}

LetterDistribution *config_get_ld(const Config *config) { return config->ld; }

ThreadControl *config_get_thread_control(const Config *config) {
  return config->thread_control;
}

Game *config_get_game(const Config *config) { return config->game; }

GameHistory *config_get_game_history(const Config *config) {
  return config->game_history;
}

const OpeningBookRecord *config_get_opening_book_record(const Config *config) {
  return config->opening_book_record;
}

MoveList *config_get_move_list(const Config *config) {
  return config->move_list;
}

SimResults *config_get_sim_results(const Config *config) {
  return config->sim_results;
}

bool config_get_belief_report(const Config *config,
                              const BeliefSimReport **report,
                              const char **unavailable) {
  *report = NULL;
  *unavailable = NULL;
  if (!config->belief_report_on) {
    return false;
  }
  if (config->belief_sim == NULL) {
    *unavailable = config->belief_sim_unavailable != NULL
                       ? config->belief_sim_unavailable
                       : "the belief networks are not loaded";
  } else {
    *report = &config->belief_report;
  }
  return true;
}

InferenceResults *config_get_inference_results(const Config *config) {
  return config->inference_results;
}

EndgameResults *config_get_endgame_results(const Config *config) {
  return config->endgame_results;
}

const PegResult *config_get_peg_result(const Config *config) {
  return &config->peg_result;
}

bool config_read_peg_poll(Config *config, PegPollSnapshot *snapshot) {
  cpthread_mutex_lock(&config->peg_status_mutex);
  const bool armed = peg_poll_is_armed(config->peg_poll);
  if (armed) {
    peg_poll_read(config->peg_poll, snapshot);
  }
  cpthread_mutex_unlock(&config->peg_status_mutex);
  return armed;
}

void config_copy_peg_outcomes(Config *config, PegCandOutcomes **outcomes,
                              int *count) {
  cpthread_mutex_lock(&config->peg_status_mutex);
  *outcomes = NULL;
  *count = 0;
  if (peg_poll_is_armed(config->peg_poll)) {
    peg_poll_copy_outcomes(config->peg_poll, outcomes, count);
  }
  cpthread_mutex_unlock(&config->peg_status_mutex);
}

AutoplayResults *config_get_autoplay_results(const Config *config) {
  return config->autoplay_results;
}

const char *config_get_settings_filename(const Config *config) {
  return config->settings_filename;
}

int config_get_num_threads(const Config *config) { return config->num_threads; }

int config_get_print_interval(const Config *config) {
  return config->print_interval;
}

Equity config_get_inference_temperature(const Config *config) {
  return config->inference_temperature;
}

Equity config_get_p1_inference_temperature(const Config *config) {
  return config->p1_inference_temperature;
}

Equity config_get_p2_inference_temperature(const Config *config) {
  return config->p2_inference_temperature;
}

double config_get_inference_cube_trust(const Config *config) {
  return config->inference_cube_trust;
}

double config_get_player_inference_cube_trust(const Config *config,
                                              const int player_index) {
  return config->player_inference_cube_trust[player_index];
}

Equity config_get_eq_margin_inference(const Config *config) {
  return config->eq_margin_inference;
}

Equity config_get_p1_eq_margin_inference(const Config *config) {
  return config->p1_eq_margin_inference;
}

Equity config_get_p2_eq_margin_inference(const Config *config) {
  return config->p2_eq_margin_inference;
}

bool config_exec_parg_is_set(const Config *config) {
  return config->exec_parg_token != NUMBER_OF_ARG_TOKENS;
}

bool config_continue_on_coldstart(const Config *config) {
  // Each of these conditions indicates that the user wants to continue running
  // commands
  return config->exec_parg_token == ARG_TOKEN_SET ||
         config->exec_parg_token == ARG_TOKEN_CGP ||
         config->exec_parg_token == ARG_TOKEN_LOAD ||
         !config_exec_parg_is_set(config) ||
         config_get_parg_num_set_values(config, ARG_TOKEN_EXEC_MODE) > 0;
}

// Config command execution helper functions

void config_fill_game_args(const Config *config, GameArgs *game_args) {
  game_args->players_data = config->players_data;
  game_args->board_layout = config->board_layout;
  game_args->ld = config->ld;
  game_args->bingo_bonus = config->bingo_bonus;
  game_args->game_variant = config->game_variant;
  game_args->seed = config->seed;
}

Game *config_game_create(const Config *config) {
  GameArgs game_args;
  config_fill_game_args(config, &game_args);
  return game_create(&game_args);
}

void config_game_update(const Config *config, Game *game) {
  GameArgs game_args;
  config_fill_game_args(config, &game_args);
  game_update(game, &game_args);
}

// Creates a game if none exists or recreates the game
// if the ld size or other dynamically allocated
// data sizes have changed.
//
// Preconditions:
//  - The config is loaded
void config_init_game(Config *config) {
  if (!config->game) {
    config->game = config_game_create(config);
  } else {
    config_game_update(config, config->game);
  }
}

void config_set_sim_reuse_inference(Config *config, const bool reuse) {
  config->sim_reuse_inference = reuse;
}

void config_swap_inference(Config *config, KeptInference *kept) {
  const KeptInference current = {
      .results = config->inference_results,
      .belief_report_on = config->belief_report_on,
      .belief_report = config->belief_report,
  };
  config->inference_results =
      kept->results ? kept->results : inference_results_create(NULL);
  config->belief_report_on = kept->belief_report_on;
  config->belief_report = kept->belief_report;
  // Only an explicit infer's results show as the position's own.
  inference_results_set_valid_for_current_game_state(config->inference_results,
                                                     false);
  *kept = current;
}

void config_set_sim_lists_plays_during_inference(Config *config,
                                                 const bool lists) {
  config->sim_lists_plays_during_inference = lists;
}

bool config_get_sim_used_valid_inference(const Config *config) {
  return config->sim_used_valid_inference;
}

void config_set_sim_candidate_adjustments(
    Config *config, const SimCandidateAdjustment *adjustments,
    const int num_adjustments) {
  free(config->sim_adjustments);
  config->sim_adjustments = NULL;
  config->num_sim_adjustments = 0;
  if (num_adjustments <= 0) {
    return;
  }
  config->sim_adjustments =
      malloc_or_die(sizeof(SimCandidateAdjustment) * (size_t)num_adjustments);
  memcpy(config->sim_adjustments, adjustments,
         sizeof(SimCandidateAdjustment) * (size_t)num_adjustments);
  config->num_sim_adjustments = num_adjustments;
}

void config_reset_move_list_and_invalidate_sim_results(Config *config) {
  config->num_added_moves = 0;
  config_set_sim_candidate_adjustments(config, NULL, 0);
  if (config->move_list) {
    move_list_reset(config->move_list);
    Rack new_move_list_rack;
    rack_set_dist_size_and_reset(&new_move_list_rack, 0);
    if (config->game) {
      const Rack *player_on_turn_rack = player_get_rack(game_get_player(
          config->game, game_get_player_on_turn_index(config->game)));
      new_move_list_rack = *player_on_turn_rack;
    }
    move_list_set_rack(config->move_list, &new_move_list_rack);
  }
  sim_results_set_valid_for_current_game_state(config->sim_results, false);
  config->sim_used_valid_inference = false;
  config->opening_book_record = NULL;
}

// Forgets the last PEG solve. Its ranking, live poll and outcomes snapshot
// describe the position it solved, so none of them may outlive that position's
// game. The resume checkpoint stays: it is keyed by the position and settings
// it was saved for, and a resume anywhere else discards it.
static void config_reset_peg_results(Config *config) {
  peg_result_destroy(&config->peg_result);
  config->peg_result.last_completed_stage = -1;
  peg_poll_reset(config->peg_poll);
  board_destroy(config->peg_outcomes_board);
  config->peg_outcomes_board = NULL;
  ld_destroy(config->peg_outcomes_ld);
  config->peg_outcomes_ld = NULL;
}

void config_invalidate_everything(Config *config,
                                  const bool is_loading_game_history) {
  config_reset_move_list_and_invalidate_sim_results(config);
  inference_results_set_valid_for_current_game_state(config->inference_results,
                                                     false);
  endgame_results_set_valid_for_current_game_state(config->endgame_results,
                                                   false);
  config_reset_peg_results(config);
  if (!is_loading_game_history) {
    game_history_reset(config->game_history);
    game_history_set_cube_limit(config->game_history, config->cube_limit);
  }
}

void update_game_history_with_config(Config *config) {
  if (!config->ld) {
    return;
  }
  const char *ld_name = ld_get_name(config->ld);
  if (ld_name) {
    game_history_set_ld_name(config->game_history, ld_name);
  }
  const char *existing_p1_lexicon_name = players_data_get_data_name(
      config->players_data, PLAYERS_DATA_TYPE_KWG, 0);
  if (existing_p1_lexicon_name) {
    game_history_set_lexicon_name(config->game_history,
                                  existing_p1_lexicon_name);
  }
  game_history_set_board_layout_name(
      config->game_history, board_layout_get_name(config->board_layout));
  game_history_set_game_variant(config->game_history, config->game_variant);
}

void config_init_move_list(Config *config, int capacity) {
  if (!config->move_list) {
    config->move_list = move_list_create(capacity);
  }
}

void config_recreate_move_list(Config *config, int capacity,
                               move_list_type_t list_type) {
  if (list_type == MOVE_LIST_TYPE_DEFAULT) {
    config_init_move_list(config, capacity);
    if (move_list_get_capacity(config->move_list) == capacity) {
      config_reset_move_list_and_invalidate_sim_results(config);
    } else {
      move_list_destroy(config->move_list);
      config->move_list = move_list_create(capacity);
      config->num_added_moves = 0;
    }
  } else if (list_type == MOVE_LIST_TYPE_SMALL) {
    if (!config->move_list) {
      config->move_list = move_list_create_small(capacity);
      config_reset_move_list_and_invalidate_sim_results(config);
    }
  }
}

void string_to_int_or_push_error(const char *int_str_name, const char *int_str,
                                 int min, int max, error_code_t error_code,
                                 int *dest, ErrorStack *error_stack) {
  *dest = string_to_int(int_str, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    error_stack_push(
        error_stack, error_code,
        get_formatted_string("failed to parse value '%s' for argument '%s'",
                             int_str, int_str_name));
  }
  if (*dest < min || *dest > max) {
    error_stack_push(
        error_stack, error_code,
        get_formatted_string(
            "value for %s must be between %d and %d inclusive, but got '%s'",
            int_str_name, min, max, int_str));
  }
}

void load_rack_or_push_to_error_stack(const char *rack_str,
                                      const LetterDistribution *ld,
                                      error_code_t error_code, Rack *rack,
                                      ErrorStack *error_stack) {
  const int num_mls = rack_set_to_string_unblanked(ld, rack, rack_str);
  if (num_mls < 0) {
    error_stack_push(
        error_stack, error_code,
        get_formatted_string("failed to parse rack '%s'", rack_str));
  } else if (num_mls > RACK_SIZE) {
    error_stack_push(
        error_stack, error_code,
        get_formatted_string(
            "rack '%s' has %d tiles which exceeds the maximum rack size of %d",
            rack_str, num_mls, RACK_SIZE));
  }
}

// Returns true if the config has all of the required
// data to create a game.
bool config_has_game_data(const Config *config) {
  // We use the letter distribution as a proxy for
  // whether the game data has been loaded because
  // the config load logic ensures that lexicons
  // and leaves are guaranteed to be loaded successfully before
  // the letter distribution.
  return config->ld != NULL;
}

// Config execution functions

// Config loading for primitive types

void config_load_int(const Config *config, arg_token_t arg_token, int min,
                     int max, int *value, ErrorStack *error_stack) {
  const char *int_str = config_get_parg_value(config, arg_token, 0);
  if (!int_str) {
    return;
  }
  int new_value = string_to_int(int_str, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG,
        get_formatted_string("failed to parse integer value for %s: %s",
                             config_get_parg_name(config, arg_token), int_str));
    return;
  }
  if (new_value < min || new_value > max) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS,
        get_formatted_string("integer value for %s must be between %d and %d "
                             "inclusive, but got %s",
                             config_get_parg_name(config, arg_token), min, max,
                             int_str));
    return;
  }
  *value = new_value;
}

void config_load_double(const Config *config, arg_token_t arg_token, double min,
                        double max, double *value, ErrorStack *error_stack) {
  const char *double_str = config_get_parg_value(config, arg_token, 0);
  if (!double_str) {
    return;
  }
  double new_value = string_to_double(double_str, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_MALFORMED_DOUBLE_ARG,
                     get_formatted_string(
                         "failed to parse decimal value for %s: %s",
                         config_get_parg_name(config, arg_token), double_str));
    return;
  }
  if (!isfinite(new_value) || new_value < min || new_value > max) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_DOUBLE_ARG_OUT_OF_BOUNDS,
        get_formatted_string(
            "decimal value for %s must be between %f and %f inclusive, but "
            "got %s",
            config_get_parg_name(config, arg_token), min, max, double_str));
    return;
  }
  *value = new_value;
}

void config_load_bool(const Config *config, arg_token_t arg_token, bool *value,
                      ErrorStack *error_stack) {
  const char *bool_str = config_get_parg_value(config, arg_token, 0);
  if (!bool_str) {
    return;
  }
  if (has_iprefix(bool_str, "true")) {
    *value = true;
  } else if (has_iprefix(bool_str, "false")) {
    *value = false;
  } else {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_MALFORMED_BOOL_ARG,
                     get_formatted_string(
                         "failed to parse bool value for %s: %s",
                         config_get_parg_name(config, arg_token), bool_str));
  }
}

void config_load_uint64(const Config *config, arg_token_t arg_token,
                        uint64_t min, uint64_t *value,
                        ErrorStack *error_stack) {
  const char *int_str = config_get_parg_value(config, arg_token, 0);
  if (!int_str) {
    return;
  }
  uint64_t new_value;
  bool success = true;
  if (!is_all_digits_or_empty(int_str)) {
    success = false;
  } else {
    new_value = string_to_uint64(int_str, error_stack);
  }
  if (!success || !error_stack_is_empty(error_stack)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG,
                     get_formatted_string(
                         "failed to parse nonnegative integer value for %s: %s",
                         config_get_parg_name(config, arg_token), int_str));
  } else if (new_value < min) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS,
        get_formatted_string(
            "integer value for %s must be at least %" PRIu64 ", but got %s",
            config_get_parg_name(config, arg_token), min, int_str));
    return;
  } else {
    *value = new_value;
  }
}

// Generic execution and status functions

// Used for pargs that are not commands.
void execute_fatal(Config *config,
                   ErrorStack __attribute__((unused)) * error_stack) {
  log_fatal("attempted to execute nonexecutable argument (arg token %d)",
            config->exec_parg_token);
}

char *str_api_fatal(Config *config,
                    ErrorStack __attribute__((unused)) * error_stack) {
  execute_fatal(config, error_stack);
  return empty_string();
}

// birdtest refuses a claim from a build below its MIN_MAGPIE_VERSION, and that
// floor is the only way it can keep a build that computes a wrong result off
// its jobs. So the version moves with every change that can alter what a task
// computes or submits, and the floor moves with it. 0.1.1: a capturing static
// player no longer plays its worst move (dfc79f1a); a leave task plays the KLV
// it fetched rather than the one before it, verified against the server's
// hash; a 429 no longer sleeps for hours, nor ends a run. 0.1.2: a task on a
// second lexicon no longer reads the first's rack info table through the move
// generator's cache (a crash, or the wrong lexicon's leaves); each captured
// position names its mover and keeps that player's num_plays_recorded; a
// simming player's candidates follow its sort type. 0.1.3: a wordmap, word
// info table or rack info table is used as the disk allows, never required --
// one that does not fit beyond `diskreserve` is skipped, and the result names
// it (`derived_skipped`); a full disk during a rack info table's build skips
// the table rather than ending the run; one that does not fit in the memory
// beyond `memreserve`, to build or to hold, is skipped the same way; the
// claim's derived files carry their sizes (`bytes`). 0.1.5: an opening-rack
// request may state each rack's `candidates`, the moves a later pass ranks in
// place of every play -- birdtest's reanalysis of a rack's first-pass
// leaders, which only a build that reads them can run. 0.2.0: a file a job pins
// that this contributor does not have is fetched from the server (the claim's
// expected files carry `bytes` and `sources`) rather than declined -- so a job
// whose pinned files no tarball carries any more can be run; and a simulating
// player states its rollout finish, LAMC and RLAMC settings (`sim_finish`,
// `lamc`, `rlamc`), and a games or game_pairs request its static opening
// (`autoplay_static_bag`), each of which an earlier build forced off -- so a
// job that turns any of them on needs this build; a games or game_pairs player
// may open each game with an opening book
// (`opening_book`, its bytes a `book` file of the claim's expected data),
// which an earlier build cannot check; and inference carry-over (-icarry),
// on by default in MAGPIE since it was added, is off in every task, as it was
// before it existed, until birdtest can state it. 0.3.0: a games or game_pairs
// player may have PlayChooser choose its plays, on its movegen budget alone
// (`play_chooser`, with the book it opens with if this contributor has it);
// states the small tables it plays with, each pinned by the claim (`pat`,
// `inference_temperatures`, `peg_adjust`), and has no other; and states
// whether its inferences are steered (`inference_steer`), which they are
// otherwise not, though this build steers by default where there are
// temperatures. An earlier build ignores all five and would play such a player
// as a plain static or simulating one, so a job that states any of them needs
// this build. A weighted inference reports each leave's `share`.
#define MAGPIE_VERSION "0.3.5"

const char *config_get_magpie_version(void) { return MAGPIE_VERSION; }

const AutoplaySolverSettings *
config_get_player_solver_settings(const Config *config, int player_index) {
  return &config->solver_settings[player_index == 0 ? 0 : 1];
}

int config_get_player_sim_plies(const Config *config, int player_index) {
  return player_index == 0 ? config->p1_sim_plies : config->p2_sim_plies;
}

bool config_get_player_sim_margin_forecast(const Config *config,
                                           int player_index) {
  return player_index == 0 ? config->p1_sim_margin_forecast
                           : config->p2_sim_margin_forecast;
}

bool config_get_sim_margin_forecast(const Config *config) {
  return config->sim_margin_forecast;
}

bool config_get_player_sim_bag_cycle(const Config *config, int player_index) {
  return player_index == 0 ? config->p1_sim_bag_cycle
                           : config->p2_sim_bag_cycle;
}

bool config_get_sim_bag_cycle(const Config *config) {
  return config->sim_bag_cycle;
}

bool config_get_player_sim_finish(const Config *config, int player_index) {
  return player_index == 0 ? config->p1_sim_finish : config->p2_sim_finish;
}

bool config_get_sim_finish(const Config *config) { return config->sim_finish; }

bool config_get_player_sim_lamc(const Config *config, int player_index) {
  return player_index == 0 ? config->p1_sim_lamc : config->p2_sim_lamc;
}

bool config_get_sim_lamc(const Config *config) { return config->sim_lamc; }

bool config_get_player_sim_rlamc(const Config *config, int player_index) {
  return player_index == 0 ? config->p1_sim_rlamc.enabled
                           : config->p2_sim_rlamc.enabled;
}

const RlamcArgs *config_get_rlamc_args(const Config *config) {
  return &config->sim_rlamc;
}

bool config_get_sim_rlamc(const Config *config) {
  return config->sim_rlamc.enabled;
}

int config_get_autoplay_static_bag(const Config *config) {
  return config->autoplay_static_bag;
}

bool config_get_player_use_book(const Config *config, int player_index) {
  return player_index == 0 ? config->p1_use_book : config->p2_use_book;
}

const char *config_get_opening_book_name(const Config *config) {
  return config->opening_book ? opening_book_get_name(config->opening_book)
                              : NULL;
}

InferenceCarry *config_get_inference_carry_tables(const Config *config) {
  return config->inference_carry_tables;
}

bool config_get_inference_carry(const Config *config) {
  return config->inference_carry;
}

int config_get_player_num_plays(const Config *config, int player_index) {
  return player_index == 0 ? config->p1_num_plays : config->p2_num_plays;
}

uint64_t config_get_player_max_iterations(const Config *config,
                                          int player_index) {
  return player_index == 0 ? config->p1_max_iterations
                           : config->p2_max_iterations;
}

void execute_version(Config *config,
                     ErrorStack __attribute__((unused)) * error_stack) {
  thread_control_print(config->thread_control, MAGPIE_VERSION "\n");
}

char *str_api_version(Config __attribute__((unused)) * config,
                      ErrorStack __attribute__((unused)) * error_stack) {
  return string_duplicate(MAGPIE_VERSION "\n");
}

static void config_print_data_fetch_progress(void *context,
                                             const char *message) {
  thread_control_print_formatted((ThreadControl *)context, "%s\n", message);
}

// data fetch [<base url>] [-release <tag>]: downloads the data into the first
// data path. data fetch book [<name>] [-release <tag>]: downloads an opening
// book there, or every one. See src/impl/data_fetch.h.
void execute_data(Config *config, ErrorStack *error_stack) {
  const char *subcommand = config_get_parg_value(config, ARG_TOKEN_DATA, 0);
  if (!strings_iequal(subcommand, "fetch")) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG,
        get_formatted_string("unrecognized data command '%s' (try data fetch)",
                             subcommand));
    return;
  }
  const char *what = config_get_parg_value(config, ARG_TOKEN_DATA, 1);
  const char *book = config_get_parg_value(config, ARG_TOKEN_DATA, 2);
  const bool fetches_books = what && strings_iequal(what, "book");
  if (!fetches_books && book) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG,
        get_formatted_string("unrecognized data fetch argument '%s' (data "
                             "fetch [<base_url>] or data fetch book [<name>])",
                             book));
    return;
  }
  const char *release =
      config_get_parg_value(config, ARG_TOKEN_DATA_RELEASE, 0);
  char *data_dir = cpath_list_first(config->data_paths);
  if (fetches_books) {
    data_fetch_book(book, release, data_dir, config_print_data_fetch_progress,
                    config->thread_control, error_stack);
  } else {
    data_fetch(what, release, data_dir, config_print_data_fetch_progress,
               config->thread_control, error_stack);
  }
  free(data_dir);
}

char *str_api_data(Config *config, ErrorStack *error_stack) {
  execute_data(config, error_stack);
  return empty_string();
}

// The identity of every builder in this binary, as one JSON object.
//
// birdtest's server runs a pinned MAGPIE to build a reference wordmap or
// leave-generation KLV, and records the builder that produced each hash
// alongside it. It reads that identity from here rather than being told it in
// configuration, so the recorded builder is always the one that did the work.
// The server also requires rit_builder_version and wit_builder_version, for
// tables MAGPIE no longer builds. See src/def/builder_defs.h.
static char *builders_json(void) {
  return get_formatted_string("{\"magpie_version\":\"%s\","
                              "\"build_target\":\"%s\","
                              "\"wmp_builder_version\":%d,"
                              "\"rit_builder_version\":%d,"
                              "\"klv_builder_version\":%d,"
                              "\"wit_builder_version\":%d}\n",
                              MAGPIE_VERSION, MAGPIE_BUILD_TARGET,
                              WMP_BUILDER_VERSION, RIT_BUILDER_VERSION,
                              KLV_BUILDER_VERSION, WIT_BUILDER_VERSION);
}

void execute_builders(Config *config,
                      ErrorStack __attribute__((unused)) * error_stack) {
  char *json = builders_json();
  thread_control_print(config->thread_control, json);
  free(json);
}

char *str_api_builders(Config __attribute__((unused)) * config,
                       ErrorStack __attribute__((unused)) * error_stack) {
  return builders_json();
}

// Used for commands that only update the config state
void execute_noop(Config __attribute__((unused)) * config,
                  ErrorStack __attribute__((unused)) * error_stack) {}

char *str_api_noop(Config __attribute__((unused)) * config,
                   ErrorStack __attribute__((unused)) * error_stack) {
  return empty_string();
}

char *get_status_finished_str(const Config *config) {
  return get_formatted_string("%s %s\n", COMMAND_FINISHED_KEYWORD,
                              config_get_current_exec_name(config));
}

char *get_status_running_str(const Config *config) {
  return get_formatted_string("%s %s\n", COMMAND_RUNNING_KEYWORD,
                              config_get_current_exec_name(config));
}

char *status_generic(Config *config) {
  char *status_str = NULL;
  if (thread_control_get_status(config->thread_control) ==
      THREAD_CONTROL_STATUS_FINISHED) {
    status_str = get_status_finished_str(config);
  } else {
    status_str = get_status_running_str(config);
  }
  return status_str;
}

// Returns NUMBER_OF_ARG_TOKENS if there was an error or no token was found.
// A name typed as a command (prefer_command, with no dash) resolves to a
// command over an option, and one typed with an option's dash to an option
// over a command, should the two ever share an exact name.
arg_token_t get_token_from_string(Config *config, const char *arg_name,
                                  const bool prefer_command,
                                  ErrorStack *error_stack) {
  arg_token_t current_arg_token = NUMBER_OF_ARG_TOKENS;
  arg_token_t other_kind_exact_token = NUMBER_OF_ARG_TOKENS;
  bool parg_has_prefix[NUMBER_OF_ARG_TOKENS] = {false};
  bool is_ambiguous = false;
  for (int k = 0; k < NUMBER_OF_ARG_TOKENS; k++) {
    if (string_length(arg_name) == 1 && config->pargs[k]->is_hotkey &&
        arg_name[0] == config->pargs[k]->name[0]) {
      return k;
    }
    // Exact matches always win, even when the name is a prefix of another
    // (e.g. "pat" is a prefix of "pat1"/"pat2", but typing "pat" should
    // resolve to the pat token itself).
    if (strings_equal(arg_name, config->pargs[k]->name)) {
      if (config->pargs[k]->is_command == prefer_command) {
        return k;
      }
      if (other_kind_exact_token == NUMBER_OF_ARG_TOKENS) {
        other_kind_exact_token = k;
      }
    }
    if (has_prefix(arg_name, config->pargs[k]->name)) {
      parg_has_prefix[k] = true;
      if (current_arg_token != NUMBER_OF_ARG_TOKENS) {
        is_ambiguous = true;
      } else {
        current_arg_token = k;
      }
    }
  }

  if (other_kind_exact_token != NUMBER_OF_ARG_TOKENS) {
    return other_kind_exact_token;
  }

  if (current_arg_token == NUMBER_OF_ARG_TOKENS) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG,
                     get_formatted_string(
                         "unrecognized command or argument '%s'", arg_name));
    return current_arg_token;
  }

  if (!is_ambiguous) {
    return current_arg_token;
  }

  StringBuilder *sb = string_builder_create();
  string_builder_add_formatted_string(
      sb, "ambiguous command '%s' could be:", arg_name);
  for (int k = 0; k < NUMBER_OF_ARG_TOKENS; k++) {
    // The dash tells apart a command and an option of one name.
    if (parg_has_prefix[k]) {
      string_builder_add_formatted_string(
          sb, " %s%s,", config->pargs[k]->is_command ? "" : "-",
          config->pargs[k]->name);
    }
  }
  // Remove the trailing comma
  string_builder_truncate(sb, string_builder_length(sb) - 1);
  error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_AMBIGUOUS_COMMAND,
                   string_builder_dump_and_destroy(sb, NULL));
  return NUMBER_OF_ARG_TOKENS;
}

// What each of PlayChooser's own settings does. The first sentence is all a
// list shows.
static const char
    *const play_chooser_setting_texts[NUMBER_OF_PLAY_CHOOSER_SETTINGS] = {
        [PLAY_CHOOSER_SETTING_PC_RLAMC] =
            "Sets whether PlayChooser's sims use RLAMC. True also turns LAMC "
            "on unless pclamc is false. Auto leaves RLAMC off.",
        [PLAY_CHOOSER_SETTING_PC_LAMC] =
            "Sets whether PlayChooser's sims use LAMC to pick their plays. "
            "Auto uses it with RLAMC, and with 5 to 8 tiles in the bag when "
            "the sim has at least 2 seconds times threads.",
        [PLAY_CHOOSER_SETTING_PC_LAMC_SHARE] =
            "Sets the share of a PlayChooser sim's time LAMC may take. Auto "
            "is 0.3.",
        [PLAY_CHOOSER_SETTING_PC_INFER] =
            "Sets whether PlayChooser infers the opponent's rack before a "
            "sim. Auto infers from every play but a pass, except on moves of "
            "0.5 to 2 seconds times threads.",
        [PLAY_CHOOSER_SETTING_PC_STEER] =
            "Sets whether PlayChooser steers its inferences with short sims. "
            "Auto does with 20 or fewer tiles in the bag before the "
            "opponent's play, and true with any number.",
        [PLAY_CHOOSER_SETTING_PC_BELIEF] =
            "Sets whether 'choose' guesses the opponent's rack with the belief "
            "network. It needs the lexicon's network, and goes before "
            "-pcinfer's inference. Auto is on.",
        [PLAY_CHOOSER_SETTING_PC_CENSUS] =
            "Sets whether the census steers PlayChooser's rollouts. Auto uses "
            "it for a sim if it fits in memory and saves more time than it "
            "takes.",
        [PLAY_CHOOSER_SETTING_PC_BOOK] =
            "Sets whether PlayChooser opens the game with the opening book's "
            "play. It needs a book made for the game (see obook). Auto is "
            "on.",
        [PLAY_CHOOSER_SETTING_PC_PLAYS] =
            "Sets the most plays a PlayChooser sim compares. Auto goes by the "
            "time the sim has.",
        [PLAY_CHOOSER_SETTING_PC_PLIES] =
            "Sets how many plies a PlayChooser sim looks ahead. Auto goes by "
            "the time the sim has.",
        [PLAY_CHOOSER_SETTING_PC_MIN_ROLLOUTS] =
            "Sets the fewest rollouts a PlayChooser sim gives each play. Auto "
            "is 30.",
        [PLAY_CHOOSER_SETTING_PC_SAVE] =
            "Sets whether PlayChooser saves clock time for the moves that "
            "gain most from it. False splits the clock evenly. Auto is off.",
        [PLAY_CHOOSER_SETTING_PC_STOP] =
            "Sets whether PlayChooser's sims stop early on a clock. They stop "
            "once no other play can be better by enough to matter (see "
            "pcstopmargin). Auto is on with 13 or more tiles in the bag.",
        [PLAY_CHOOSER_SETTING_PC_STOP_MARGIN] =
            "Sets how much better another play may still be when a sim stops. "
            "It is in percentage points, and at 0 a play unlike the best must "
            "be shown to be worse. Auto is 0.25. It counts only where "
            "PlayChooser's sims may stop early or run on.",
        [PLAY_CHOOSER_SETTING_PC_OVERRUN] =
            "Sets whether PlayChooser may take longer over a hard move. It "
            "then takes time set aside for later moves. This is only on a "
            "clock. Auto is off.",
        [PLAY_CHOOSER_SETTING_PC_PEG] =
            "Sets whether PlayChooser solves pre-endgames. False sims them "
            "instead.",
        [PLAY_CHOOSER_SETTING_PC_PEG_NESTED] =
            "Sets whether PlayChooser's pre-endgame solver nests. It then "
            "looks ahead again after plays that leave tiles in the bag. Auto "
            "is on from 2 seconds on one thread, or as much on more, with 1 or "
            "2 tiles in the bag, and from 120 with 3 or 4.",
        [PLAY_CHOOSER_SETTING_PC_PEG_FIRST_WIN] =
            "Sets whether PlayChooser's early pre-endgame stages are "
            "first-win. They then find out who wins, and not by how much. "
            "Auto is on where it is for pcpegnested.",
        [PLAY_CHOOSER_SETTING_PC_PEG_PESS] =
            "Sets whether PlayChooser's pre-endgame solver is pessimistic. It "
            "then assumes the reply that hurts most, rather than the "
            "opponent's best. Auto is off.",
        [PLAY_CHOOSER_SETTING_PC_PEG_ALL] =
            "Sets whether PlayChooser's pre-endgames consider every play. "
            "False leaves out those that leave more than one tile in the "
            "bag, if there are others. Auto is on.",
        [PLAY_CHOOSER_SETTING_PC_WIN_FIRST] =
            "Sets whether PlayChooser first finds out if an endgame is won. "
            "It then looks for the most spread. This needs pceplies to be "
            "auto. "
            "Auto is off.",
        [PLAY_CHOOSER_SETTING_PC_ENDGAME_PLIES] =
            "Sets how deep PlayChooser solves endgames, in plies. Auto goes "
            "as deep as the time allows.",
        [PLAY_CHOOSER_SETTING_PC_BAG_CYCLE] =
            "Sets whether PlayChooser's sims cycle the bag (see sbagcycle). "
            "Auto is on.",
        [PLAY_CHOOSER_SETTING_PC_FINISH] =
            "Sets whether PlayChooser's rollouts finish exactly (see "
            "sfinish). Auto is on.",
};

// The help for PlayChooser's own settings (see help_entry_fill).
static void add_play_chooser_setting_help_arg(arg_token_t arg_token,
                                              const char **usages,
                                              const char **examples,
                                              const char **text) {
  const int setting =
      ((int)arg_token - ARG_TOKEN_PC_RLAMC) / PLAY_CHOOSER_FORMS_PER_SETTING;
#define PLAY_CHOOSER_SETTING_USAGE(token, name, kind, least, most)             \
  PLAY_CHOOSER_USAGE_##kind,
#define PLAY_CHOOSER_USAGE_SWITCH "<true_false_or_auto>"
#define PLAY_CHOOSER_USAGE_INT "<number_or_auto>"
#define PLAY_CHOOSER_USAGE_DOUBLE "<number_or_auto>"
  static const char *const setting_usages[NUMBER_OF_PLAY_CHOOSER_SETTINGS] = {
      PLAY_CHOOSER_SETTINGS(PLAY_CHOOSER_SETTING_USAGE)};
#undef PLAY_CHOOSER_SETTING_USAGE
  usages[0] = setting_usages[setting];
  examples[0] = "auto";
  *text = play_chooser_setting_texts[setting];
}

// The help for the table options, analyze's PEG and endgame options and the
// settings file's version (see help_entry_fill).
static void add_analyze_and_settings_help_arg(arg_token_t arg_token,
                                              const char **usages,
                                              const char **examples,
                                              const char **text) {
  switch (arg_token) {
  case ARG_TOKEN_USE_WMP:
    usages[0] = "<auto_true_or_false>";
    examples[0] = "auto";
    examples[1] = "false";
    *text = "Specifies whether to use word maps as opposed to KWGs when "
            "generating moves. They are 3-4 times faster but use more memory. "
            "auto (the default for the command line program and the "
            "library's magpie_create()) uses one when this machine has the "
            "disk and memory for it, building a missing one on first use for "
            "data from 'data fetch', and otherwise plays without; true "
            "requires one; false never uses one. Off for the browser build "
            "and browser games.";
    break;
  case ARG_TOKEN_ANALYZE_ENDGAME_SPREAD:
    usages[0] = "<true_or_false>";
    examples[0] = "true";
    *text = "Specifies whether analyze solves its endgame turns with a full "
            "window. That reports their exact spreads and spread lost. False "
            "by default: they are solved first-win, which proves each play's "
            "result -- win, draw or loss -- and grades a turn on the result "
            "alone, much faster.";
    break;
  case ARG_TOKEN_ANALYZE_RLAMC_MAX_BAG:
    usages[0] = "<bag_size>";
    examples[0] = "14";
    examples[1] = "0";
    *text = "The largest bag at which analyze simulates a turn with RLAMC "
            "(see rlamc), with the -rlamc* settings. Turns with more tiles in "
            "the bag are simulated without it, and 0 never uses it; with "
            "-rlamc on, every simulated turn uses it. Defaults to 14.";
    break;
  case ARG_TOKEN_ANALYZE_PEG_MAX_BAG:
    usages[0] = "<bag_size>";
    examples[0] = "2";
    examples[1] = "0";
    *text = "The largest bag, from 0 to 4 tiles, that analyze solves with the "
            "pre-endgame solver. Larger bags are simulated. 0 simulates "
            "every pre-endgame turn. Defaults to 1: a complete pre-endgame "
            "solve at 1 in the bag usually takes seconds to minutes, but at 2 "
            "or more it often takes well over 5 minutes, and a time limit "
            "(-pegtlim) gives the quicker staged cascade instead.";
    break;
  case ARG_TOKEN_SETTINGS_VERSION:
    usages[0] = "<version>";
    examples[0] = "2";
    *text = "Records the format of a saved settings file; -savesettings "
            "writes it. A file saved by an older version recorded every "
            "setting, including defaults that have since changed, so those "
            "settings are dropped when it is loaded and the new defaults "
            "apply, as are the settings a settings file no longer keeps.";
    break;
  default:
    break;
  }
}

// The help for the PAT options (see help_entry_fill).
static void add_pat_help_arg(arg_token_t arg_token, const char **usages,
                             const char **examples, const char **text) {
  switch (arg_token) {
  case ARG_TOKEN_PAT_GEN:
    usages[0] = "<gen1_games>,<gen2_games>,... [<output_name>]";
    examples[0] = "50000,50000,50000";
    examples[1] = "20000,20000 english_pat";
    *text = "Trains PAT weights (see the 'pat' option) by self-play. Each "
            "generation plays the given number of games, recording the "
            "post-move premium-square access features of every move and the "
            "opponent's "
            "reply score, then refits the weights by ridge regression and "
            "continues with them live. Requires both players to share a "
            "lexicon; if no 'pat' weights are loaded, training bootstraps from "
            "zero weights (which play identically to no weights). Each "
            "generation writes <output_name>_gen_<N>.pat and a _report.txt "
            "with the fit; the final weights are also written under "
            "<output_name>, which defaults to the loaded weights name.";
    break;
  case ARG_TOKEN_PAT:
    usages[0] = "<weights_auto_or_none>";
    examples[0] = "english_pat";
    examples[1] = "none";
    *text = "Specifies the PAT weights for both players, unless "
            "overridden by the 'pat1' or 'pat2' options. auto (the default) "
            "gives a player the weights named after its lexicon, when the "
            "data has them and the board is the standard size, and none "
            "otherwise. none plays without weights. A name or none stays as "
            "given when the lexicon changes, and the settings file keeps "
            "it, until auto returns the choice to the lexicon; 'default' is "
            "accepted for auto.";
    break;
  case ARG_TOKEN_P1_PAT:
  case ARG_TOKEN_P2_PAT:
    usages[0] = "<weights_auto_or_none>";
    examples[0] = "english_pat";
    examples[1] = "none";
    *text = "Specifies the PAT weights for the given player. This "
            "can be used with the autoplay command to compare playing with "
            "and without defense weights. See 'pat' for auto and none.";
    break;
  case ARG_TOKEN_PAT_CLASSES:
  case ARG_TOKEN_P1_PAT_CLASSES:
  case ARG_TOKEN_P2_PAT_CLASSES:
    usages[0] = "<class>[,<class>...]";
    examples[0] = "tws,windows";
    examples[1] = "all";
    *text =
        "Specifies which classes of the loaded PAT weights apply to the "
        "player's own move generation. That is static play and the candidates "
        "a simulation starts from, and the classes are a comma-separated list "
        "from tws, dws, tls, dls, qws, qls and windows, or 'all' (the "
        "default). A class left out costs nothing to evaluate, as if "
        "the weights scored it zero. 'patclasses' sets both players; "
        "'patclasses1' and 'patclasses2' set one.";
    break;
  case ARG_TOKEN_PAT_CANDIDATES:
  case ARG_TOKEN_P1_PAT_CANDIDATES:
  case ARG_TOKEN_P2_PAT_CANDIDATES:
    usages[0] = "<true_or_false>";
    examples[0] = "true";
    examples[1] = "false";
    *text = "Specifies whether the loaded PAT weights apply to the player's "
            "own move generation. That is static play and the candidates a "
            "simulation starts from. Defaults to true. 'patcand' sets both "
            "players; 'patcand1' and 'patcand2' set one.";
    break;
  case ARG_TOKEN_PAT_ROLLOUT:
  case ARG_TOKEN_P1_PAT_ROLLOUT:
  case ARG_TOKEN_P2_PAT_ROLLOUT:
    usages[0] = "<true_or_false>";
    examples[0] = "true";
    examples[1] = "false";
    *text = "Specifies whether PAT applies in the rollouts of the player's "
            "simulations. It applies to both sides' plies, each with its own "
            "weights. Defaults to true. 'patrollout' sets both players; "
            "'patrollout1' and 'patrollout2' set one.";
    break;
  case ARG_TOKEN_PAT_ROLLOUT_CLASSES:
  case ARG_TOKEN_P1_PAT_ROLLOUT_CLASSES:
  case ARG_TOKEN_P2_PAT_ROLLOUT_CLASSES:
    usages[0] = "<class>[,<class>...]";
    examples[0] = "tws,windows";
    examples[1] = "all";
    *text = "Specifies which PAT classes apply in the rollouts of the player's "
            "simulations. Defaults to 'all', independently of 'patclasses'. "
            "For faster rollouts, use 'tws,windows' on a standard board "
            "or 'qws,tws,windows' on a 21x21 board. "
            "'patrolloutclasses' sets both players; 'patrolloutclasses1' "
            "and 'patrolloutclasses2' set one.";
    break;
  case ARG_TOKEN_PAT_ROLLOUT_FAST:
  case ARG_TOKEN_P1_PAT_ROLLOUT_FAST:
  case ARG_TOKEN_P2_PAT_ROLLOUT_FAST:
    usages[0] = "<true_or_false>";
    examples[0] = "true";
    examples[1] = "false";
    *text = "Specifies whether the PAT in the player's rollouts is "
            "board-only, which is faster. Board-only PAT leaves out the "
            "mover's rack, which static evaluation takes from the unseen "
            "tiles, and the utility correction. A position's PAT then "
            "depends on the board alone, so rollouts that reach the same "
            "board share the work, and the census can steer them (see "
            "'scensus'). Rollouts are 1.2 to 1.5 times as fast as with "
            "false, which uses the term static evaluation uses and no "
            "census. Defaults to true. 'patrolloutfast' sets both players; "
            "'patrolloutfast1' and 'patrolloutfast2' set one.";
    break;
  case ARG_TOKEN_PAT_LABEL_PLIES:
    usages[0] = "<plies>";
    *text = "Specifies how many plies of net result a PAT training label "
            "spans. 1 is the opponent's reply score alone, and higher "
            "values subtract what the observing player scores back and add "
            "what the opponent scores after that.";
    break;
  default:
    break;
  }
}

// The help for the LAMC, recursive search, rollout finish and autoplay static
// bag options (see help_entry_fill, which is at the function size limit).
static void add_lamc_rlamc_help_arg(arg_token_t arg_token, const char **usages,
                                    const char **examples, const char **text) {
  switch (arg_token) {
  case ARG_TOKEN_LAMC:
    usages[0] = "<true_or_false>";
    examples[0] = "true";
    examples[1] = "false";
    *text = "Specifies whether Locally Adaptive Monte Carlo (LAMC) picks "
            "the plays a simulation simulates. It embeds every play, up to "
            "lamcuniverse of them, and the pass, in a space of "
            "features, samples a pool of the best plays by static equity "
            "and plays spread over that space with a few rollouts each, "
            "and fits a Gaussian process from features to utility (win% "
            "blended with spread). "
            "Each round keeps the best plays by its prediction and replaces "
            "the others with plays it favors; with lamcrefine, the search "
            "then spends the rest of its share on the plays nearest the "
            "cut. The top lamcfinalstatic plays by static equity and the "
            "plays it predicts best are then simulated as usual with the "
            "rest of the iterations and time. Off by default.";
    break;
  case ARG_TOKEN_LAMC_POOL:
    usages[0] = "<number_of_plays>";
    examples[0] = "16";
    *text = "Specifies how many plays LAMC samples in each round.";
    break;
  case ARG_TOKEN_LAMC_KEEP:
    usages[0] = "<number_of_plays>";
    examples[0] = "4";
    *text = "Specifies how many plays LAMC keeps from one round to the "
            "next. They are the best by its prediction.";
    break;
  case ARG_TOKEN_LAMC_SEED_PLAYS:
    usages[0] = "<number_of_plays>";
    examples[0] = "4";
    *text = "Specifies how many of LAMC's first pool are the best plays by "
            "static equity. The rest are spread over the feature space. 12 "
            "by default.";
    break;
  case ARG_TOKEN_LAMC_SHALLOW:
    usages[0] = "<number_of_samples>";
    examples[0] = "4";
    *text = "Specifies how many samples LAMC gives each play in the pool in "
            "each round.";
    break;
  case ARG_TOKEN_LAMC_ROUNDS:
    usages[0] = "<number_of_rounds>";
    examples[0] = "12";
    *text = "Specifies the most rounds LAMC runs before it refines. With "
            "lamcrefine, the search then refines until its lamcexplore "
            "share is spent. 12 by default, 24 with rlamc on.";
    break;
  case ARG_TOKEN_LAMC_STABLE:
    usages[0] = "<number_of_rounds>";
    examples[0] = "3";
    *text = "Specifies after how many rounds with the same kept plays LAMC "
            "stops its rounds. With lamcrefine, the search then refines "
            "until its lamcexplore share is spent.";
    break;
  case ARG_TOKEN_LAMC_EXPLORE:
    usages[0] = "<share>";
    examples[0] = "0.3";
    *text = "Specifies the share of a simulation's iterations and time LAMC "
            "may search with.";
    break;
  case ARG_TOKEN_LAMC_UNIVERSE:
    usages[0] = "<number_of_plays>";
    examples[0] = "400";
    *text = "Specifies the most plays LAMC considers, best by static "
            "equity. 100000 (every play) by default.";
    break;
  case ARG_TOKEN_LAMC_EVALUATED:
    usages[0] = "<number_of_plays>";
    examples[0] = "128";
    *text = "Specifies the most plays LAMC samples in one search. 128 by "
            "default, 256 with rlamc on.";
    break;
  case ARG_TOKEN_LAMC_FINALISTS:
    usages[0] = "<number_of_plays>";
    examples[0] = "15";
    *text = "Specifies how many plays LAMC hands to the simulation. 0, the "
            "default, hands it as many as numplays; with rlamc on, at most "
            "20.";
    break;
  case ARG_TOKEN_LAMC_FEATURES:
    usages[0] = "<feature_list>";
    examples[0] = "score,leave,tiles";
    *text = "Specifies the comma-separated features of the space LAMC "
            "searches. The features are score, leave, equity, tiles, type, "
            "bagafter, leaveshape, leavedups, location, direction, premium "
            "and perimeter.";
    break;
  case ARG_TOKEN_LAMC_LENGTH:
    usages[0] = "<length>";
    examples[0] = "1.5";
    *text = "Specifies the length scale of LAMC's Gaussian process. It is "
            "in standard deviations of each feature, and each fit chooses "
            "among multiples of it.";
    break;
  case ARG_TOKEN_LAMC_BETA:
    usages[0] = "<weight>";
    examples[0] = "1";
    *text = "Specifies the weight of the standard deviation in LAMC's upper "
            "confidence bound for new plays.";
    break;
  case ARG_TOKEN_LAMC_MAX_BAG:
    usages[0] = "<number_of_tiles>";
    examples[0] = "20";
    *text = "Specifies the most tiles in the bag at which LAMC searches. "
            "With more, the simulation takes the top plays by static equity "
            "as usual. 1000 (always search) by default.";
    break;
  case ARG_TOKEN_LAMC_STATIC_FINALISTS:
    usages[0] = "<number_of_plays>";
    examples[0] = "8";
    *text = "Specifies how many top plays by static equity LAMC always "
            "hands the simulation. The rest of its plays are its best "
            "predicted. 10 by default.";
    break;
  case ARG_TOKEN_LAMC_REFINE:
    usages[0] = "<true_or_false>";
    examples[0] = "true";
    *text = "Specifies whether LAMC spends the rest of its share of the "
            "iterations. Once its rounds end, it samples the plays nearest "
            "the cut for the plays it hands the simulation. On by default.";
    break;
  case ARG_TOKEN_LAMC_TWINS:
    usages[0] = "<true_or_false>";
    examples[0] = "true";
    *text = "Specifies whether LAMC rounds skip twins, plays at the same "
            "point of the feature space. A round then adds at most one play "
            "per point, the best by static equity, and none at the point of "
            "a play it sampled. On by default.";
    break;
  case ARG_TOKEN_P1_LAMC:
  case ARG_TOKEN_P2_LAMC:
    usages[0] = "<true_or_false>";
    *text = "Specifies whether LAMC (see lamc) picks player 1 or 2's plays "
            "to simulate in autoplay.";
    break;
  case ARG_TOKEN_RLAMC:
    usages[0] = "<true_or_false>";
    examples[0] = "true";
    examples[1] = "false";
    *text =
        "Specifies whether RLAMC (recursive LAMC) picks plays in a "
        "simulation's rollouts. Without it every rollout play is the top play "
        "by static equity. With it, the plays of rollout plies 0 to "
        "rlamcplies (0 is the reply to the candidate) are chosen by a small "
        "LAMC search of their own, in which the other player's rack is drawn "
        "again from the tiles the player on turn cannot see; once the bag "
        "holds 1 tile or none, every play and the finish are chosen that way "
        "(except a reply rlamcpeg chooses); rlamcdepth sets deeper levels. "
        "With RLAMC on, a simulation whose "
        "tlim is not set takes 180, one "
        "whose lamcevaluated and lamcrounds are not set takes 256 and 24, "
        "and one whose lamcfinal is not set is handed at most 20 plays. "
        "Off by default.";
    break;
  case ARG_TOKEN_P1_RLAMC:
  case ARG_TOKEN_P2_RLAMC:
    usages[0] = "<true_or_false>";
    *text = "Specifies whether RLAMC (see rlamc) picks plays in player 1 or "
            "2's simulation rollouts in autoplay.";
    break;
  case ARG_TOKEN_RLAMC_DEPTH:
    usages[0] = "<levels>";
    examples[0] = "2";
    *text = "Specifies RLAMC's levels of recursive search, 1 (the default) to "
            "4. A level's recursive rollouts choose plays by a search of the "
            "next level, at the plies the next level's rlamcplies gives. Each "
            "rlamc setting but rlamcpeg, which "
            "acts at the first level only, takes a value per level, "
            "comma-separated; a level without one takes the level before "
            "it's. For example, -rlamcdepth 2 "
            "-rlamcsearch lamc,topk -rlamcplies 1,0 -rlamck 6,2 searches "
            "plies 0 and 1 of the sim's rollouts, and in each search's "
            "rollouts the reply by the top 2 plays by static equity.";
    break;
  case ARG_TOKEN_RLAMC_PLIES:
    usages[0] = "<ply>";
    examples[0] = "1";
    *text = "Specifies the last rollout ply RLAMC searches. Ply 0 is the "
            "reply to the candidate: 0 searches the reply alone, 1 (the "
            "default) the reply and the next play.";
    break;
  case ARG_TOKEN_RLAMC_PEG:
    usages[0] = "<true_or_false>";
    *text = "Specifies whether RLAMC picks the reply to the candidate by a "
            "pre-endgame rule. With 1 or 2 tiles in the bag, the reply is the "
            "play with the best mean win% over every way the unseen tiles "
            "could lie, each played out to the end; with 2, only the best 48 "
            "plays on a sample of those ways are valued over all of them. "
            "It acts only in "
            "simulations that start with 7 or more tiles in the bag. On by "
            "default.";
    break;
  case ARG_TOKEN_RLAMC_CACHE:
    usages[0] = "<true_or_false>";
    *text = "Specifies whether RLAMC caches its decisions. A decision met "
            "again in another rollout is then the same and free. On by "
            "default.";
    break;
  case ARG_TOKEN_RLAMC_SAMPLES:
    usages[0] = "<rollouts>";
    *text = "Specifies RLAMC's recursive rollouts per play a round (4 by "
            "default; for development). With the bag empty the LAMC search "
            "takes 1.";
    break;
  case ARG_TOKEN_RLAMC_HORIZON:
    usages[0] = "<plies>";
    *text = "Specifies the static plies an RLAMC recursive rollout plays "
            "after its play. 5 by default; for development.";
    break;
  case ARG_TOKEN_RLAMC_FINISH:
    usages[0] = "<true_or_false>";
    *text = "Specifies whether RLAMC's recursive rollouts play out the game "
            "from an empty bag. With sfinish; on by default; for "
            "development.";
    break;
  case ARG_TOKEN_RLAMC_POOL:
    usages[0] = "<number_of_plays>";
    *text = "Specifies the plays in each round of RLAMC's LAMC search (8 by "
            "default; for development). With the bag empty it takes 16.";
    break;
  case ARG_TOKEN_RLAMC_ROUNDS:
    usages[0] = "<rounds>";
    *text = "Specifies the rounds of RLAMC's LAMC search (3 by default; for "
            "development).";
    break;
  case ARG_TOKEN_RLAMC_BINGO:
    usages[0] = "<number_of_plays>";
    *text = "Specifies how many RLAMC search seeds most cut the opponent's "
            "bingo chance (2 by default).";
    break;
  case ARG_TOKEN_RLAMC_BINGO_BAG:
    usages[0] = "<tiles_in_bag>";
    *text = "Specifies the most tiles in the bag at which RLAMC uses bingo "
            "seeds (1 by default).";
    break;
  case ARG_TOKEN_RLAMC_SPLITS:
    usages[0] = "<true_or_false>";
    *text = "Specifies whether RLAMC searches at bag 1 play every split of the "
            "unseen tiles once.";
    break;
  case ARG_TOKEN_RLAMC_SEARCH:
    usages[0] = "<lamc_or_topk>";
    examples[0] = "lamc";
    examples[1] = "topk";
    *text = "Specifies RLAMC's search, lamc (the default) or topk. lamc is a "
            "LAMC search over every play; topk the top rlamck plays by static "
            "equity within rlamcmargin points of the best. For development.";
    break;
  case ARG_TOKEN_RLAMC_K:
    usages[0] = "<number_of_plays>";
    *text = "Specifies the most plays RLAMC's top-k search considers (6 by "
            "default; for development).";
    break;
  case ARG_TOKEN_RLAMC_MARGIN:
    usages[0] = "<points>";
    *text = "Specifies how far below the best by static equity RLAMC's top-k "
            "plays may be. 30 by default; for development.";
    break;
  case ARG_TOKEN_P1_SIM_FINISH:
  case ARG_TOKEN_P2_SIM_FINISH:
    usages[0] = "<true_or_false>";
    *text = "Specifies whether player 1 or 2's simulations finish their "
            "rollouts in autoplay (see sfinish).";
    break;
  case ARG_TOKEN_SIM_FINISH:
    usages[0] = "<true_or_false>";
    examples[0] = "true";
    examples[1] = "false";
    *text = "Specifies whether simulation rollouts play out the game from an "
            "empty bag. A rollout whose bag is empty at its last ply then "
            "plays on to the end of the game by static equity (with RLAMC "
            "on, by its search), and counts "
            "the game's result instead of the win percentage table's "
            "estimate; a rollout whose game has ended is scored without "
            "leftover leaves. On by default.";
    break;
  case ARG_TOKEN_AUTOPLAY_STATIC_BAG:
    usages[0] = "<tiles>";
    examples[0] = "20";
    *text = "Specifies the bag size above which autoplay plays only static "
            "equity. While the bag holds more than this many tiles, both "
            "players play their top static equity play, so that each game "
            "of a pair reaches the same late position before the players' "
            "own choices begin. 0 (the default) for never.";
    break;
  default:
    break;
  }
}

// The help for the inference options (see help_entry_fill).
static void add_inference_help_arg(arg_token_t arg_token, const char **usages,
                                   const char **examples, const char **text) {
  switch (arg_token) {
  case ARG_TOKEN_INFERENCE_TEMP:
  case ARG_TOKEN_P1_INFERENCE_TEMP:
  case ARG_TOKEN_P2_INFERENCE_TEMP:
    usages[0] = "<temperature>";
    examples[0] = "2.0";
    *text = "Sets the softmax inference temperature in points (default 0, "
            "a hard margin). Zero keeps every rack within the inference "
            "margin, weighted by draw count.";
    break;
  case ARG_TOKEN_INFERENCE_TEMPERATURES:
    usages[0] = "<temperatures_auto_or_none>";
    examples[0] = "CSW24_inftemp";
    examples[1] = "none";
    *text = "Specifies the inference temperatures by bag for both players. "
            "The 'inftemps1' and 'inftemps2' options override it. The table, "
            "read from <data path>/strategy/<temperatures>.csv and written by "
            "inftempfit, gives a softmax temperature for each number of tiles "
            "in the bag before the observed play, and optionally one for "
            "exchanges. A player with a table infers with its temperature "
            "and no margin cutoff, instead of 'inftemp' and 'imargin'. "
            "auto (the default for the command line program and the "
            "library's magpie_create()) gives a player its leaves' own "
            "table, <leaves>_inftemp, where the data has one, and none "
            "otherwise. none infers with 'inftemp' alone. A name or none "
            "stays as given when the leaves change, and the settings file "
            "keeps it, until auto returns the choice to the leaves; "
            "'default' is accepted for auto.";
    break;
  case ARG_TOKEN_P1_INFERENCE_TEMPERATURES:
  case ARG_TOKEN_P2_INFERENCE_TEMPERATURES:
    usages[0] = "<temperatures_auto_or_none>";
    examples[0] = "CSW24_inftemp";
    examples[1] = "none";
    *text = "Specifies one player's inference temperatures by bag. The "
            "player uses them when it infers its opponent's rack. See "
            "'inftemps' for auto and none.";
    break;
  case ARG_TOKEN_INFERENCE_MARGIN:
    usages[0] = "<inference_equity_margin>";
    examples[0] = "1";
    examples[1] = "2.4";
    examples[2] = "10.0";
    *text = "Specifies the maximum equity loss for an opponent's play when "
            "running an inference.";
    break;
  case ARG_TOKEN_INFERENCE_CARRY:
    usages[0] = "<true_or_false>";
    examples[0] = "false";
    *text = "Specifies whether an inference carries over what the opponent's "
            "earlier plays said. Each play says something about the tiles "
            "kept from it, which are most of the next rack. The racks of the "
            "play inferred are then weighed by how likely the play before "
            "made the tiles kept from it, back to the opponent's last play "
            "of a whole rack, as well as by the play itself. Only softmax "
            "inferences carry over ('inftemps' or 'inftemp'). An inference "
            "from a game history infers the earlier plays it has not yet "
            "inferred; one given the play directly carries nothing over. On "
            "by default.";
    break;
  case ARG_TOKEN_INFERENCE_CUBE:
  case ARG_TOKEN_P1_INFERENCE_CUBE:
  case ARG_TOKEN_P2_INFERENCE_CUBE:
    usages[0] = "<trust>";
    examples[0] = "0.5";
    examples[1] = "0";
    *text = "Sets how far an inference trusts what the opponent did with the "
            "doubling cube. It weighs the racks of a play by how likely each "
            "makes it that the opponent doubled before the play, or could "
            "have and did not, and that they accepted a double the turn "
            "before. That goes by how MAGPIE itself plays the cube: 1 is for "
            "an opponent who plays it the same way, 0 (the default) ignores "
            "the cube, and 0.5 is safer against anyone else. Only softmax "
            "inferences ('inftemps' or 'inftemp') of games with a cube "
            "('cube') use it, and the belief networks ('ibelief') do not.";
    break;
  case ARG_TOKEN_INFERENCE_BELIEF:
    usages[0] = "<auto_true_or_false>";
    examples[0] = "auto";
    examples[1] = "false";
    *text = "Specifies whether ZeroBerry's belief networks infer what an "
            "opponent kept. With it on, a sim, autoplay's sims, the play "
            "chooser and 'infer' infer the tiles kept after a tile placement "
            "or an exchange with "
            "the belief networks of the lexicon, ported from ZeroBerry, "
            "instead of from the equities of the racks the opponent could "
            "have held. Needs the lexicon's network files "
            "(<lexicon>.belief and <lexicon>.beliefobs, beside its word "
            "graph), a classic English game on the standard board, and the "
            "game's moves from its start, with tiles left in the bag after "
            "the move; a sim of any other position infers as it does with "
            "this off. auto (the default for the command line program and the "
            "library) uses the networks wherever they fit and says nothing "
            "where they do not; true says why.";
    break;
  case ARG_TOKEN_INFERENCE_STEER:
    usages[0] = "<true_or_false>";
    examples[0] = "true";
    *text = "Specifies whether a short simulation steers an inference. A "
            "softmax inference weighs each rack the opponent might have held "
            "by how much static equity their play gives up against it. With "
            "this on, a sample of those racks ('isteerracks') is simulated "
            "instead: each rack's best static plays and the play made are "
            "rolled out two plies ('isteerrollouts' times each), and a "
            "regression of the play's simulated loss on its static loss and "
            "on the tiles kept then gives every rack its loss. Only softmax "
            "inferences of a tile placement that keeps some tiles are "
            "steered, and only when the play itself is known (an inference "
            "from a game history, or in autoplay) and the bag before it "
            "held no more than 'isteerbag' tiles. It adds a fixed time to "
            "each such inference: with the default sample, about a second "
            "on 18 threads and over ten seconds on one. On by default.";
    break;
  case ARG_TOKEN_INFERENCE_STEER_RACKS:
    usages[0] = "<number_of_racks>";
    examples[0] = "500";
    *text = "Specifies how many racks a steered inference samples. See "
            "'isteer'. More racks fit the tiles kept more closely and take "
            "proportionally longer.";
    break;
  case ARG_TOKEN_INFERENCE_STEER_ROLLOUTS:
    usages[0] = "<number_of_rollouts>";
    examples[0] = "60";
    *text = "Specifies how many times a steered inference rolls out each "
            "play. See 'isteer'. More rollouts measure each sampled rack's "
            "loss more precisely and take proportionally longer.";
    break;
  case ARG_TOKEN_INFERENCE_STEER_BAG:
    usages[0] = "<number_of_tiles>";
    examples[0] = "20";
    examples[1] = "100";
    *text = "Specifies the most tiles the bag can hold before a play for "
            "its inference to be steered. See 'isteer'. Steering measurably "
            "sharpens the inference only late in the game, so by default "
            "only plays made with 20 tiles or fewer in the bag are steered. "
            "A limit no bag reaches steers every play.";
    break;
  case ARG_TOKEN_P1_INFERENCE_MARGIN:
  case ARG_TOKEN_P2_INFERENCE_MARGIN:
    usages[0] = "<inference_equity_margin>";
    *text = "Specifies the inference margin for player 1 or 2 during "
            "autoplay. That is the maximum equity loss for an opponent's play "
            "when running an inference.";
    break;
  default:
    break;
  }
}

// The help of the cube players' options and command (see help_entry_fill, which
// is at the function size limit).
static void add_cube_player_help_arg(arg_token_t arg_token, const char **usages,
                                     const char **examples, const char **text) {
  if (arg_token == ARG_TOKEN_CHOOSE_CUBE) {
    usages[0] = "";
    usages[1] = "<rack>";
    examples[0] = "";
    examples[1] = "AEINRS?";
    *text = "Decides whether a computer player doubles, or accepts a double. "
            "It decides for the other player if a double waits for an answer, "
            "and otherwise for the player on turn. It changes nothing, and "
            "prints double, play, accept or decline. Three numbers from 0 to 1 "
            "follow: how often it doubles or accepts in such a position, the "
            "doubler's chance of winning by the score and the tiles left, and "
            "that chance to a player who also sees the deciding player's rack. "
            "The rack is the deciding player's, for when it isn't set. The "
            "cubeplayer options say how each player plays the cube.";
    return;
  }
  if (arg_token == ARG_TOKEN_CUBE_STYLES) {
    usages[0] = "<player>,<player>,...";
    examples[0] = CUBE_STYLE_MIXED_STRING "," CUBE_STYLE_NEVER_DOUBLES_STRING;
    examples[1] = CUBE_STYLE_MIXED_STRING ",70/78,85/62";
    *text = "Specifies the doubling cube players that autoplay's cubestyles "
            "recorder compares. There may be up to 8, each as for the "
            "cubeplayer option.";
    return;
  }
  usages[0] = "<mixed_never_or_percentages>";
  examples[0] = CUBE_STYLE_MIXED_STRING;
  examples[1] = CUBE_STYLE_NEVER_DOUBLES_STRING;
  examples[2] = "70/78";
  *text = "Specifies how computer players play the doubling cube. autoplay and "
          "choosecube use it. cubeplayer sets both players, and cubeplayer1 "
          "and cubeplayer2 set one. " CUBE_STYLE_MIXED_STRING
          ", the default, doubles and accepts partly by chance, so that "
          "neither gives its rack away. " CUBE_STYLE_NEVER_DOUBLES_STRING
          " accepts in the same way, but never doubles. Two percentages, such "
          "as 70/78, double from the first chance of winning and decline when "
          "the doubler's is above the second.";
}

// The help of the opening book options: autoplay's -book, and -obook (see
// help_entry_fill, which is at the function size limit).
static void add_book_help_arg(arg_token_t arg_token, const char **usages,
                              const char **examples, const char **text) {
  switch (arg_token) {
  case ARG_TOKEN_BOOK:
  case ARG_TOKEN_P1_BOOK:
  case ARG_TOKEN_P2_BOOK:
    usages[0] = "<true_or_false>";
    examples[0] = "true";
    examples[1] = "false";
    *text = "Specifies whether autoplay opens with the opening book's best "
            "play. It is for both players (book), or one (book1 or book2), "
            "and replaces generating or simulating on a game's first turn. "
            "The book is the one -obook loads; autoplay refuses to start "
            "without one, or with one made for another lexicon, board, bingo "
            "bonus or variant. Off by default.";
    break;
  case ARG_TOKEN_OPENING_BOOK:
    usages[0] = "<book_or_false>";
    examples[0] = "CSW24";
    examples[1] = "false";
    *text = "Loads the opening book <data path>/books/<book>.obk, or unloads "
            "it with false. With a book loaded, sim, gsimulate and "
            "rgsimulate show the book's sim results for the game's first move "
            "instead of simulating, when the rack is full, no opponent rack "
            "is known and the book was made for the game's lexicon, letter "
            "distribution, board, bingo bonus and variant. After a pass, an "
            "exchange or a withdrawn phony they simulate, since what they "
            "imply about the opponent's rack changes the unseen tiles. The "
            "book's plays "
            "become the move list, in its order, for commit and the rest. "
            "The book comes from birdtest's simulations of every full rack "
            "(convert pooled2book). Not loaded by default.";
    break;
  case ARG_TOKEN_SIM_USE_BOOK:
    usages[0] = "<true_or_false>";
    examples[0] = "false";
    examples[1] = "true";
    *text = "Specifies whether simulations show the opening book's results "
            "for a game's first move (see obook). sim, gsimulate and "
            "rgsimulate all do; false simulates the position as any other, "
            "leaving the book loaded. On by default.";
    break;
  default:
    break;
  }
}

// The help for the players' autoplay endgame and pre-endgame options, and for
// the pre-endgame adjustments (see help_entry_fill, which is at the function
// size limit).
static void add_player_solver_help_arg(arg_token_t arg_token,
                                       const char **usages,
                                       const char **examples,
                                       const char **text) {
  switch (arg_token) {
  case ARG_TOKEN_P1_ENDGAME_PLIES:
  case ARG_TOKEN_P2_ENDGAME_PLIES:
    usages[0] = "<plies>";
    examples[0] = "0";
    examples[1] = "6";
    *text = "Has player 1 or 2 solve the endgame during autoplay, to this "
            "many plies, once the bag is empty. 0 (the default) turns off "
            "both endgame and pre-endgame solving, since the pre-endgame "
            "solver scores its emptier scenarios with endgame solves. No "
            "time limit applies: the depth bounds the work. Unlike -eplies, "
            "which sets the endgame command's depth, this changes how the "
            "player plays.";
    break;
  case ARG_TOKEN_P1_PEG_MAX_BAG:
  case ARG_TOKEN_P2_PEG_MAX_BAG:
    usages[0] = "<bag_size>";
    examples[0] = "0";
    examples[1] = "4";
    *text =
        "Has player 1 or 2 solve the pre-endgame during autoplay. It does so "
        "while the bag holds 1 to this many tiles (at most 4). 0 (the default) "
        "turns it off, and so does -eplies1/-eplies2 0. The schedule is "
        "-pegtopk1/2, -pegstride1/2, -pegpess1/2, -pegnested1/2, "
        "-pegncaps, -pegndepth and -pegnstrides; no time limit applies.";
    break;
  case ARG_TOKEN_P1_PEG_TOP_K:
  case ARG_TOKEN_P2_PEG_TOP_K:
    usages[0] = "<count1>,<count2>,...";
    examples[0] = "32,16,8,4,2";
    *text = "Per-stage survivor counts for player 1's or 2's autoplay "
            "pre-endgame solves (see -pegtopk). Each count must be an "
            "integer >= 2; the exhaustive 'all'/0 setting is not allowed "
            "here. Defaults to 32,16,8,4,2.";
    break;
  case ARG_TOKEN_P1_PEG_STRIDE:
  case ARG_TOKEN_P2_PEG_STRIDE:
    usages[0] = "<stride>";
    examples[0] = "1";
    *text = "Scenario-sampling stride for player 1's or 2's autoplay "
            "pre-endgame solves (see -pegstride). Must be >= 1; 1 (the "
            "default) is full enumeration.";
    break;
  case ARG_TOKEN_P1_PEG_PESSIMISTIC:
  case ARG_TOKEN_P2_PEG_PESSIMISTIC:
    usages[0] = "<true_or_false>";
    examples[0] = "false";
    *text = "Opponent model for player 1's or 2's autoplay pre-endgame "
            "solves (see -pegpess). Defaults to false (rational).";
    break;
  case ARG_TOKEN_P1_PEG_NESTED:
  case ARG_TOKEN_P2_PEG_NESTED:
    usages[0] = "<true_or_false>";
    examples[0] = "true";
    *text = "Nested lookahead for player 1's or 2's autoplay pre-endgame "
            "solves (see -pegnested). Defaults to true.";
    break;
  case ARG_TOKEN_PEG_NESTED_CAND_CAPS:
    usages[0] = "<cap1>,<cap2>,...";
    examples[0] = "8,4,2";
    *text = "Per-level candidate caps of the nested PEG lookahead. They apply "
            "to the peg command, analyze and both players' autoplay "
            "pre-endgame solves. "
            "Each must be >= 1. Defaults to 8,4,2 for autoplay and a timed "
            "peg, and to every candidate (up to 64) for a complete one.";
    break;
  case ARG_TOKEN_PEG_NESTED_DEPTH:
    usages[0] = "<depth>";
    examples[0] = "1";
    *text = "How many nested pre-endgames deep PEG looks before a greedy "
            "rollout, from 1 to 24. This applies to the peg command, analyze "
            "and both players' autoplay pre-endgame solves. Defaults to 1 for "
            "autoplay and a timed "
            "peg, and to 24, as deep as a game can need, for a complete one.";
    break;
  case ARG_TOKEN_PEG_NESTED_STRIDES:
    usages[0] = "<bag1>,<bag2>,<bag3>,<bag4>";
    examples[0] = "1,1,5,7";
    *text =
        "Scenario-sampling stride of an inner pre-endgame with a bag of 1, 2, "
        "3 and 4 tiles. This applies to the peg command, analyze and both "
        "players' autoplay pre-endgame solves. Each must be >= 1. "
        "Defaults to 1,1,5,7 for autoplay and a timed peg, and to 1 (every "
        "scenario) for a complete one.";
    break;
  case ARG_TOKEN_PEG_ADJUST:
    usages[0] = "<adjustments_auto_or_none>";
    examples[0] = "CSW24_pegadjust";
    examples[1] = "none";
    *text = "Specifies the pre-endgame adjustments for both players. The "
            "'pegadjust1' and 'pegadjust2' options override it. The "
            "adjustments, read from <data path>/strategy/<adjustments>.csv, "
            "are amounts added to the static equity of a tile placement by "
            "the tiles in the bag less the tiles played plus the rack size. "
            "A table reaches as far as its file's highest index. In a "
            "player's simulations, both sides' plies in the rollouts use "
            "that player's adjustments. auto (the default for the command "
            "line program and the library's magpie_create()) gives a player "
            "its lexicon's own table, <lexicon>_pegadjust, where the data "
            "has one, and none otherwise; the commands that train static "
            "values (leavegen, census, patgen and pegfit) play without it. "
            "none plays without adjustments, and is the default for the "
            "browser build and browser games. A name or none stays as given "
            "when the lexicon changes, and the settings file keeps it, "
            "until auto returns the choice to the lexicon; 'default' is "
            "accepted for auto.";
    break;
  case ARG_TOKEN_P1_PEG_ADJUST:
  case ARG_TOKEN_P2_PEG_ADJUST:
    usages[0] = "<adjustments_auto_or_none>";
    examples[0] = "CSW24_pegadjust";
    examples[1] = "none";
    *text = "Specifies the pre-endgame adjustments for the given player. "
            "This can be used with the autoplay command to compare two "
            "tables, or a table with none. In the player's simulations, "
            "both sides' plies in the rollouts use them. See 'pegadjust' "
            "for auto and none.";
    break;
  case ARG_TOKEN_POOL_SHIFT:
    usages[0] = "<weight>";
    usages[1] = "exact";
    usages[2] = "auto";
    examples[0] = "1.2";
    examples[1] = "0";
    examples[2] = "exact";
    examples[3] = "auto";
    *text = "Specifies the weight of the pool shift for both players. The "
            "'poolshift1' and 'poolshift2' options override it. A leave's "
            "value is an average over the tiles a typical game leaves "
            "unseen. The pool shift corrects it for the tiles unseen now, "
            "the bag and the opponent's rack: to each play's leave value it "
            "adds the weight times the tiles the play draws, times the sum "
            "over the tiles of (the tile's share of the unseen tiles less "
            "its share of a full bag) times the value of the leave with "
            "that tile added. A play that draws from a rich pool gains, one "
            "that draws from a poor pool loses, and a leave gains when the "
            "pool holds the tiles that go with it. It applies to plays and "
            "exchanges made from a full rack while the bag holds at least a "
            "rack of tiles, for leaves of up to two tiles fewer than a "
            "rack. 0 turns it off, and 1 adds the correction as computed. In a "
            "player's simulations, both sides' plies in "
            "the rollouts use that player's weight, but an opponent with "
            "other leaves plays without it. The table it reads is "
            "built from the player's leaves when the weight is first set, "
            "which takes about a quarter of a second. The commands that "
            "train static values (leavegen, census, patgen and pegfit) and "
            "inferences play without it. 'exact' replaces the correction "
            "with the exact leave values: a leave is worth the mean value "
            "of the full rack it becomes, over every draw from the unseen "
            "tiles, read from the rack value table of the player's leaves "
            "(the .rvt file of the same name). It applies where the pool "
            "shift does and to leaves one tile short of a rack, and takes "
            "milliseconds for each rack whose moves are generated, where the "
            "weighted correction takes microseconds. So in a player's "
            "simulations only the moves simmed are valued exactly. A "
            "simulation from a bag of at least a rack builds the exact "
            "leave values of its own unseen tiles once, and the plies of "
            "its rollouts read those with the pool shift from them at "
            "weight 1. Any other simulation's rollouts take the pool shift "
            "at weight 1.2. "
            "'auto', the default, is 'exact' for leaves with a rack value "
            "table and 1.2 for leaves without one, except that autoplay "
            "and inftempfit play without the pool shift: set a weight or "
            "'exact' to have them play with it.";
    break;
  case ARG_TOKEN_P1_POOL_SHIFT:
  case ARG_TOKEN_P2_POOL_SHIFT:
    usages[0] = "<weight>";
    examples[0] = "1.2";
    examples[1] = "0";
    *text = "Specifies the weight of the pool shift for the given player. "
            "This can be used with the autoplay command to compare two "
            "weights, or a weight with none. See 'poolshift' for exact and "
            "auto.";
    break;
  default:
    // The LAMC, recursive search, rollout finish and autoplay static bag
    // options.
    add_lamc_rlamc_help_arg(arg_token, usages, examples, text);
    break;
  }
}

// The help of the pre-endgame solver's options (see help_entry_fill, which is
// at the function size limit).
static void add_peg_help_arg(arg_token_t arg_token, const char **usages,
                             const char **examples, const char **text) {
  switch (arg_token) {
  case ARG_TOKEN_PEG_TIME_LIMIT:
    usages[0] = "<time_limit_seconds>";
    *text =
        "Specifies the time limit in seconds for the pre-endgame solver. It "
        "applies to the peg command and analyze's pre-endgame turns. A value "
        "of "
        "0 (the default) is unlimited. The limit picks the strategy: with "
        "none and no -pegtopk, the solve is complete (every candidate "
        "solved with first-win endgames -pegplies deep, cut once it cannot "
        "reach the best, so spreads are not shown); with one, it is the "
        "staged cascade (see -pegtopk), which always has an answer from its "
        "last completed stage.";
    break;
  case ARG_TOKEN_PEG_PLIES:
    usages[0] = "<plies|end>";
    examples[0] = "6";
    examples[1] = "end";
    *text =
        "The endgame depth of the pre-endgame solver's complete solve. That "
        "is a solve with no -pegtlim or -pegtopk, or with -pegtopk all, in "
        "the peg command and in "
        "analyze's pre-endgame turns. Each endgame once the bag is empty "
        "is searched this many plies deep, and a line still going there is "
        "finished by a greedy playout, so its results are estimates, which "
        "can be wrong when a line turns after that depth. end (or 0) "
        "searches every line to the end of the game, so its results are "
        "proven, and can take minutes at 1 in the bag. Defaults to 3.";
    break;
  case ARG_TOKEN_PEG_TOP_K:
    usages[0] = "<count1>,<count2>,...";
    examples[0] = "32,16,8,4,2";
    examples[1] = "all";
    *text =
        "Per-stage SURVIVOR counts for the PEG halving stages, overriding "
        "the "
        "default 32,16,8,4,2. Stage 0 always greedy-evaluates EVERY "
        "candidate "
        "play; each count is how many top plays are then KEPT and re-ranked "
        "at the next ply of fidelity (e.g. 32,16,8,4,2 keeps the top 32 "
        "after "
        "stage 0, then narrows 16/8/4/2 across the halving stages). "
        "'default' goes back to no override, as if -pegtopk had not been "
        "given. A single "
        "'all' (or 0) is the EXHAUSTIVE setting: keep every candidate and "
        "solve each in one deep stage, its endgames -pegplies deep, with "
        "full scenario enumeration (ignores -pegstride). Realistic at "
        "1-in-bag, "
        "astronomically slow at higher bag counts. Each count must be "
        "'all'/0 "
        "or an integer >= 2.";
    break;
  case ARG_TOKEN_PEG_STRIDE:
    usages[0] = "<stride>";
    examples[0] = "7";
    examples[1] = "1";
    *text = "PEG scenario-sampling stride for the halving stages (bag >= 3). "
            "Set > 1 to evaluate ~1/stride of the scenarios, reweighted to "
            "preserve the expected aggregate (faster, approximate). Default "
            "(<= 1) is full enumeration. Ignored for bag <= 2.";
    break;
  case ARG_TOKEN_PEG_NOPRUNE:
    usages[0] = "<moves>";
    examples[0] = "11J.MEH";
    examples[1] = "8D.WORD,J11.BUM";
    *text = "Removed. Give the moves to protect as the peg command's second "
            "argument (peg leaves1 8D.WORD), which adds them to the "
            "candidates and carries them through every stage for that one "
            "solve.";
    break;
  case ARG_TOKEN_PEG_PESSIMISTIC:
    usages[0] = "<true/false>";
    examples[0] = "true";
    *text = "PEG opponent model. true (the default) = pessimistic: wherever "
            "the opponent replies, it tries every reply as if it could see "
            "the mover's rack and the bag order and plays the worst one for "
            "the mover, so a win% from an endgame stage is a guaranteed lower "
            "bound; the greedy seed ranks by the rational playout. false = "
            "rational: the opponent chooses from what it can see, and its "
            "choice is scored on the actual racks.";
    break;
  case ARG_TOKEN_PEG_SPREAD:
    usages[0] = "<true/false>";
    examples[0] = "true";
    *text = "PEG spread. Either way the plays rank by win%, mean spread "
            "breaking ties. false (the default) looks only for wins: its "
            "endgames may be solved first-win, which tells a win from a loss "
            "but not by how much, so a tie in win% may stay unbroken. true "
            "solves every endgame for its exact spread (never first-win) and "
            "cuts no play early, so every play's mean spread is exact and "
            "breaks its ties exactly, as in a game too far gone for win% to "
            "tell the plays apart; it is slower.";
    break;
  case ARG_TOKEN_PEG_NESTED:
    usages[0] = "<true/false>";
    examples[0] = "false";
    *text =
        "PEG non-emptier leaf evaluation. true (default) = nested inner-peg "
        "lookahead (solve the opponent's sub-pre-endgame; see -pegndepth, "
        "-pegncaps and -pegnstrides for its schedule); false = flat "
        "greedy/pessimistic rollout. Nested wins more decisions but costs "
        "more per solve.";
    break;
  case ARG_TOKEN_PEG_JSON:
    usages[0] = "<true/false>";
    examples[0] = "true";
    *text = "Include structured PEG progress before the text table.";
    break;
  case ARG_TOKEN_PEG_OUTCOMES:
    usages[0] = "<true/false>";
    examples[0] = "true";
    *text =
        "When true, adds a per-play outcomes column to the graded table. The "
        "largest of the winning / losing / tying draw lists is implied by "
        "the "
        "counts and the smaller ones are shown, comma-separated with "
        "W:/L:/T: "
        "labels. The implied list is named (\", otherwise wins/loses/ties\") "
        "only when the cell is otherwise ambiguous: ties are the implied "
        "majority, or the tie list is the only one shown. A draw is a sorted "
        "multiset (FGHI) when order is irrelevant, or a slash-joined "
        "sequence "
        "(F/G/H/I) when it matters; each carries an xN labeled-ordering "
        "weight. Default true.";
    break;
  case ARG_TOKEN_PEG_OUT_WIDTH:
    usages[0] = "<columns>";
    examples[0] = "100";
    examples[1] = "0";
    *text = "Maximum whole-line width for the graded outcomes column "
            "(default 200). The column wraps at token boundaries, indented "
            "under its header; the width is clamped up so a cell always fits "
            "its label plus one worst-case token. 0 = unbounded (no wrap).";
    break;
  case ARG_TOKEN_PEG_OUT_LINES:
    usages[0] = "<lines>";
    examples[0] = "1";
    examples[1] = "0";
    *text = "Maximum wrapped lines per outcomes cell (default 1); a truncated "
            "cell ends with '...'. 0 = unlimited. When any cell is truncated, "
            "the full untruncated chart is written to a timestamped file "
            "under data/pegcharts/ and its path is printed above the table.";
    break;
  default:
    break;
  }
}

// Help
// The contribute and convert commands' help, apart from help_entry_fill to
// keep it under the function-size limit:
// each fills usages and examples and returns the text.
static const char *contribute_help(const char **usages, const char **examples) {
  usages[0] = "[<settings_path>]";
  examples[0] = "";
  examples[1] = "my_contribute.txt";
  return "Contributes to birdtest by running its server's tasks. It claims "
         "tasks, executes them with MAGPIE's "
         "own command API, and submits the results, repeating until the "
         "server has no more work or the settings file's maxtasks is "
         "reached. Settings (server, apikey, uuid, threads, maxtasks, "
         "idlewait, diskreserve, memreserve) come from the given file, or "
         "contribute.txt in the "
         "working directory if no path is given -- never from the command "
         "line, since an API key there ends up in shell history and ps "
         "output. Every setting is optional, and so is contribute.txt itself "
         "(a file given by path must exist): with none, MAGPIE contributes "
         "anonymously to " CONTRIBUTE_DEFAULT_SERVER " on all but one core, "
         "and creates contribute.txt to save the identity the server "
         "issues. The wordmaps a job's players use are built only into the "
         "disk "
         "space beyond diskreserve GB (default 2), deleting those built for "
         "other jobs first, least recently used first, and built and held "
         "only in the memory beyond memreserve GB (default 1); one that does "
         "not fit is skipped and the task runs without it. A data file a job "
         "requires that the data directory does not have, or has with other "
         "contents, is fetched from the server into the data directory's "
         "birdtest folder, never over the data's own files.";
}

static const char *census_help(const char **usages, const char **examples) {
  usages[0] = "<recipe> [<output_name>] [null|leaves|table]";
  examples[0] = "3x256,2048";
  examples[1] = "4x256 CSW24_census";
  examples[2] = "8192 CSW24 table";
  return "Generates leaves for the current lexicon with the census. It "
         "values every leave exactly on each of many boards against the "
         "leaves of the generation before. The recipe gives each "
         "generation's board count, where KxN is K generations of N boards: "
         "3x256,2048 is the best measured, and 4x256 is much faster and "
         "almost as good. Each generation is written as "
         "<output_name>_gen_<gen_number>, and the result as <output_name> "
         "(default: <lexicon>_census), with the values it gives to full "
         "racks, each the value of keeping every tile, beside it as "
         "<output_name>.rvt. With null (the default) the boards are "
         "played greedily by score and the first generation starts from "
         "leaves of zero; with leaves they are played by the current leaves, "
         "which the first generation starts from. With table, a recipe of "
         "one generation values the full racks with the current leaves and "
         "writes only <output_name>.rvt, the table that goes with those "
         "leaves. The census values a full "
         "rack as the best of its plays and its exchanges, so it assumes an "
         "exchange is always allowed. Use the -seed and -threads options. "
         "The census is about as strong as leavegen alone; the blend of the "
         "two is stronger than either.";
}

static const char *leave_blend_help(const char **usages,
                                    const char **examples) {
  usages[0] = "<first_leaves> <second_leaves> <weight> <output_name>";
  examples[0] = "CSW24_census CSW24_gen_2 0.5 CSW24_blend";
  return "Mixes two leave tables leave by leave, taking <weight> of the "
         "second and the rest of the first. A leave only one table holds "
         "keeps that table's value. The census and self-play (leavegen) "
         "tables mixed at 0.5 measured stronger than either.";
}

static const char *peg_fit_help(const char **usages, const char **examples) {
  usages[0] = "<games> <rollouts> <endgame_plies> [<output_name> "
              "[<tiles_left>]]";
  examples[0] = "1000 16 2";
  examples[1] = "4000 128 0 CSW24_static";
  examples[2] = "4000 16 0 CSW24_static_long 12";
  return "Fits pre-endgame adjustments to static play's outcomes. They "
         "adjust a tile placement's static equity by the tiles it leaves in "
         "the bag, or, if it empties the bag, by the tiles it leaves on the "
         "mover's rack. The table reaches the plays that leave up to "
         "<tiles_left> tiles in the bag (default: the rack size less two), "
         "and static self-play gives the positions: those with tiles in the "
         "bag, at most a rack more than <tiles_left>. In each, the best play "
         "of each count by static equity without the adjustments is played out "
         "to the end <rollouts> times, with the same draws for every count, "
         "and the fit is the least squares one of each play's outcome less "
         "its static equity as a position term plus a count term. With "
         "<endgame_plies> above 0, play stops when the bag is empty and the "
         "endgame is solved that many plies deep. That is much slower than "
         "static play, and it values tempo more. Self-play uses the "
         "pre-endgame adjustments named with 'pegadjust', which both "
         "players must share, and none for players left at auto. The table "
         "is written as data/strategy/<output_name>.csv (default: "
         "<lexicon>_pegadjust, the table auto loads) and can be loaded with "
         "'pegadjust'. Use the -seed, -threads and -ttfraction options.";
}

// One case for all three in add_help_arg_to_string_builder, which is at the
// function size limit.
static const char *inference_temperature_fit_help(const char **usages,
                                                  const char **examples) {
  usages[0] = "<games> [<output_name>]";
  examples[0] = "1000";
  examples[1] = "400 CSW24_sim_inftemp";
  return "Fits inference temperatures by bag to self-play. Autoplay plays the "
         "games with the players as set, game pairs and all. At each tile "
         "placement made with tiles in the bag that keeps tiles, and each "
         "exchange, the opponent infers the leave from the play at each "
         "temperature of a grid from 0.5 to 32 points, scored by the log of "
         "the probability it gives the leave really kept (mixed 1% with the "
         "draw prior) less the draw prior's. Placements fall into bands by "
         "the bag before them, up to 7, 13, 20, 30, 45 and 60 tiles and "
         "above, the bands past 20 scaled to the distribution's starting "
         "bag. Each band gives a knot at its mean bag with its best "
         "temperature, and the exchanges an exchange temperature. The table "
         "is written as data/strategy/<output_name>.csv (default: "
         "<leaves>_inftemp, the table auto loads) and can be loaded with "
         "'inftemps'. Fit against the player whose rack is to be inferred: "
         "the table depends on how it chooses its plays. Use the -seed and "
         "-threads options.";
}

static const char *census_leave_blend_or_peg_fit_help(int token,
                                                      const char **usages,
                                                      const char **examples) {
  if (token == ARG_TOKEN_INFERENCE_TEMPERATURE_FIT) {
    return inference_temperature_fit_help(usages, examples);
  }
  if (token == ARG_TOKEN_CENSUS) {
    return census_help(usages, examples);
  }
  if (token == ARG_TOKEN_PEG_FIT) {
    return peg_fit_help(usages, examples);
  }
  return leave_blend_help(usages, examples);
}

static const char *convert_help(const char **usages, const char **examples) {
  usages[0] = "<type> <name_without_extension> [<letter_distribution>]";
  examples[0] = "klv2csv CSW21";
  examples[1] = "dawg2wordmap NWL20 english";
  examples[2] = "rackequity2klv gen1 english";
  examples[3] = "text2wordmap NWL20";
  examples[4] = "winpct CSW24_winpct_record CSW24_winpct";
  return "Converts a data file to another format. The type picks the "
         "conversion, and the input and output share the given name with "
         "different file extensions. The letter "
         "distribution defaults to the lexicon's distribution. Types include "
         "text2kwg, text2wordmap, dawg2wordmap, dawg2text, csv2klv, klv2csv, "
         "pooled2book, rackequity2klv and winpct. pooled2book "
         "builds the opening book books/<name>.obk, which shows sim results "
         "for the game's first move, from books/<name>.pooled.jsonl. "
         "rackequity2klv "
         "reads lexica/<name>.csv, one 'rack,count,equity_sum' row per full "
         "rack, and writes the KLV those results imply; every full rack the "
         "distribution draws must appear exactly once. winpct takes a "
         "recorded win percentage table (autoplay winpct) and an output table "
         "name in place of the letter distribution, chooses smoothing by "
         "cross-validating the record's two independent samples, and writes "
         "the smoothed table. XS conversions use explicit file paths: "
         "conv counts2xsw counts.tsv[.gz] book.xsw.json.gz CSW24|NWL23; "
         "conv cgp2xsp position.cgp position.xsp [CSW24|NWL23|none] "
         "[search_ms]; "
         "conv xsp2cgp position.xsp position.cgp; "
         "conv gcg2xsg game.gcg[.gz] game.xsg [CSW24|NWL23|none]; "
         "conv xsg2gcg game.xsg game.gcg. Encoding defaults to CSW24 and "
         "20 ms of position optimization. XS assets are resolved under "
         "xs/english-v1 in the configured data paths.";
}

// A hotkey letter reaches the first command that claims it, so a later one
// (rrack, after rack) is typed by its shortest unambiguous name instead.
static bool help_hotkey_reaches_arg(const Config *config,
                                    const arg_token_t arg_token) {
  const ParsedArg *parg = config_get_parg(config, arg_token);
  if (!parg->is_hotkey) {
    return false;
  }
  for (int token_idx = 0; token_idx < (int)arg_token; token_idx++) {
    const ParsedArg *other_parg = config_get_parg(config, token_idx);
    if (other_parg->is_hotkey && other_parg->name[0] == parg->name[0]) {
      return false;
    }
  }
  return true;
}

// The short name, when it differs from the full name, then the full name, each
// with the prefix they are typed with.
static void add_help_names(StringBuilder *sb, const char *prefix,
                           const char *short_name, const char *name,
                           const char *separator) {
  if (!strings_equal(short_name, name)) {
    string_builder_add_formatted_string(sb, "%s%s%s", prefix, short_name,
                                        separator);
  }
  string_builder_add_formatted_string(sb, "%s%s", prefix, name);
}

// What help has to say about a command or option.
typedef struct HelpEntry {
  const char *usages[HELP_MAX_LINES];
  const char *examples[HELP_MAX_LINES];
  const char *text;
  const char *name;
  const char *short_name;
  // What the name is typed after: the dash of an option.
  const char *prefix;
  // Holds short_name when that is a hotkey.
  char hotkey_name[2];
} HelpEntry;

// The help for the options that decide when a sim stops and which plays it
// stops sampling (see help_entry_fill, which is at the function size limit).
static void add_sim_stop_help_arg(arg_token_t arg_token, const char **usages,
                                  const char **examples, const char **text) {
  switch (arg_token) {
  case ARG_TOKEN_STOP_COND_PCT:
    usages[0] = "<stop_cond_pct>";
    examples[0] = "95";
    examples[1] = "98.5";
    examples[2] = "99";
    examples[3] = "99.9999";
    *text = "Specifies the statistical confidence level for the simulations, "
            "ranging from 0 to 100 exclusive. A higher confidence level "
            "improves the accuracy of the results, but takes longer to run.";
    break;
  case ARG_TOKEN_MIN_PLAY_ITERATIONS:
    usages[0] = "<min_play_iterations>";
    examples[0] = "1";
    examples[1] = "500";
    *text = "Specifies the minimum number of iterations a candidate move must "
            "receive when running simulations. 1 by default. Raise it for "
            "dependable numbers on every move, and not only the best few.";
    break;
  case ARG_TOKEN_P1_STOP_COND_PCT:
  case ARG_TOKEN_P2_STOP_COND_PCT:
    usages[0] = "<stop_condition_pct>";
    *text = "Specifies the stopping condition percentage for player 1 or 2 "
            "during autoplay simulation.";
    break;
  case ARG_TOKEN_CUTOFF:
    usages[0] = "<cutoff>";
    examples[0] = "0.005";
    examples[1] = "0";
    *text = "Ranks simmed plays by equity when they all but surely win, or "
            "lose. That is, plays that are both within this many percentage "
            "points of 100%, or both of 0%. It matters with uspread 0, and "
            "does not stop the simulation, which is up to certainmargin. "
            "0.005 by default.";
    break;
  case ARG_TOKEN_CERTAIN_MARGIN:
    usages[0] = "<percent>";
    examples[0] = "0.5";
    examples[1] = "0.1";
    *text = "Stops a simulation once its best play is certain enough to win, "
            "or every play to lose. That takes the samples to show, at the "
            "confidence of scondition, or 99 without one, that the best play "
            "wins within this "
            "many percentage points of 100%, or every play within as many of "
            "0%. Raise it if simulations of won games take too long. 0 never "
            "stops for this reason. It matters with uspread 0, since otherwise "
            "spread keeps the value plays are ranked by away from 0% and 100%. "
            "0.5 by default.";
    break;
  case ARG_TOKEN_P1_CERTAIN_MARGIN:
  case ARG_TOKEN_P2_CERTAIN_MARGIN:
    usages[0] = "<percent>";
    *text = "Specifies certainmargin for player 1 or 2 during autoplay.";
    break;
  case ARG_TOKEN_PRUNE_MARGIN:
    usages[0] = "<percent>";
    examples[0] = "0.1";
    examples[1] = "0";
    *text = "Specifies how much better a play similar to the best one may be "
            "and still be ignored. Plays that put the same tiles in the same "
            "place for the same score are similar, and often sim nearly "
            "alike. A simulation stops sampling one, and marks it X, once the "
            "samples show at the confidence of scondition, or 99 without one, "
            "that it is better by "
            "no more than this many percentage points of the value plays are "
            "ranked by. Raise it if simulations spend too long on similar "
            "plays, and lower it to tell them apart. It does not apply to "
            "opening plays. 0.1 by default. A play that another is sure to be "
            "at least as good as is marked X too, whatever this is.";
    break;
  case ARG_TOKEN_P1_PRUNE_MARGIN:
  case ARG_TOKEN_P2_PRUNE_MARGIN:
    usages[0] = "<percent>";
    *text = "Specifies prunemargin for player 1 or 2 during autoplay.";
    break;
  case ARG_TOKEN_PRUNE_SAMPLES:
    usages[0] = "<samples>";
    examples[0] = "100";
    *text = "Specifies the samples two plays must share before prunemargin "
            "applies. A play with the same result as the best one on all of "
            "them is ignored whatever the margin. 100 by default.";
    break;
  case ARG_TOKEN_P1_PRUNE_SAMPLES:
  case ARG_TOKEN_P2_PRUNE_SAMPLES:
    usages[0] = "<samples>";
    *text = "Specifies prunesamples for player 1 or 2 during autoplay.";
    break;
  default:
    break;
  }
}

static void help_entry_fill(const Config *config, int token,
                            const bool is_async_command, HelpEntry *entry) {
  const char **usages = entry->usages;
  const char **examples = entry->examples;
  const char *text = "";
  const char *name = NULL;
  const char *shortest_unambiguous_name = NULL;
  entry->prefix = "";
  if (is_async_command) {
    async_token_t async_token = token;
    switch (async_token) {
    case ASYNC_STOP_COMMAND_TOKEN:
      usages[0] = "";
      text = "Stops the currently running command.";
      name = ASYNC_STOP_COMMAND_STRING;
      shortest_unambiguous_name = ASYNC_STOP_COMMAND_STRING_SHORT;
      break;
    case ASYNC_STATUS_COMMAND_TOKEN:;
      usages[0] = "";
      text = "Prints the status of the currently running command.";
      name = ASYNC_STATUS_COMMAND_STRING;
      shortest_unambiguous_name = ASYNC_STATUS_COMMAND_STRING_SHORT;
      break;
    case ASYNC_SHOW_GAME_COMMAND_TOKEN:
      usages[0] = "";
      text = "Shows the game while a command runs, as shgame does.";
      name = ASYNC_SHOW_GAME_COMMAND_STRING;
      shortest_unambiguous_name = ASYNC_SHOW_GAME_COMMAND_STRING_SHORT;
      break;
    case NUMBER_OF_ASYNC_COMMAND_TOKENS:
      log_fatal("encountered unexpected async command token in help command");
      break;
    }
  } else {
    arg_token_t arg_token = token;
    const ParsedArg *parg = config_get_parg(config, arg_token);
    name = parg->name;
    shortest_unambiguous_name = parg->shortest_unambiguous_name;
    if (help_hotkey_reaches_arg(config, arg_token)) {
      entry->hotkey_name[0] = name[0];
      shortest_unambiguous_name = entry->hotkey_name;
    }
    if (!parg->is_command) {
      entry->prefix = "-";
    }
    switch (arg_token) {
    case ARG_TOKEN_PAT_GEN:
    case ARG_TOKEN_PAT:
    case ARG_TOKEN_P1_PAT:
    case ARG_TOKEN_P2_PAT:
    case ARG_TOKEN_PAT_CLASSES:
    case ARG_TOKEN_P1_PAT_CLASSES:
    case ARG_TOKEN_P2_PAT_CLASSES:
    case ARG_TOKEN_PAT_CANDIDATES:
    case ARG_TOKEN_P1_PAT_CANDIDATES:
    case ARG_TOKEN_P2_PAT_CANDIDATES:
    case ARG_TOKEN_PAT_ROLLOUT:
    case ARG_TOKEN_P1_PAT_ROLLOUT:
    case ARG_TOKEN_P2_PAT_ROLLOUT:
    case ARG_TOKEN_PAT_ROLLOUT_CLASSES:
    case ARG_TOKEN_P1_PAT_ROLLOUT_CLASSES:
    case ARG_TOKEN_P2_PAT_ROLLOUT_CLASSES:
    case ARG_TOKEN_PAT_ROLLOUT_FAST:
    case ARG_TOKEN_P1_PAT_ROLLOUT_FAST:
    case ARG_TOKEN_P2_PAT_ROLLOUT_FAST:
    case ARG_TOKEN_PAT_LABEL_PLIES:
      add_pat_help_arg(arg_token, usages, examples, &text);
      break;
    case ARG_TOKEN_HELP:
      usages[0] = "[<command_or_option>]";
      examples[0] = "";
      examples[1] = "infer";
      examples[2] = "numplays";
      examples[3] = "options";
      text =
          "Prints the commands by task. Use 'help <command>' for a command's "
          "usage and options, 'help <option>' for one option and the "
          "commands that use it, and 'help options' for every option.";
      break;
    case ARG_TOKEN_SET:
      usages[0] = "<option1> <value1> <option2> <value2> ...";
      examples[0] = "-numplays 15 -minp 100";
      text = "Sets any number of specified options.";
      break;
    case ARG_TOKEN_CGP:
      usages[0] = "<board> <racks> <scores> <consecutive_zeros>";
      examples[0] = "15/15/15/15/14V/14A/14N/6GUM5N/7PEW4E/9EF3R/9BEVELS/15/15/"
                    "15/15 AEEIILZ/CDGKNOR 56/117 0";
      text = "Loads the specified CGP into the game.";
      break;
    case ARG_TOKEN_MOVES:
      usages[0] = "<move>";
      usages[1] = "<move>, <move>, ...";
      examples[0] = " 8F LIN";
      examples[1] = " 8F LIN, 8D  ZILLION, 8F ZILLION, pass";
      text = "Adds the moves to the move list. Multiple moves must be "
             "delimited by commas as opposed to spaces.";
      break;
    case ARG_TOKEN_RACK:
      usages[0] = "<rack>";
      text = "Sets the rack for the player on turn.";
      break;
    case ARG_TOKEN_RANDOM_RACK:
      usages[0] = "";
      text = "Sets a random rack for the player on turn.";
      break;
    case ARG_TOKEN_GEN:
      usages[0] = "";
      text = "Generates moves for the current position.";
      break;
    case ARG_TOKEN_SIM:
      usages[0] = "[<opponent_known_rack>]";
      examples[0] = "";
      examples[1] = "ABCD";
      examples[2] = "-";
      text = "Runs a Monte Carlo simulation for the current position using the "
             "specified opponent rack. If no rack is specified, the opponent "
             "known rack from the game history is used. If the game history "
             "has a known rack for the opponent, you can use '-' to force the "
             "sim to use a completely random rack.";
      break;
    case ARG_TOKEN_RLAMC_SIM:
      usages[0] = "[<opponent_known_rack>]";
      examples[0] = "";
      examples[1] = "ABCD";
      examples[2] = "-";
      text = "Runs simulate with RLAMC (see -rlamc) on for this simulation "
             "only, with the -rlamc* settings. A later simulate runs as -rlamc "
             "says.";
      break;
    case ARG_TOKEN_SNOPRUNE:
      usages[0] = "[[<opponent_known_rack>], <move1>[,<move2>,...]]";
      examples[0] = "";
      examples[1] = ", 8G QI";
      examples[2] = "-, 8G QI,8H QI";
      examples[3] = "ABC, 8G QI,8H QI";
      examples[4] = "8G.QI,8H.QI";
      text = "Simulates the current position, preventing the BAI algorithm "
             "from pruning the specified moves. "
             "The move list follows an optional opponent rack and a comma; "
             "with no rack before the comma, the opponent's currently known "
             "rack is used, and '-' forces a random opponent rack. Moves are "
             "comma-separated, with a space (8G QI) or, as peg takes them, a "
             "period (8G.QI) after the coordinate; a list in the period "
             "format needs no comma before it when there is no rack.";
      break;
    case ARG_TOKEN_GEN_AND_SIM:
      usages[0] = "[<opponent_known_rack>]";
      examples[0] = "";
      examples[1] = "ABCD";
      examples[2] = "-";
      text = "Generates moves for the current position and runs a simulation.";
      break;
    case ARG_TOKEN_RACK_AND_GEN:
      usages[0] = "<player_rack>";
      examples[0] = "ABCD";
      text = "Sets the current player rack and generates moves for the "
             "current position.";
      break;
    case ARG_TOKEN_RACK_AND_GEN_AND_SIM:
      usages[0] = "<player_rack> [<opponent_known_rack>]";
      examples[0] = "ABCD";
      examples[1] = "ABCD EFG";
      examples[2] = "ABCD -";
      text = "Sets the current player rack, generates moves for the current "
             "position, and runs a simulation.";
      break;
    case ARG_TOKEN_INFER:
      usages[0] = "";
      usages[1] = "<target_nickname> <target_played_tiles> <target_score> "
                  "[<target_known_rack>] [<nontarget_known_rack>]";
      usages[2] = "<target_nickname> <target_num_exchanged> "
                  "[<target_known_rack>] [<nontarget_known_rack>]";
      examples[0] = "";
      examples[1] = "josh ABCDE 13";
      examples[2] = "josh ABCDE 13 ABCD";
      examples[3] = "josh ABCDE 13 ABCD EFG";
      examples[4] = "josh ABCDE 13 - EFG";
      examples[5] = "josh 3 ABCDE";
      examples[6] = "josh 3 ABCDE EFG";
      examples[7] = "josh 3 - EFG";
      text =
          "Runs an exhaustive inference for what the opponent could have kept "
          "based on their previous play. If no arguments are specified, the "
          "inference will use the previous play in the game history.";
      break;
    case ARG_TOKEN_ENDGAME:
      usages[0] = "";
      usages[1] = "<position> <tiles>";
      usages[2] = "pass";
      examples[0] = "pass";
      examples[1] = "1H BORONIA";
      text = "Runs the endgame solver. An optional played move is evaluated "
             "with a full root window and included in the displayed results "
             "even when it falls outside the top-K.";
      break;
    case ARG_TOKEN_PEG:
      usages[0] = "[<candidate_set> [<moves>]]";
      usages[1] = "only <moves>";
      usages[2] = "resume";
      examples[0] = "";
      examples[1] = "all";
      examples[2] = "empty 8D.WORD";
      examples[3] = "leaves2 8D.WORD,11J.MEH";
      examples[4] = "only 11J.MEH,1F.VENeY,pass";
      examples[5] = "resume";
      text =
          "Runs the pre-endgame (PEG) solver on the current position. The bag "
          "must hold 1 to 4 tiles, or up to 7 when every candidate leaves at "
          "most 4. "
          "The first argument is the candidate set: leaves<N>, the moves that "
          "leave at most N tiles in the bag (leaves1 when it is not given); "
          "empty, which is leaves0; all, every move; only, exactly the moves "
          "that follow; or resume, which continues the last interrupted solve "
          "from its checkpoint (kept only when -pegjson and -pegoutcomes are "
          "both true). The optional second argument lists moves to add to the "
          "set and keep through every stage: comma-separated space-free UCGI "
          "moves, coordinate and tiles joined by a period (11J.MEH), and pass "
          "as pass. Exchanges are not pre-endgame moves.";
      break;
    case ARG_TOKEN_CHOOSE:
      usages[0] = "<seconds>";
      usages[1] = "<sim_seconds>,<peg_seconds>,<endgame_seconds>";
      usages[2] = "0 <used_seconds> <total_seconds> <increment_seconds>";
      examples[0] = "15";
      examples[1] = "15,600,300";
      examples[2] = "0 600 1500 5";
      text =
          "Chooses a play for the player on turn as the play chooser does "
          "in a game. It uses a sim while the bag is large, the pre-endgame "
          "solver while it is small and the endgame solver once it is empty. "
          "How they search is up to the play chooser and its own settings, "
          "such as pcrlamc, as in autoplay; settings such as rlamc and sinfer "
          "do not count. Each search takes the "
          "given seconds, which may differ by the kind of search, or, given a "
          "clock of total_seconds with used_seconds used and an optional "
          "increment after each play, the time the chooser budgets from it. A "
          "stop ends the search with its best play so far.";
      break;
    case ARG_TOKEN_CHOOSE_CUBE:
    case ARG_TOKEN_CUBE_PLAYER:
    case ARG_TOKEN_P1_CUBE_PLAYER:
    case ARG_TOKEN_P2_CUBE_PLAYER:
    case ARG_TOKEN_CUBE_STYLES:
      add_cube_player_help_arg(arg_token, usages, examples, &text);
      break;
    case ARG_TOKEN_CHALLENGE_DECIDE:
      usages[0] = "<move>";
      usages[1] = "<move> <seconds>";
      usages[2] = "<move> 0 <used_seconds> <total_seconds> [<increment>]";
      examples[0] = "8D.QIS";
      examples[1] = "8D.QIS 5";
      examples[2] = "8D.QIS 0 600 1500 5";
      text = "Decides whether the player not on turn challenges the given "
             "play, as the play chooser would. It never challenges a "
             "play whose words are all valid, and challenges a phony only when "
             "the game is worth more to them with it taken off than with it "
             "kept. The move is in the period format (8D.QIS). They know only "
             "the play's tiles of the rack on turn. The "
             "decision takes at most the given seconds (5 by default) or, "
             "given the clock of the player not on turn, a part of the time "
             "they would have for their next play.";
      break;
    case ARG_TOKEN_AUTOPLAY:
      usages[0] = "<type1> <num_games>";
      usages[1] = "<type1>,<type2>,... <num_games>";
      examples[0] = "games 100";
      examples[1] = "games,winpct 1000";
      examples[2] = "leave,winpct 2000";
      text = "Runs the autoplay command with the specified recorder(s). If the "
             "game pairs option is set to true, autoplay will run <num_games> "
             "game pairs resulting in a total of 2 * <num_games> games. The "
             "positions recorder keeps every position played; "
             "divergentpositions, with game pairs, keeps only each pair's "
             "first divergence: both games' positions at the first turn the "
             "two games play different moves. The cubestyles recorder plays "
             "games without the doubling cube, and works out what each player "
             "of the cubestyles option would win from each other over them "
             "with a cube of the cube option's limit.";
      break;
    case ARG_TOKEN_CONTRIBUTE:
      text = contribute_help(usages, examples);
      break;
    case ARG_TOKEN_CONVERT:
      text = convert_help(usages, examples);
      break;
    case ARG_TOKEN_LEAVE_GEN:
      usages[0] = "<gen1_min_rack_target>,<gen1_min_rack_target>,... "
                  "[<games_before_force_draw>]";
      examples[0] = "100,200,500,1000,1000,1000 100000000";
      text =
          "Generates leaves for the current lexicon. The minimum rack targets "
          "specify the required minimum number of rack occurrences for all "
          "racks before the next generation can start. The games before force "
          "draw argument specifies the number of 'normal' games to play before "
          "rare racks are 'forced' to occur so that they reach the minimum. "
          "The "
          "example shows the currently recommended values. Emperical testing "
          "has "
          "show that there is little improvement after the 5th generation. The "
          "files produced by each generation are labeled *_gen_<gen_number>, "
          "so "
          "if the command is stopped early, reinvoke it with using leaves of "
          "the "
          "last generation, otherwise the leavegen command will start over at "
          "the first generation. It is recommended to use the autoplay command "
          "with game pairs to evaluate the resulting leaves. Depending on your "
          "hardware, this command could take days or weeks.";
      break;
    case ARG_TOKEN_CENSUS:
    case ARG_TOKEN_LEAVE_BLEND:
    case ARG_TOKEN_PEG_FIT:
    case ARG_TOKEN_INFERENCE_TEMPERATURE_FIT:
      text = census_leave_blend_or_peg_fit_help(token, usages, examples);
      break;
    case ARG_TOKEN_CREATE_DATA:
      usages[0] = "<type> <output_name> [<letter_distribution>]";
      examples[0] = "klv CSW50";
      examples[1] = "klv CSW50 english";
      text =
          "Creates a zeroed or empty data file of the specified type. If no "
          "letter distribution is specified, the current letter distribution "
          "is used. Currently, only the 'klv' type is supported.";
      break;
    case ARG_TOKEN_ANALYZE:
      usages[0] = "[<path_or_players>] [<player_list>]";
      examples[0] = "";
      examples[1] = "testdata/game.gcg";
      examples[2] = "testdata/";
      examples[3] = "Alice";
      examples[4] = "testdata/game.gcg Alice,Bob";
      text = "Analyzes each turn of a GCG game. A turn gets a static "
             "evaluation when -plies is 0, the pre-endgame solver when 1 to "
             "-apegmaxbag (1 by default) tiles are in the bag, the endgame "
             "solver when the bag is empty, and simulation otherwise. With 0 "
             "args, analyzes the currently "
             "loaded game. With 1 "
             "arg, the argument is interpreted as a directory, a GCG file, or "
             "a comma-delimited player name list for the current game. With 2 "
             "args, the first is a GCG file or directory and the second is a "
             "player name list. Results are written to <game>_report.txt.";
      break;
    case ARG_TOKEN_LOAD:
      usages[0] = "<source_identifier>";
      examples[0] = "54938";
      examples[1] = "https://cross-tables.com/annotated.php?u=54938";
      examples[2] = "XuoAntzD";
      examples[3] = "https://woogles.io/game/XuoAntzD";
      examples[4] =
          "https://www.cross-tables.com/annotated/selfgcg/556/anno55690.gcg";
      examples[5] = "testdata/gcgs/success_six_pass.gcg";
      examples[6] = "some_game.gcg";
      text =
          "Loads the game using the specified GCG. The source identifier can "
          "be a cross-tables ID or game URL, a woogles.io ID or game URL, a "
          "URL "
          "to the GCG file, or a local GCG file.";
      break;
    case ARG_TOKEN_NEW_GAME:
      usages[0] = "[<gcg_filename>]";
      examples[0] = "";
      examples[1] = "alice_vs_bob";
      examples[2] = "alice_vs_bob.gcg";
      text = "Starts a new game, resetting the previous game and game history. "
             "The GCG filename must be specified if fgrequired is enabled.";
      break;
    case ARG_TOKEN_EXPORT:
      usages[0] = "[<output_gcg_filename>]";
      examples[0] = "";
      examples[1] = "my_game";
      examples[2] = "other_game.gcg";
      text = "Saves the current game history to the specified GCG file. If no "
             "GCG file is specified, a default name will be used. If no '.gcg' "
             "extension is specified, it will be added to the filename "
             "automatically.";
      break;
    case ARG_TOKEN_COMMIT:
      usages[0] = "<move_index>";
      usages[1] = "<position> <tiles>";
      usages[2] = "ex <exchanged_tiles> [<rack_after_exchange>]";
      usages[3] = "pass";
      examples[0] = "2";
      examples[1] = "11d ANTIQuES";
      examples[2] = "ex ABC";
      examples[3] = "ex ABC HIJKLMN";
      examples[4] = "pass";
      text =
          "Commits the move to the game history. When committing an exchange, "
          "the rack after the exchange can be specified so that six passes "
          "can be correctly scored.";
      break;
    case ARG_TOKEN_CNOTE:
      usages[0] = "<move_index> <note>";
      usages[1] = "<position> <tiles> <note>";
      usages[2] = "ex <exchanged_tiles> <note>";
      usages[3] = "pass <note>";
      examples[0] = "2 should have played $1";
      examples[1] = "11d ANTIQuES should have played $1 instead of $3";
      examples[2] = "ex ABC should have passed";
      examples[3] = "pass should have played $1";
      text = "Commits the move and adds a note to it in a single command. The "
             "commit arguments are identical to the commit command (except the "
             "optional rack-after-exchange is not supported). The note follows "
             "the commit arguments and may use $N to interpolate the N-th move "
             "from the current move list by its 1-indexed position, or after "
             "an endgame, the first play of its N-th line.";
      break;
    case ARG_TOKEN_TOP_COMMIT:
      usages[0] = "[<rack>]";
      examples[0] = "";
      examples[1] = "RETINAS";
      text = "Commits the static best move if a rack is specified or no sim "
             "results are available. Otherwise, commits the best move by win "
             "percentage according to the sim results.";
      break;
    case ARG_TOKEN_CHALLENGE:
      usages[0] = "[<challenge_bonus_points>]";
      examples[0] = "";
      examples[1] = "7";
      text = "Challenges the previous play. A phony comes off the board, which "
             "ends the game if that is the sixth scoreless turn in a row. A "
             "valid play gets a challenge bonus, which can be added mid-game "
             "without truncating the game history. If no challenge bonus is "
             "specified, the current value will be used.";
      break;
    case ARG_TOKEN_UNCHALLENGE:
      usages[0] = "";
      text =
          "Removes the challenge bonus from the previous tile placement move. "
          "Challenges can be removed mid-game without truncating the game "
          "history.";
      break;
    case ARG_TOKEN_OVERTIME:
      usages[0] = "<player_nickname> <overtime_penalty>";
      examples[0] = "josh -5";
      examples[1] = "josh -9";
      text =
          "Adds an overtime penalty for the given player. Overtime penalties "
          "can only be applied after the game is over.";
      break;
    case ARG_TOKEN_DOUBLE:
      usages[0] = "";
      text = "Doubles the cube, for the player on turn, in a game with a "
             "doubling cube (see the cube option). The other player then "
             "accepts or declines. A double is not a turn: once it is "
             "accepted, the doubler still has to play. It gives up the right "
             "to challenge the previous play.";
      break;
    case ARG_TOKEN_ACCEPT:
      usages[0] = "";
      text = "Accepts a double. The game's stake doubles, and only the player "
             "who accepted may double next.";
      break;
    case ARG_TOKEN_DECLINE:
      usages[0] = "";
      text = "Declines a double, which ends the game. The doubler wins the "
             "stake it had before the double.";
      break;
    case ARG_TOKEN_SWITCH_NAMES:
      usages[0] = "";
      text = "Switches the names of the players.";
      break;
    case ARG_TOKEN_SHOW_GAME:
      usages[0] = "";
      text = "Shows the current game.";
      break;
    case ARG_TOKEN_SHOW_MOVES:
      usages[0] = "";
      usages[1] = "<number>";
      usages[2] = "<coord>";
      usages[3] = "<prefix>";
      usages[4] = "<coord> <prefix>";
      usages[5] = "-";
      usages[6] = "- <prefix>";
      examples[0] = "";
      examples[1] = "10";
      examples[2] = "D12";
      examples[3] = "4e";
      examples[4] = "MUZ";
      examples[5] = "8B MUZ";
      examples[6] = "-";
      examples[7] = "- TUV";
      text = "Shows the moves or the sim results if available. Optionally "
             "takes a max number of plays, a coordinate to show "
             "only moves at that square, or a word prefix to show only moves "
             "starting with those letters. A coordinate and prefix may be "
             "combined. Use '-' in place of coordinates to show only "
             "exchange and pass moves.";
      break;
    case ARG_TOKEN_SHOW_INFERENCE:
      usages[0] = "";
      text = "Shows the inference result.";
      break;
    case ARG_TOKEN_THREATS:
      usages[0] = "";
      usages[1] = "<number>";
      usages[2] = "<opponent_known_rack>";
      usages[3] = "<opponent_known_rack> <number>";
      usages[4] = "-";
      usages[5] = "- <number>";
      examples[0] = "";
      examples[1] = "70";
      examples[2] = "ABC";
      examples[3] = "ABC 10";
      examples[4] = "-";
      examples[5] = "- 50";
      text = "Shows the opponent's highest-scoring next plays from the unseen "
             "tiles. These are the tiles the player on turn cannot see, the "
             "opponent's rack and the bag, and a play uses at most a rack of "
             "them, blanks included. Only plays a rack holding the opponent's "
             "known tiles allows are shown. Those are the given rack, none "
             "for '-', or by default, as for simulate, the opponent's known "
             "rack from the game history. Shows -maxnumdplays threats, or the "
             "number given, up to 100, as shmoves shows moves but without the "
             "leave and equity columns. Supports only the classic game "
             "variant.";
      break;
    case ARG_TOKEN_SHOW_ENDGAME:
      usages[0] = "[<pv_index>]";
      text = "Shows the endgame solver result. If a PV index is given, "
             "displays only that PV line (1-indexed) in full move-by-move "
             "detail.";
      break;
    case ARG_TOKEN_SHOW_PEG:
      usages[0] = "";
      usages[1] = "<number>";
      usages[2] = "all";
      examples[0] = "";
      examples[1] = "20";
      examples[2] = "all";
      text =
          "Shows the PEG result as status shows a running PEG. That is a "
          "summary, then the ranking's first 10 rows and the solved plays "
          "ranked below them. Optionally takes how many rows to show first, or "
          "'all' for every play.";
      break;
    case ARG_TOKEN_SHOW_HEAT_MAP:
      usages[0] = "<play_index> [<ply> <type>]";
      examples[0] = "10";
      examples[1] = "10 a";
      examples[2] = "10 b";
      examples[3] = "10 1";
      examples[4] = "10 3 all";
      examples[5] = "10 3 a";
      examples[6] = "10 4 bingo";
      examples[7] = "10 4 b";
      text = "Shows the heat map for the given play, ply, and type. If no ply "
             "is given, a default of 1 will be used. If no type is given, a "
             "default of 'all' will be used. Heat maps are not recorded by "
             "default during the simulation. To enable heat maps, set the "
             "'useheatmap' option to true.";
      break;
    case ARG_TOKEN_NEXT:
      usages[0] = "";
      text = "Goes to the next move of the game if possible. Skips over "
             "challenge bonus events.";
      break;
    case ARG_TOKEN_PREVIOUS:
      usages[0] = "";
      text = "Goes to the previous move of the game if possible. Skips over "
             "challenge bonus events.";
      break;
    case ARG_TOKEN_GOTO:
      usages[0] = "<turn_number_or_end_or_start>";
      examples[0] = "1";
      examples[1] = "end";
      examples[2] = "start";
      text =
          "Goes to the game state after the specified turn number. Use 'start' "
          "and 'end' to go to the start and end of the game, respectively.";
      break;
    case ARG_TOKEN_NOTE:
      usages[0] = "<content_with_possible_whitespace>";
      examples[0] = "#knowledgesaddest";
      examples[1] = "this is a valid note with whitespace";
      examples[2] = "should have played $1 instead of $3";
      text = "Specifies the note for the most recently added move. If there is "
             "an existing note it will be overwritten. Use $N (e.g. $1, $2) to "
             "interpolate the N-th move from the current move list by its "
             "1-indexed position, or after an endgame, the first play of its "
             "N-th line.";
      break;
    case ARG_TOKEN_P1_NAME:
      usages[0] = "<player_name_with_possible_whitespace>";
      examples[0] = "Bob";
      examples[1] = "Bob Smith";
      text = "Specifies the name of the first player.";
      break;
    case ARG_TOKEN_P2_NAME:
      usages[0] = "<player_name_with_possible_whitespace>";
      examples[0] = "Bob";
      examples[1] = "Bob Smith";
      text = "Specifies the name of the second player.";
      break;
    case ARG_TOKEN_DATA_PATH:
      usages[0] = "<data_paths>";
      examples[0] = "./data";
      examples[1] = "./data:./testdata:./other_dir";
      text =
          "Designates the data file directories ordered by search precedence. "
          "Directories listed earlier are preferred when locating files. "
          "Directories are separated by ':', and on Windows by ';' too; "
          "there, a ':' after one letter at the start of a directory "
          "(C:\\data, "
          "\\\\?\\C:\\data) belongs to a drive, so separate directories "
          "named by one letter with ';'.";
      break;
    case ARG_TOKEN_BINGO_BONUS:
      usages[0] = "<bingo_bonus>";
      examples[0] = "50";
      examples[1] = "30";
      text = "Specifies the number of additional points plays receive when all "
             "tiles on the rack are played.";
      break;
    case ARG_TOKEN_CHALLENGE_BONUS:
      usages[0] = "<challenge_bonus>";
      examples[0] = "5";
      examples[1] = "10";
      text =
          "Specifies the number of additional points plays receive when they "
          "are unsuccessfully challenged.";
      break;
    case ARG_TOKEN_CUBE:
      usages[0] = "<limit>";
      examples[0] = "64";
      examples[1] = "0";
      text =
          "Plays new games with a doubling cube, as in backgammon. The limit "
          "is the most it can reach, a power of two; 0, the default, plays "
          "without a cube. The winner of a game gets as many points as the "
          "cube shows, and a tie is worth none. A game that has already "
          "started keeps the cube it has. Autoplay's games have the cube too, "
          "and its players double as the cubeplayer options say.";
      break;
    case ARG_TOKEN_GCG_SCORES:
      usages[0] = "<recorded_or_strict>";
      examples[0] = GCG_SCORES_RECORDED_STRING;
      examples[1] = GCG_SCORES_STRICT_STRING;
      text = "Specifies whether a GCG's misscored plays load as recorded or "
             "are refused. A misscored play's recorded score is not the one "
             "the board gives it. " GCG_SCORES_RECORDED_STRING
             " (the default) keeps the recorded score, as the players kept "
             "it: the totals follow from it, and the game remembers the "
             "board's score, which analysis judges the play "
             "by. " GCG_SCORES_STRICT_STRING " refuses the GCG.";
      break;
    case ARG_TOKEN_BOARD_LAYOUT:
      usages[0] = "<board_layout>";
      examples[0] = "standard15";
      examples[1] = "standard21";
      text = "Specifies the bonus square layout for the board.";
      break;
    case ARG_TOKEN_GAME_VARIANT:
      usages[0] = "<game_variant>";
      examples[0] = "classic";
      examples[1] = "wordsmog";
      examples[2] = "woadwage";
      text = "Specifies the game variant: classic, wordsmog or woadwage. In "
             "wordsmog, a word is played as any anagram of a word; in "
             "woadwage, a word may also be two words run together.";
      break;
    case ARG_TOKEN_LETTER_DISTRIBUTION:
      usages[0] = "<letter_distribution>";
      examples[0] = "english";
      examples[1] = "french";
      text = "Specifies the letter distribution.";
      break;
    case ARG_TOKEN_LEXICON:
      usages[0] = "<lexicon>";
      examples[0] = "CSW21";
      examples[1] = "NWL20";
      text = "Specifies the lexicon for both players, unless overridden by the "
             "'l1' or 'l2' options.";
      break;
    case ARG_TOKEN_USE_WMP:
      add_analyze_and_settings_help_arg(arg_token, usages, examples, &text);
      break;
    case ARG_TOKEN_LEAVES:
      usages[0] = "<leaves>";
      examples[0] = "CSW21";
      examples[1] = "TWL98";
      text = "Specifies the leaves for both players, unless overridden by the "
             "'k1' or 'k2' options.";
      break;
    case ARG_TOKEN_P1_LEXICON:
    case ARG_TOKEN_P2_LEXICON:
      usages[0] = "<lexicon>";
      examples[0] = "CSW21";
      examples[1] = "TWL98";
      text =
          "Specifies the lexicon for the given player. This can be used with "
          "the autoplay command to compare different lexicons.";
      break;
    case ARG_TOKEN_P1_USE_WMP:
    case ARG_TOKEN_P2_USE_WMP:
      usages[0] = "<auto_true_or_false>";
      examples[0] = "auto";
      examples[1] = "false";
      text = "Specifies whether to use word maps as opposed to KWGs when "
             "generating moves for the given player.";
      break;
    case ARG_TOKEN_P1_LEAVES:
    case ARG_TOKEN_P2_LEAVES:
      usages[0] = "<leaves>";
      examples[0] = "CSW21";
      examples[1] = "TWL98";
      text = "Specifies the leaves for the given player. This can be used "
             "with the autoplay command to compare different leaves.";
      break;
    case ARG_TOKEN_P1_MOVE_SORT_TYPE:
    case ARG_TOKEN_P2_MOVE_SORT_TYPE:
      usages[0] = "<sort_type>";
      examples[0] = "score";
      examples[1] = "equity";
      text = "Specifies how the generated moves for the given player should be "
             "sorted.";
      break;
    case ARG_TOKEN_P1_MOVE_RECORD_TYPE:
    case ARG_TOKEN_P2_MOVE_RECORD_TYPE:
      usages[0] = "<record_type>";
      examples[0] = "best";
      examples[1] = "equity";
      examples[2] = "all";
      text = "Specifies how the generated moves for the given player should be "
             "recorded. The 'best' record type will only record the best move "
             "according the the sort type and is the fastest to compute. This "
             "option is ideal for autoplay. The 'all' record type will record "
             "all moves. The 'equity' record type will record all moves with X "
             "equity of the best move, where X is specified by the 'mmargin' "
             "option.";
      break;
    case ARG_TOKEN_WIN_PCT:
      usages[0] = "<win_percentage>";
      examples[0] = "winpct_english";
      examples[1] = "default";
      text = "Specifies which win percentage table to use for simulations. "
             "Without it, or with default, the table is winpct_ followed by "
             "the letter distribution's name, e.g. winpct_french.";
      break;
    case ARG_TOKEN_PLIES:
      usages[0] = "<plies>";
      examples[0] = "2";
      examples[1] = "4";
      text = "Specifies the number of plies to use for simulations.";
      break;
    case ARG_TOKEN_SHPLIES:
      usages[0] = "<shplies>";
      examples[0] = "2";
      examples[1] = "4";
      text = "Specifies the number of plies to display when printing sim "
             "results.";
      break;
    case ARG_TOKEN_SHOW_BU:
      usages[0] = "<true_or_false>";
      examples[0] = "true";
      examples[1] = "false";
      text = "Specifies whether or not to display the blended utility (BU) "
             "column when printing sim results. BU is still omitted even "
             "when true if the sim was run with a zero spread weight, since "
             "it would be identical to Wp in that case.";
      break;
    case ARG_TOKEN_ENDGAME_PLIES:
      usages[0] = "<endgame_plies>";
      examples[0] = "4";
      examples[1] = "8";
      text = "Specifies the number of plies to use for solving endgames. "
             "Defaults to 6 for the endgame command and to 25, the end of the "
             "game, for analyze's endgame turns.";
      break;
    case ARG_TOKEN_ENDGAME_TOP_K:
      usages[0] = "<endgame_top_k>";
      examples[0] = "1";
      examples[1] = "5";
      text = "Number of top moves to return with full PVs from endgame solver.";
      break;
    case ARG_TOKEN_ENDGAME_TIME_LIMIT:
      usages[0] = "<time_limit_seconds>";
      text = "Specifies the time limit in seconds for the endgame solver. It "
             "applies to the endgame command and analyze's endgame turns. A "
             "value of 0 "
             "(the default) is unlimited.";
      break;
    case ARG_TOKEN_ENDGAME_BEST_REPLY:
      usages[0] = "<true/false>";
      examples[0] = "false";
      text = "Endgame solver shortcuts next to the leaves. true (default) = "
             "find the side to move's best play there without generating its "
             "whole move list, and search it first one ply above the leaves; "
             "false = generate every list. Applies to endgame and pre-endgame "
             "solves, including those of autoplay's -eplies1/-eplies2 "
             "players. The shortcuts break ties between equal-scoring greedy "
             "playout plays in a fixed order rather than generation order, "
             "so leaf values, and with them a solve's values, can differ "
             "slightly between the two settings.";
      break;
    case ARG_TOKEN_PEG_TIME_LIMIT:
    case ARG_TOKEN_PEG_PLIES:
    case ARG_TOKEN_PEG_TOP_K:
    case ARG_TOKEN_PEG_STRIDE:
    case ARG_TOKEN_PEG_NOPRUNE:
    case ARG_TOKEN_PEG_PESSIMISTIC:
    case ARG_TOKEN_PEG_SPREAD:
    case ARG_TOKEN_PEG_NESTED:
    case ARG_TOKEN_PEG_JSON:
    case ARG_TOKEN_PEG_OUTCOMES:
    case ARG_TOKEN_PEG_OUT_WIDTH:
    case ARG_TOKEN_PEG_OUT_LINES:
      add_peg_help_arg(arg_token, usages, examples, &text);
      break;
    case ARG_TOKEN_NUMBER_OF_PLAYS:
      usages[0] = "<number_of_plays>";
      examples[0] = "150";
      examples[1] = "300";
      text = "Specifies the number of plays generated, and so the plays a "
             "simulation considers. 300 by default.";
      break;
    case ARG_TOKEN_MAX_NUMBER_OF_DISPLAY_PLAYS:
      usages[0] = "<max_number_of_display_plays>";
      examples[0] = "15";
      examples[1] = "30";
      text = "Specifies the maximum number of plays to display.";
      break;
    case ARG_TOKEN_NUMBER_OF_SMALL_PLAYS:
      usages[0] = "<number_of_small_plays>";
      examples[0] = "15";
      examples[1] = "30";
      text = "Specifies the number of plays generated by the move generation "
             "command for endgames.";
      break;
    case ARG_TOKEN_MOVEGEN_LIMIT:
      usages[0] = "<movegens>";
      examples[0] = "1000000";
      examples[1] = "0";
      text = "Stops a command once it has generated moves this many times, "
             "counted across all its threads. This work budget, unlike a time "
             "limit, is the same on any machine. The command keeps what "
             "it has done and stops where it next checks for an interrupt, so "
             "it runs somewhat past the limit, never short of it. 0, the "
             "default, is no limit.";
      break;
    case ARG_TOKEN_MAX_ITERATIONS:
      usages[0] = "<max_iterations>";
      examples[0] = "100";
      examples[1] = "1000";
      text = "Specifies the maximum total iterations across all simulated "
             "plays to perform before stopping.";
      break;
    case ARG_TOKEN_INFERENCE_TEMP:
    case ARG_TOKEN_P1_INFERENCE_TEMP:
    case ARG_TOKEN_P2_INFERENCE_TEMP:
    case ARG_TOKEN_INFERENCE_TEMPERATURES:
    case ARG_TOKEN_P1_INFERENCE_TEMPERATURES:
    case ARG_TOKEN_P2_INFERENCE_TEMPERATURES:
    case ARG_TOKEN_INFERENCE_MARGIN:
    case ARG_TOKEN_INFERENCE_CARRY:
    case ARG_TOKEN_INFERENCE_CUBE:
    case ARG_TOKEN_P1_INFERENCE_CUBE:
    case ARG_TOKEN_P2_INFERENCE_CUBE:
    case ARG_TOKEN_INFERENCE_BELIEF:
    case ARG_TOKEN_INFERENCE_STEER:
    case ARG_TOKEN_INFERENCE_STEER_RACKS:
    case ARG_TOKEN_INFERENCE_STEER_ROLLOUTS:
    case ARG_TOKEN_INFERENCE_STEER_BAG:
    case ARG_TOKEN_P1_INFERENCE_MARGIN:
    case ARG_TOKEN_P2_INFERENCE_MARGIN:
      add_inference_help_arg(arg_token, usages, examples, &text);
      break;
    case ARG_TOKEN_MOVEGEN_MARGIN:
      usages[0] = "<movegen_equity_margin>";
      examples[0] = "1";
      examples[1] = "5.5";
      examples[2] = "10.0";
      text =
          "Specifies the maximum equity loss for a move that can be generated.";
      break;
    case ARG_TOKEN_USE_GAME_PAIRS:
      usages[0] = "<true_or_false>";
      examples[0] = "true";
      examples[1] = "false";
      text =
          "Specifies whether or not to use game pairs when running the "
          "autoplay command. Using game pairs reduces statistical noise in "
          "the autoplay results by playing games in pairs using the same "
          "seed, with player one going first in one game and player two going "
          "first in the other game. Since the games are deterministic for a "
          "given starting seed, if both players make the exact same decision "
          "for each corresponding play, the games will be identical. This "
          "does not hold when a player runs on a PlayChooser clock (-pc1 / "
          "-pc2): move choice then depends on how much search fits in the "
          "budget, so the paired games are no longer a controlled comparison "
          "over identical draws.";
      break;
    case ARG_TOKEN_USE_SMALL_PLAYS:
      usages[0] = "<true_or_false>";
      examples[0] = "true";
      examples[1] = "false";
      text =
          "Specifies whether or not to use the small move format for endgames.";
      break;
    case ARG_TOKEN_SIM_WITH_INFERENCE:
      usages[0] = "<true_or_false>";
      examples[0] = "true";
      examples[1] = "false";
      text = "Specifies whether or not to run and use the inference result "
             "when simulating.";
      break;
    case ARG_TOKEN_SIM_MARGIN_FORECAST:
      usages[0] = "<true_or_false>";
      examples[0] = "true";
      examples[1] = "false";
      text = "Specifies whether simulations project each nonterminal horizon's "
             "spread to the end of the game. The projection uses the win "
             "percentage table's expected swing for that bag and rack state. "
             "The projection feeds the equity and the spread term "
             "of the utility blend.";
      break;
    case ARG_TOKEN_SIM_TIME_LIMIT_INCLUDES_INFERENCE:
      usages[0] = "<true_or_false>";
      examples[0] = "true";
      examples[1] = "false";
      text = "Specifies whether a simulation's time limit counts the "
             "inference before it. When inference uses up the limit, the "
             "simulation still gets a moment, as after a LAMC search, and "
             "the inference's steering takes at most a quarter of the limit. "
             "Off by default: the time limit counts only the simulation, "
             "which starts once the inference is done.";
      break;
    case ARG_TOKEN_SIM_BAG_CYCLE:
      usages[0] = "<true_or_false>";
      examples[0] = "true";
      examples[1] = "false";
      text = "Specifies whether each simulation sample plays every rotation of "
             "its shuffled bag. Rotations go by the rack size until they wrap "
             "around, and their mean counts as one sample. Every unseen tile "
             "starts on the opponent's rack once per shuffle. Iterations and "
             "minimum iterations still count rollouts, and every play gets at "
             "least one cycle. On by default.";
      break;
    case ARG_TOKEN_SIM_CENSUS_ROLLOUT:
      usages[0] = "<auto_true_or_false>";
      examples[0] = "auto";
      examples[1] = "false";
      text = "Specifies whether a census of the position steers the "
             "rollouts' move generation. Before the rollouts, it scores "
             "every rack's best play in each anchor of the position and of "
             "each candidate's board; each rollout move generation then "
             "skips the anchors it knows to be worse. The moves are the "
             "same, found faster once the census is built, which takes "
             "time and memory, the most on an open board with a full bag: "
             "for English with 100 candidates, up to 15 seconds and 0.6 GB "
             "on 1 thread, and 3 seconds and 0.9 GB on 12. auto (the "
             "default for the command line program and the library) uses "
             "it for a sim when this machine has the memory for it (within "
             "a quarter of the physical memory, and what is available less "
             "1 GB), the rollouts the sim is likely to play (its iterations "
             "without a stopping condition, otherwise about 30,000, or its "
             "minimum iterations for each play if that is more, and no more "
             "than fit in its time limit) save more time "
             "than the build takes, the bag has "
             "tiles, the players share a lexicon and leaves in a classic "
             "game, and the rollouts go without PAT or with board-only PAT "
             "(see 'patrolloutfast'); the sim's Census line says whether it "
             "did. true uses it for every sim it can steer, and needs "
             "patrolloutfast set to true or patrollout to false; false never "
             "uses it. The build counts against the sim's time limit. It "
             "applies to the sim command and to autoplay's sims, "
             "where the games played at once share the memory and a player "
             "whose rollouts it cannot steer goes without it.";
      break;
    case ARG_TOKEN_USE_HEAT_MAP:
      usages[0] = "<true_or_false>";
      examples[0] = "true";
      examples[1] = "false";
      text = "Specifies whether or not to save heat map data "
             "when simulating. Heat maps may be memory intensive for many "
             "plays or plies.";
      break;
    case ARG_TOKEN_WRITE_BUFFER_SIZE:
      usages[0] = "<write_buffer_size>";
      examples[0] = "10000";
      examples[1] = "100000";
      text =
          "Specifies the size of the write buffer for the autoplay recorder.";
      break;
    case ARG_TOKEN_HUMAN_READABLE:
      usages[0] = "<true_or_false>";
      examples[0] = "true";
      examples[1] = "false";
      text = "Specifies whether or not to use a human readable move format for "
             "printing results.";
      break;
    case ARG_TOKEN_SHOW_MISTAKES:
      usages[0] = "<true_or_false>";
      examples[0] = "true";
      examples[1] = "false";
      text =
          "Specifies whether analyze grades each turn on Macondo's mistake "
          "scale. A turn is optimal under 0.25 win% lost, or a small (up to "
          "3), medium (up to 7) or large mistake; endgames go by spread lost "
          "(up to 7, up to 15, more, and large for a lost result), and a "
          "game decided with more than 7 tiles in the bag by equity lost (up "
          "to 15, up to 30, more). An optimal simulated play that simmed "
          "best though its plain static equity (score and leave, without "
          "PAT, the pool shift or pre-endgame adjustments) was 10 or 20 "
          "points behind the best is marked great (!) or brilliant (!!). Its "
          "output then includes the grade counts and the mistake index (MI: "
          "0.2, 0.5 and 1 a small, medium and large mistake). Off by "
          "default.";
      break;
    case ARG_TOKEN_ANALYZE_ENDGAME_SPREAD:
    case ARG_TOKEN_ANALYZE_PEG_MAX_BAG:
    case ARG_TOKEN_ANALYZE_RLAMC_MAX_BAG:
    case ARG_TOKEN_SETTINGS_VERSION:
      add_analyze_and_settings_help_arg(arg_token, usages, examples, &text);
      break;
    case ARG_TOKEN_RANDOM_SEED:
      usages[0] = "<random_seed>";
      examples[0] = "0";
      examples[1] = "42";
      text = "Specifies the random seed to use for any gameplay that uses RNG.";
      break;
    case ARG_TOKEN_NUMBER_OF_THREADS:
      usages[0] = "<number_of_threads>";
      examples[0] = "1";
      examples[1] = "4";
      text = "Specifies the number of threads to use when running commands. "
             "PEG uses this many pool threads, plus the calling thread.";
      break;
    case ARG_TOKEN_PRINT_INTERVAL:
      usages[0] = "<print_interval>";
      examples[0] = "100";
      examples[1] = "1000";
      text = "Specifies the iteration or game interval at which to print the "
             "current command status.";
      break;
    case ARG_TOKEN_EXEC_MODE:
      usages[0] = "<exec_mode>";
      examples[0] = "sync";
      examples[1] = "async";
      text =
          "Specifies the execution mode to use when running commands. Running "
          "in sync mode will block on the main thread until the command is "
          "complete. Running in async mode will run the command in the "
          "background allowing the user to query the status of the command or "
          "stop it at any time.";
      break;
    case ARG_TOKEN_TT_FRACTION_OF_MEM:
      usages[0] = "<fraction_of_mem>";
      examples[0] = "0.25";
      examples[1] = "0.5";
      text = "Specifies the fraction of memory to use for the transposition "
             "table.";
      break;
    case ARG_TOKEN_TIME_LIMIT:
      usages[0] = "<time_limit>";
      examples[0] = "10";
      examples[1] = "0.05";
      text = "Specifies the time limit in seconds for simulations. 60 by "
             "default, or 180 with rlamc on; 0 is unlimited. It bounds only "
             "simulations: the endgame "
             "and pre-endgame solvers have their own limits (-etlim, "
             "-pegtlim), and inference has none. Fractional values (e.g. 0.05 "
             "for 50 ms) are supported.";
      break;
    case ARG_TOKEN_SAMPLING_RULE:
      usages[0] = "<sampling_rule>";
      examples[0] = "rr";
      examples[1] = "tt";
      text = "Specifies the sampling rule to use when running simulations. The "
             "rr option implements a round robin where every play receives the "
             "same "
             "number of iterations. The tt option implements the Top Two "
             "sampling rule which attempts to minimize the number of total "
             "iterations needed to find the best move.";
      break;
    case ARG_TOKEN_THRESHOLD:
      usages[0] = "<threshold>";
      examples[0] = "gk16";
      examples[1] = "none";
      text =
          "Specifies the threshold to use when running simulations. The gk16 "
          "option implements the GK16 threshold which attempts to minimize the "
          "number of total iterations needed to find the best move. The none "
          "option will make the simulation run until it hits the max total "
          "iterations or time limit, unless the result is certain (see "
          "certainmargin) or only similar plays are left (see prunemargin).";
      break;
    case ARG_TOKEN_UTILITY_W_WINPCT:
      usages[0] = "<weight>";
      examples[0] = "1.0";
      examples[1] = "0.7";
      text = "Weight on win percentage in the BAI sample utility. The sample "
             "returned by each sim rollout is "
             "(uwin*wpct + uspread*spread_sigmoid) / (uwin + uspread), where "
             "spread_sigmoid = 1/(1+exp(-spread/uspreadscale)) is the "
             "logistic sigmoid of the rollout spread (strictly in (0, 1)). "
             "Default 1.0, blended with the default uspread of 0.5.";
      break;
    case ARG_TOKEN_UTILITY_W_SPREAD:
      usages[0] = "<weight>";
      examples[0] = "0.5";
      examples[1] = "0.3";
      text = "Weight on (normalized) spread in the BAI sample utility. Default "
             "0.5. With non-zero uspread the simmer favors plays with higher "
             "rollout spread in addition to higher win%; set -uspread 0 to "
             "restore the pure win% utility.";
      break;
    case ARG_TOKEN_UTILITY_SPREAD_SCALE:
      usages[0] = "<points>";
      examples[0] = "100.0";
      text = "Scale (in spread points) of the logistic sigmoid that maps "
             "rollout spread into [0, 1]. spread_sigmoid = "
             "1/(1+exp(-spread/uspreadscale)). Controls the slope of the "
             "sigmoid -- the derivative at spread=0 is 1/(4*uspreadscale). "
             "At spread = +/-uspreadscale the sigmoid is ~0.731 / ~0.269. "
             "Default 100.";
      break;
    case ARG_TOKEN_P1_UTILITY_W_WINPCT:
    case ARG_TOKEN_P2_UTILITY_W_WINPCT:
    case ARG_TOKEN_P1_UTILITY_W_SPREAD:
    case ARG_TOKEN_P2_UTILITY_W_SPREAD:
    case ARG_TOKEN_P1_UTILITY_SPREAD_SCALE:
    case ARG_TOKEN_P2_UTILITY_SPREAD_SCALE:
      usages[0] = "<value>";
      examples[0] = "1.0";
      text = "Per-player override of -uwin / -uspread / -uspreadscale. If "
             "specified, takes precedence over the global setting for the "
             "matching player. Used by autoplay with -gp true to compare "
             "different utility blends head-to-head.";
      break;
    case ARG_TOKEN_PRINT_BOARDS:
      usages[0] = "<true_or_false>";
      examples[0] = "true";
      examples[1] = "false";
      text = "Specifies whether or not to print the boards for each play.";
      break;
    case ARG_TOKEN_BOARD_COLOR:
      usages[0] = "<board_color>";
      examples[0] = "none";
      examples[1] = "ansi";
      examples[2] = "xterm";
      examples[3] = "truecolor";
      text = "Specifies the color of the board.";
      break;
    case ARG_TOKEN_BOARD_TILE_GLYPHS:
      usages[0] = "<board_tile_glyphs>";
      examples[0] = "primary";
      examples[1] = "alt";
      text = "Specifies the glyphs to use for the board tiles.";
      break;
    case ARG_TOKEN_BOARD_BORDER:
      usages[0] = "<board_border>";
      examples[0] = "ascii";
      examples[1] = "box";
      text = "Specifies the border type to use for the board.";
      break;
    case ARG_TOKEN_BOARD_COLUMN_LABEL:
      usages[0] = "<board_column_label>";
      examples[0] = "ascii";
      examples[1] = "fullwidth";
      text = "Specifies the column label type to use for the board.";
      break;
    case ARG_TOKEN_ON_TURN_MARKER:
      usages[0] = "<on_turn_marker>";
      examples[0] = "ascii";
      examples[1] = "arrowhead";
      text = "Specifies the marker to use for the current player.";
      break;
    case ARG_TOKEN_ON_TURN_COLOR:
      usages[0] = "<on_turn_color>";
      examples[0] = "none";
      examples[1] = "green";
      text = "Specifies the color of the marker for the current player.";
      break;
    case ARG_TOKEN_ON_TURN_SCORE_STYLE:
      usages[0] = "<on_turn_score_style>";
      examples[0] = "normal";
      examples[1] = "bold";
      text = "Specifies the style of the score for the current player.";
      break;
    case ARG_TOKEN_PRETTY:
      usages[0] = "<true_or_false>";
      examples[0] = "true";
      examples[1] = "false";
      text =
          "Specifies whether or not to use a preset collection of options to "
          "pretty print the board.";
      break;
    case ARG_TOKEN_PRINT_ON_FINISH:
      usages[0] = "<true_or_false>";
      examples[0] = "true";
      examples[1] = "false";
      text = "Specifies whether or not to print a finished message when a "
             "command completes execution.";
      break;
    case ARG_TOKEN_SHOW_GAME_WITH_MOVES:
      usages[0] = "<true_or_false>";
      examples[0] = "true";
      examples[1] = "false";
      text = "Specifies whether to display the game board to the right of "
             "moves or simulation results.";
      break;
    case ARG_TOKEN_SHOW_PROMPT:
      usages[0] = "<true_or_false>";
      examples[0] = "true";
      examples[1] = "false";
      text = "Specifies whether or not to show the '" MAGPIE_PROMPT "' prompt.";
      break;
    case ARG_TOKEN_SAVE_SETTINGS:
      usages[0] = "<true_or_false>";
      examples[0] = "true";
      examples[1] = "false";
      text = "Specifies whether or not to save settings to settings.txt "
             "after every command. It is true by default. Only the settings "
             "that hold for a whole game are saved: the lexica, leaves, "
             "letter distribution, board, bonuses and the display settings. "
             "Settings that a command or an analysis tunes, such as plies, "
             "endgame plies, iterations and threads, are never saved. The "
             "saved settings are loaded on a startup that does not set this "
             "to false; a saved setting that is unknown or fails to load is "
             "skipped with a warning.";
      break;
    case ARG_TOKEN_AUTOSAVE_GCG:
      usages[0] = "<true_or_false>";
      examples[0] = "true";
      examples[1] = "false";
      text = "Specifies whether or not to automatically save the game history "
             "as a GCG after every change.";
      break;
    case ARG_TOKEN_FG_REQUIRED:
      usages[0] = "<true_or_false>";
      examples[0] = "true";
      examples[1] = "false";
      text = "Specifies whether or not a filename is required for the newgame "
             "command.";
      break;
    case ARG_TOKEN_P1_SIM_PLIES:
    case ARG_TOKEN_P2_SIM_PLIES:
      usages[0] = "<plies>";
      text = "Specifies the number of plies to simulate for player 1 or 2 "
             "during autoplay. A value of 0 (the default) uses static equity.";
      break;
    case ARG_TOKEN_P1_NUM_PLAYS:
    case ARG_TOKEN_P2_NUM_PLAYS:
      usages[0] = "<num_plays>";
      text = "Specifies the number of top plays to evaluate during simulation "
             "for player 1 or 2 during autoplay.";
      break;
    case ARG_TOKEN_P1_MAX_ITERATIONS:
    case ARG_TOKEN_P2_MAX_ITERATIONS:
      usages[0] = "<max_iterations>";
      text = "Specifies the maximum number of simulation iterations for player "
             "1 or 2 during autoplay.";
      break;
    case ARG_TOKEN_P1_MIN_PLAY_ITERATIONS:
    case ARG_TOKEN_P2_MIN_PLAY_ITERATIONS:
      usages[0] = "<min_play_iterations>";
      text = "Specifies the minimum number of iterations per play for player "
             "1 or 2 during autoplay simulation.";
      break;
    case ARG_TOKEN_P1_SIM_WITH_INFERENCE:
    case ARG_TOKEN_P2_SIM_WITH_INFERENCE:
      usages[0] = "<true_or_false>";
      text = "Specifies whether to use inference during simulation for player "
             "1 or 2 during autoplay.";
      break;
    case ARG_TOKEN_P1_SIM_MARGIN_FORECAST:
    case ARG_TOKEN_P2_SIM_MARGIN_FORECAST:
      usages[0] = "<true_or_false>";
      text = "Specifies whether simulation projects the final margin (see "
             "smargin) for player 1 or 2 in autoplay.";
      break;
    case ARG_TOKEN_MOVE_BUDGET:
    case ARG_TOKEN_P1_MOVE_BUDGET:
    case ARG_TOKEN_P2_MOVE_BUDGET:
      usages[0] = "<movegens>";
      examples[0] = "50000";
      examples[1] = "0";
      text = "Specifies the move generations a player may spend choosing one "
             "move. That covers its inference, simulation and solving together "
             "(movebudget for both players, mb1 or mb2 for one). When it is "
             "spent the player plays its best move so far, even short of the "
             "simulation's minimum iterations. Unlike a time limit, a budget "
             "is the same work on any machine; it does not make games repeat "
             "exactly on several threads, and a move may run a little past "
             "it. A PlayChooser without a clock (pc1 or pc2 0) then has no "
             "time limit either. 0, the default, is no budget.";
      break;
    case ARG_TOKEN_STOP_COND_PCT:
    case ARG_TOKEN_P1_STOP_COND_PCT:
    case ARG_TOKEN_P2_STOP_COND_PCT:
    case ARG_TOKEN_MIN_PLAY_ITERATIONS:
    case ARG_TOKEN_CUTOFF:
    case ARG_TOKEN_CERTAIN_MARGIN:
    case ARG_TOKEN_P1_CERTAIN_MARGIN:
    case ARG_TOKEN_P2_CERTAIN_MARGIN:
    case ARG_TOKEN_PRUNE_MARGIN:
    case ARG_TOKEN_P1_PRUNE_MARGIN:
    case ARG_TOKEN_P2_PRUNE_MARGIN:
    case ARG_TOKEN_PRUNE_SAMPLES:
    case ARG_TOKEN_P1_PRUNE_SAMPLES:
    case ARG_TOKEN_P2_PRUNE_SAMPLES:
      add_sim_stop_help_arg(arg_token, usages, examples, &text);
      break;
    case ARG_TOKEN_BOOK:
    case ARG_TOKEN_P1_BOOK:
    case ARG_TOKEN_P2_BOOK:
    case ARG_TOKEN_OPENING_BOOK:
    case ARG_TOKEN_SIM_USE_BOOK:
      add_book_help_arg(arg_token, usages, examples, &text);
      break;
    case ARG_TOKEN_P1_SIM_BAG_CYCLE:
    case ARG_TOKEN_P2_SIM_BAG_CYCLE:
      usages[0] = "<true_or_false>";
      text = "Specifies whether simulation cycles each sample's bag (see "
             "sbagcycle) for player 1 or 2 in autoplay.";
      break;
    case ARG_TOKEN_P1_TIME_LIMIT:
    case ARG_TOKEN_P2_TIME_LIMIT:
      usages[0] = "<time_limit_seconds>";
      text = "Specifies the time limit in seconds for simulation for player "
             "1 or 2 during autoplay. Fractional values supported.";
      break;
    case ARG_TOKEN_P1_PLAY_CHOOSER_TIME:
    case ARG_TOKEN_P2_PLAY_CHOOSER_TIME:
      usages[0] = "<milliseconds>";
      examples[0] = "30000";
      examples[1] = "-1";
      text = "Enables PlayChooser for player 1 or 2 during autoplay. The value "
             "is that player's total per-game clock in milliseconds. -1 "
             "disables PlayChooser for the player (the default); 0 enables "
             "it without a clock. A clocked player's games are not "
             "reproducible from the seed: how much search fits in the budget "
             "varies with machine load, thread count, and build, so move "
             "choice and the overtime penalty vary between runs of the same "
             "seed. Read the aggregate results (win%, spread, penalty "
             "points), which are meaningful across enough games; individual "
             "games are not intended to replay identically. How much search "
             "the clock buys also depends on -mtmode: pgp (the default) "
             "gives each concurrent game's chooser one thread, while igp "
             "plays one game at a time and gives that chooser every thread. "
             "Compare timed runs only against runs with the same -mtmode and "
             "-threads.";
      break;
#define PLAY_CHOOSER_SETTING_CASES(token, name, kind, least, most)             \
  case ARG_TOKEN_##token:                                                      \
  case ARG_TOKEN_P1_##token:                                                   \
  case ARG_TOKEN_P2_##token:
      PLAY_CHOOSER_SETTINGS(PLAY_CHOOSER_SETTING_CASES)
      add_play_chooser_setting_help_arg(arg_token, usages, examples, &text);
      break;
    case ARG_TOKEN_OVERTIME_PENALTY_POINTS:
      usages[0] = "<points>";
      examples[0] = "10";
      examples[1] = "1";
      text = "Points deducted for each started overtime period in timed "
             "PlayChooser autoplay. Defaults to 10.";
      break;
    case ARG_TOKEN_OVERTIME_PERIOD:
      usages[0] = "<milliseconds>";
      examples[0] = "60000";
      examples[1] = "1000";
      text = "Length in milliseconds of each started overtime penalty "
             "period. Defaults to 60000 (one minute); use 1000 with "
             "-otpenalty 1 for one point per started second.";
      break;
    case ARG_TOKEN_P1_THRESHOLD:
    case ARG_TOKEN_P2_THRESHOLD:
      usages[0] = "<threshold>";
      text = "Specifies the BAI threshold for simulation for player 1 or 2 "
             "during autoplay.";
      break;
    case ARG_TOKEN_P1_SAMPLING_RULE:
    case ARG_TOKEN_P2_SAMPLING_RULE:
      usages[0] = "<sampling_rule>";
      text = "Specifies the BAI sampling rule for simulation for player 1 or 2 "
             "during autoplay.";
      break;
    case ARG_TOKEN_P1_ENDGAME_PLIES:
    case ARG_TOKEN_P2_ENDGAME_PLIES:
    case ARG_TOKEN_P1_PEG_MAX_BAG:
    case ARG_TOKEN_P2_PEG_MAX_BAG:
    case ARG_TOKEN_P1_PEG_TOP_K:
    case ARG_TOKEN_P2_PEG_TOP_K:
    case ARG_TOKEN_P1_PEG_STRIDE:
    case ARG_TOKEN_P2_PEG_STRIDE:
    case ARG_TOKEN_P1_PEG_PESSIMISTIC:
    case ARG_TOKEN_P2_PEG_PESSIMISTIC:
    case ARG_TOKEN_P1_PEG_NESTED:
    case ARG_TOKEN_P2_PEG_NESTED:
    case ARG_TOKEN_PEG_NESTED_CAND_CAPS:
    case ARG_TOKEN_PEG_NESTED_DEPTH:
    case ARG_TOKEN_PEG_NESTED_STRIDES:
    case ARG_TOKEN_PEG_ADJUST:
    case ARG_TOKEN_P1_PEG_ADJUST:
    case ARG_TOKEN_P2_PEG_ADJUST:
    case ARG_TOKEN_POOL_SHIFT:
    case ARG_TOKEN_P1_POOL_SHIFT:
    case ARG_TOKEN_P2_POOL_SHIFT:
    case ARG_TOKEN_LAMC:
    case ARG_TOKEN_LAMC_POOL:
    case ARG_TOKEN_LAMC_KEEP:
    case ARG_TOKEN_LAMC_SEED_PLAYS:
    case ARG_TOKEN_LAMC_SHALLOW:
    case ARG_TOKEN_LAMC_ROUNDS:
    case ARG_TOKEN_LAMC_STABLE:
    case ARG_TOKEN_LAMC_EXPLORE:
    case ARG_TOKEN_LAMC_UNIVERSE:
    case ARG_TOKEN_LAMC_EVALUATED:
    case ARG_TOKEN_LAMC_FINALISTS:
    case ARG_TOKEN_LAMC_FEATURES:
    case ARG_TOKEN_LAMC_LENGTH:
    case ARG_TOKEN_LAMC_BETA:
    case ARG_TOKEN_LAMC_MAX_BAG:
    case ARG_TOKEN_LAMC_STATIC_FINALISTS:
    case ARG_TOKEN_LAMC_REFINE:
    case ARG_TOKEN_LAMC_TWINS:
    case ARG_TOKEN_P1_LAMC:
    case ARG_TOKEN_P2_LAMC:
    case ARG_TOKEN_RLAMC:
    case ARG_TOKEN_P1_RLAMC:
    case ARG_TOKEN_P2_RLAMC:
    case ARG_TOKEN_RLAMC_DEPTH:
    case ARG_TOKEN_RLAMC_PLIES:
    case ARG_TOKEN_RLAMC_PEG:
    case ARG_TOKEN_RLAMC_CACHE:
    case ARG_TOKEN_RLAMC_SAMPLES:
    case ARG_TOKEN_RLAMC_HORIZON:
    case ARG_TOKEN_RLAMC_FINISH:
    case ARG_TOKEN_RLAMC_POOL:
    case ARG_TOKEN_RLAMC_ROUNDS:
    case ARG_TOKEN_RLAMC_BINGO:
    case ARG_TOKEN_RLAMC_BINGO_BAG:
    case ARG_TOKEN_RLAMC_SPLITS:
    case ARG_TOKEN_RLAMC_SEARCH:
    case ARG_TOKEN_RLAMC_K:
    case ARG_TOKEN_RLAMC_MARGIN:
    case ARG_TOKEN_P1_SIM_FINISH:
    case ARG_TOKEN_P2_SIM_FINISH:
    case ARG_TOKEN_SIM_FINISH:
    case ARG_TOKEN_AUTOPLAY_STATIC_BAG:
      add_player_solver_help_arg(arg_token, usages, examples, &text);
      break;
    case ARG_TOKEN_MULTI_THREADING_MODE:
      usages[0] = "<mode>";
      examples[0] = MULTI_THREADING_MODE_PER_GAME_PARALLELISM_STRING;
      examples[1] = MULTI_THREADING_MODE_INTRA_GAME_PARALLELISM_STRING;
      text = "Specifies the multi-threading mode for autoplay with "
             "simulation. " MULTI_THREADING_MODE_PER_GAME_PARALLELISM_STRING
             " runs N games in parallel "
             "(default). " MULTI_THREADING_MODE_INTRA_GAME_PARALLELISM_STRING
             " runs one game at a time using all threads for simulation. "
             "igp only applies when at least one player sims or uses a play "
             "chooser; autoplay with two static players always runs N games "
             "in parallel, whichever mode is set.";
      break;
    case ARG_TOKEN_VERSION:
      usages[0] = "";
      text = "Prints the version of the magpie executable.";
      break;
    case ARG_TOKEN_DATA:
      usages[0] = "fetch [<base_url>]";
      usages[1] = "fetch book [<name>]";
      examples[0] = "fetch";
      examples[1] = "fetch book CSW24";
      examples[2] = "fetch -release data-20260925";
      text = "Downloads MAGPIE-DATA's latest data release into the first data "
             "path. It holds lexica, leaves, layouts, letter distributions "
             "and win percentages, about 450 MB, and new editions of lexica "
             "arrive in it with no new MAGPIE: run it again to get them. The "
             "release's manifest gives the download's SHA-256, which it is "
             "checked against before anything is unpacked. Does nothing if "
             "that release is already there. -release <tag> fetches that "
             "release instead of the latest, and <base_url> the release whose "
             "manifest.json is at that address. 'fetch book' downloads the "
             "opening book <name> (a lexicon, such as CSW24), or every "
             "opening book without one, into books/ in the first data path, "
             "as download_data.sh --book does: they are too big for the data "
             "set (CSW24's is a 632 MB download and 1.3 GB on disk). Each is "
             "checked against the SHA-256 the manifest gives it, and a book "
             "that is already that one is left alone.";
      break;
    case ARG_TOKEN_DATA_RELEASE:
      usages[0] = "<tag>";
      examples[0] = "data-20260925";
      text = "The MAGPIE-DATA release 'data fetch' downloads, in place of the "
             "latest.";
      break;
    case ARG_TOKEN_BUILDERS:
      usages[0] = "";
      text = "Prints, as JSON, this binary's builder versions and "
             "instruction-set target. The builders derive one data file from "
             "another (wordmap, KLV). A "
             "derived file's bytes are only comparable between two builds "
             "that agree on these.";
      break;
    case NUMBER_OF_ARG_TOKENS:
      log_fatal("encountered invalid arg token in help command");
      break;
    }
  }
  entry->text = text;
  entry->name = name;
  entry->short_name = shortest_unambiguous_name;
}

// The length of the entry's first sentence, which is all a list shows of it.
// A dot inside a word, as in settings.txt or 0.5, does not end the sentence.
static int help_entry_summary_length(const HelpEntry *entry) {
  const char *text = entry->text;
  for (const char *dot = strchr(text, '.'); dot; dot = strchr(dot + 1, '.')) {
    if (dot[1] == ' ' || dot[1] == '\0') {
      return (int)(dot - text + 1);
    }
  }
  return (int)strlen(text);
}

// A command's line in the index.
static void add_help_entry_row(const HelpEntry *entry, StringBuilder *sb) {
  StringBuilder *names_sb = string_builder_create();
  add_help_names(names_sb, entry->prefix, entry->short_name, entry->name, ", ");
  string_builder_add_formatted_string(
      sb, "  %-*s  %.*s\n", HELP_COMMAND_NAME_WIDTH,
      string_builder_peek(names_sb), help_entry_summary_length(entry),
      entry->text);
  string_builder_destroy(names_sb);
}

static void add_help_entry_details(const HelpEntry *entry, StringBuilder *sb) {
  add_help_names(sb, entry->prefix, entry->short_name, entry->name, ", ");

  string_builder_add_formatted_string(sb, "\n\n%*sUsage:\n\n", HELP_INDENT, "");

  int usages_index = 0;
  while (entry->usages[usages_index]) {
    string_builder_add_formatted_string(sb, "%*s%s%s %s\n", HELP_INDENT + 2, "",
                                        entry->prefix, entry->name,
                                        entry->usages[usages_index]);
    usages_index++;
  }

  if (entry->examples[0]) {
    string_builder_add_formatted_string(sb, "\n%*sExamples:\n\n", HELP_INDENT,
                                        "");
    int example_index = 0;
    while (entry->examples[example_index]) {
      string_builder_add_formatted_string(sb, "%*s%s%s %s\n", HELP_INDENT + 2,
                                          "", entry->prefix, entry->name,
                                          entry->examples[example_index]);
      example_index++;
    }
  }

  string_builder_add_formatted_string(sb, "\n%*s%s\n\n", HELP_INDENT, "",
                                      entry->text);
}

void config_add_help_summary(const Config *config, arg_token_t arg_token,
                             StringBuilder *sb) {
  HelpEntry entry = {0};
  help_entry_fill(config, arg_token, false, &entry);
  string_builder_add_formatted_string(
      sb, "%.*s", help_entry_summary_length(&entry), entry.text);
}

static void add_help_arg_to_string_builder(const Config *config, int token,
                                           StringBuilder *sb,
                                           const bool is_async_command) {
  HelpEntry entry = {0};
  help_entry_fill(config, token, is_async_command, &entry);
  add_help_entry_details(&entry, sb);
}

// The async command the help argument names, which is any prefix of the
// command's name from its short name on, or NUMBER_OF_ASYNC_COMMAND_TOKENS.
// The async shgame is not looked up: help gives the shgame command for it.
static async_token_t get_help_async_token(const char *help_arg) {
  if (has_prefix(ASYNC_STOP_COMMAND_STRING_SHORT, help_arg) &&
      has_prefix(help_arg, ASYNC_STOP_COMMAND_STRING)) {
    return ASYNC_STOP_COMMAND_TOKEN;
  }
  if (has_prefix(ASYNC_STATUS_COMMAND_STRING_SHORT, help_arg) &&
      has_prefix(help_arg, ASYNC_STATUS_COMMAND_STRING)) {
    return ASYNC_STATUS_COMMAND_TOKEN;
  }
  return NUMBER_OF_ASYNC_COMMAND_TOKENS;
}

// An option row's names as they are typed, and its summary, which is the first
// form's.
static void add_help_option_row(const Config *config, const HelpOptionRow *row,
                                const int indent, StringBuilder *names_sb,
                                StringBuilder *sb) {
  const arg_token_t forms[] = {row->both_players, row->player_one,
                               row->player_two};
  const size_t num_forms = sizeof(forms) / sizeof(forms[0]);
  arg_token_t first_form = NUMBER_OF_ARG_TOKENS;
  string_builder_clear(names_sb);
  for (size_t form_idx = 0; form_idx < num_forms; form_idx++) {
    if (forms[form_idx] == NUMBER_OF_ARG_TOKENS) {
      continue;
    }
    string_builder_add_formatted_string(
        names_sb, "%s-%s", first_form == NUMBER_OF_ARG_TOKENS ? "" : ", ",
        config_get_parg(config, forms[form_idx])->name);
    if (first_form == NUMBER_OF_ARG_TOKENS) {
      first_form = forms[form_idx];
    }
  }
  const char *names = string_builder_peek(names_sb);
  if (string_builder_length(names_sb) > HELP_OPTION_NAME_WIDTH) {
    string_builder_add_formatted_string(sb, "%*s%s\n%*s", indent, "", names,
                                        indent + HELP_OPTION_NAME_WIDTH + 2,
                                        "");
  } else {
    string_builder_add_formatted_string(sb, "%*s%-*s  ", indent, "",
                                        HELP_OPTION_NAME_WIDTH, names);
  }
  config_add_help_summary(config, first_form, sb);
  string_builder_add_char(sb, '\n');
}

static void add_help_option_group(const Config *config,
                                  const help_option_group_t group_id,
                                  const int indent, StringBuilder *sb) {
  const HelpOptionGroup *group = help_table_get_option_group(group_id);
  string_builder_add_formatted_string(sb, "%*s%s\n\n", indent, "",
                                      group->title);
  StringBuilder *names_sb = string_builder_create();
  for (int row_idx = 0; row_idx < group->num_rows; row_idx++) {
    add_help_option_row(config, &group->rows[row_idx], indent + 2, names_sb,
                        sb);
  }
  string_builder_destroy(names_sb);
  string_builder_add_char(sb, '\n');
}

// The options the help for a command lists, then where to find the rest of the
// options it uses.
static void add_help_command_groups(const Config *config,
                                    const arg_token_t command,
                                    StringBuilder *sb) {
  bool has_pointers = false;
  for (int group_idx = 0; group_idx < NUMBER_OF_HELP_OPTION_GROUPS;
       group_idx++) {
    if (help_table_command_lists_group(command, group_idx)) {
      add_help_option_group(config, group_idx, HELP_INDENT, sb);
    }
    has_pointers =
        has_pointers || help_table_command_points_to_group(command, group_idx);
  }
  if (!has_pointers) {
    return;
  }
  string_builder_add_formatted_string(sb, "%*sAlso uses\n\n", HELP_INDENT, "");
  for (int group_idx = 0; group_idx < NUMBER_OF_HELP_OPTION_GROUPS;
       group_idx++) {
    if (help_table_command_points_to_group(command, group_idx)) {
      const HelpOptionGroup *group = help_table_get_option_group(group_idx);
      string_builder_add_formatted_string(
          sb, "%*s%-*s  help %s\n", HELP_INDENT + 2, "", HELP_OPTION_NAME_WIDTH,
          group->title, group->help_subject);
    }
  }
  string_builder_add_char(sb, '\n');
}

// The commands that use an option, or for a shared option where to find the
// others like it.
static void add_help_option_commands(const Config *config,
                                     const arg_token_t option,
                                     StringBuilder *sb) {
  const help_option_group_t group_id = help_table_find_option_group(option);
  const HelpOptionGroup *group = help_table_get_option_group(group_id);
  if (group->is_shared) {
    string_builder_add_formatted_string(sb, "%*s%s: help %s\n\n", HELP_INDENT,
                                        "", group->title, group->help_subject);
    return;
  }
  string_builder_add_formatted_string(sb, "%*sUsed by:", HELP_INDENT, "");
  const char *separator = " ";
  const int num_sections = help_table_get_num_command_sections();
  for (int section_idx = 0; section_idx < num_sections; section_idx++) {
    const HelpCommandSection *section =
        help_table_get_command_section(section_idx);
    for (int command_idx = 0; command_idx < section->num_commands;
         command_idx++) {
      const arg_token_t command = section->commands[command_idx];
      // setoptions sets every option without using any of them.
      if (command != ARG_TOKEN_SET &&
          (help_table_command_lists_group(command, group_id) ||
           help_table_command_points_to_group(command, group_id))) {
        string_builder_add_formatted_string(
            sb, "%s%s", separator, config_get_parg(config, command)->name);
        separator = ", ";
      }
    }
  }
  string_builder_add_string(sb, "\n\n");
}

// Adds the option list a topic names, and returns whether it names one.
static bool add_help_topic(const Config *config, const char *help_arg,
                           StringBuilder *sb) {
  const bool wants_all_options =
      strings_equal(help_arg, HELP_TOPIC_ALL_OPTIONS);
  bool is_topic = wants_all_options;
  for (int group_idx = 0; group_idx < NUMBER_OF_HELP_OPTION_GROUPS;
       group_idx++) {
    const HelpOptionGroup *group = help_table_get_option_group(group_idx);
    if (wants_all_options ||
        (group->is_shared && strings_equal(help_arg, group->help_subject))) {
      add_help_option_group(config, group_idx, 0, sb);
      is_topic = true;
    }
  }
  return is_topic;
}

// Adds the help for what the help command was given.
// help_prefers_command is false for a subject typed with an option's dash,
// which asks about an option rather than a command.
static void add_help_subject(Config *config, const char *help_arg,
                             const bool help_prefers_command, StringBuilder *sb,
                             ErrorStack *error_stack) {
  const async_token_t async_token = get_help_async_token(help_arg);
  if (async_token != NUMBER_OF_ASYNC_COMMAND_TOKENS) {
    add_help_arg_to_string_builder(config, async_token, sb, true);
    return;
  }
  if (add_help_topic(config, help_arg, sb)) {
    return;
  }
  const arg_token_t arg_token = get_token_from_string(
      config, help_arg, help_prefers_command, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  add_help_arg_to_string_builder(config, arg_token, sb, false);
  if (config_get_parg(config, arg_token)->is_command) {
    add_help_command_groups(config, arg_token, sb);
  } else {
    add_help_option_commands(config, arg_token, sb);
  }
}

static void add_help_index_row(const Config *config, const int token,
                               const bool is_async_command, StringBuilder *sb) {
  HelpEntry entry = {0};
  help_entry_fill(config, token, is_async_command, &entry);
  add_help_entry_row(&entry, sb);
}

// Adds what the help command prints when it is given nothing.
static void add_help_index(const Config *config, StringBuilder *sb) {
  string_builder_add_string(sb, "Commands by task. Use 'help <command>' for a "
                                "command's usage and options.\n\n");
  const int num_sections = help_table_get_num_command_sections();
  for (int section_idx = 0; section_idx < num_sections; section_idx++) {
    const HelpCommandSection *section =
        help_table_get_command_section(section_idx);
    string_builder_add_formatted_string(sb, "%s\n\n", section->title);
    for (int command_idx = 0; command_idx < section->num_commands;
         command_idx++) {
      add_help_index_row(config, section->commands[command_idx], false, sb);
    }
    string_builder_add_char(sb, '\n');
  }
  string_builder_add_string(sb, "While a command runs\n\n");
  add_help_index_row(config, ASYNC_SHOW_GAME_COMMAND_TOKEN, true, sb);
  add_help_index_row(config, ASYNC_STATUS_COMMAND_TOKEN, true, sb);
  add_help_index_row(config, ASYNC_STOP_COMMAND_TOKEN, true, sb);
  string_builder_add_string(sb, "\nOptions\n\n");
  string_builder_add_formatted_string(sb, "  %-*s  Every option.\n",
                                      HELP_COMMAND_NAME_WIDTH,
                                      "help " HELP_TOPIC_ALL_OPTIONS);
  for (int group_idx = 0; group_idx < NUMBER_OF_HELP_OPTION_GROUPS;
       group_idx++) {
    const HelpOptionGroup *group = help_table_get_option_group(group_idx);
    if (group->is_shared) {
      char *topic_command =
          get_formatted_string("help %s", group->help_subject);
      string_builder_add_formatted_string(sb, "  %-*s  %s.\n",
                                          HELP_COMMAND_NAME_WIDTH,
                                          topic_command, group->title);
      free(topic_command);
    }
  }
}

char *impl_help(Config *config, ErrorStack *error_stack) {
  const char *help_arg = config_get_parg_value(config, ARG_TOKEN_HELP, 0);
  bool help_prefers_command = true;
  if (help_arg && help_arg[0] == '-' && help_arg[1] != '\0') {
    help_arg++;
    help_prefers_command = false;
  }
  StringBuilder *sb = string_builder_create();
  if (help_arg) {
    add_help_subject(config, help_arg, help_prefers_command, sb, error_stack);
  } else {
    add_help_index(config, sb);
  }
  if (!error_stack_is_empty(error_stack)) {
    string_builder_destroy(sb);
    return empty_string();
  }
  string_builder_add_string(sb, "\n");
  return string_builder_dump_and_destroy(sb, NULL);
}

void execute_help(Config *config, ErrorStack *error_stack) {
  char *result = impl_help(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    thread_control_print(config->thread_control, result);
  }
  free(result);
}

char *str_api_help(Config *config, ErrorStack *error_stack) {
  return impl_help(config, error_stack);
}

// Load CGP

void impl_load_cgp(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot load cgp without lexicon"));
    return;
  }

  config_init_game(config);

  StringBuilder *cgp_builder = string_builder_create();
  int num_req_values = config_get_parg_num_req_values(config, ARG_TOKEN_CGP);
  for (int i = 0; i < num_req_values; i++) {
    const char *cgp_component = config_get_parg_value(config, ARG_TOKEN_CGP, i);
    if (!cgp_component) {
      // This should have been caught earlier by the insufficient values error
      log_fatal("missing cgp component: %d", i);
    }
    if (i > 0) {
      string_builder_add_char(cgp_builder, ' ');
    }
    string_builder_add_string(cgp_builder, cgp_component);
  }

  const char *cgp = string_builder_peek(cgp_builder);
  // First duplicate the game so that potential
  // cgp parse failures don't corrupt it.
  Game *game_dupe = game_duplicate(config->game);
  game_load_cgp(game_dupe, cgp, error_stack);
  game_destroy(game_dupe);
  if (error_stack_is_empty(error_stack)) {
    // Now that the duplicate game has been successfully loaded
    // with the cgp, load the actual game. A cgp parse failure
    // here should be impossible.
    game_load_cgp(config->game, cgp, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      error_stack_print_and_reset(error_stack);
      log_fatal("cgp load unexpected failed");
    }
    // The position starts a new game history. Commits replay from it rather
    // than from an empty board or the previous game's events, and nothing
    // analysed for the previous position applies to it.
    config_invalidate_everything(config, false);
    game_history_set_initial_cgp(config->game_history, cgp);
    update_game_history_with_config(config);
  }
  string_builder_destroy(cgp_builder);
}

// Adding moves

char *impl_add_moves(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot add moves without lexicon"));
    return empty_string();
  }

  config_init_game(config);

  const char *moves = config_get_parg_value(config, ARG_TOKEN_MOVES, 0);

  int player_on_turn_index = game_get_player_on_turn_index(config->game);

  ValidatedMoves *new_validated_moves = validated_moves_create(
      config->game, player_on_turn_index, moves, true, true, error_stack);
  char *phonies_str = NULL;
  if (error_stack_is_empty(error_stack)) {
    validated_moves_sort_exchange_tiles(new_validated_moves);
    const LetterDistribution *ld = game_get_ld(config->game);
    const Board *board = game_get_board(config->game);
    int number_of_new_moves =
        validated_moves_get_number_of_moves(new_validated_moves);
    StringBuilder *phonies_sb = string_builder_create();
    string_builder_add_validated_moves_phonies(phonies_sb, new_validated_moves,
                                               ld, board);
    phonies_str = string_builder_dump_and_destroy(phonies_sb, NULL);
    config_init_move_list(config, number_of_new_moves);
    bool *listed_now =
        malloc_or_die(sizeof(bool) * (size_t)number_of_new_moves);
    validated_moves_add_to_sorted_move_list(new_validated_moves,
                                            config->move_list, listed_now);
    if (config->num_added_moves + number_of_new_moves >
        config->added_moves_capacity) {
      config->added_moves_capacity =
          config->num_added_moves + number_of_new_moves;
      config->added_moves =
          realloc_or_die(config->added_moves,
                         sizeof(Move) * (size_t)config->added_moves_capacity);
      config->added_moves_new =
          realloc_or_die(config->added_moves_new,
                         sizeof(bool) * (size_t)config->added_moves_capacity);
    }
    for (int move_idx = 0; move_idx < number_of_new_moves; move_idx++) {
      const Move *move =
          validated_moves_get_move(new_validated_moves, move_idx);
      bool recorded = false;
      for (int added_idx = 0; !recorded && added_idx < config->num_added_moves;
           added_idx++) {
        recorded = compare_moves_without_equity(&config->added_moves[added_idx],
                                                move, true) == -1;
      }
      if (!recorded) {
        move_copy(&config->added_moves[config->num_added_moves], move);
        config->added_moves_new[config->num_added_moves++] =
            listed_now[move_idx];
      }
    }
    free(listed_now);
  } else {
    phonies_str = empty_string();
  }

  validated_moves_destroy(new_validated_moves);

  return phonies_str;
}

// A known starting rack must agree with the first recorded turn. Enforce the
// same invariant as GCG import before either rack edits or commits can mutate
// it.
static bool initial_rack_matches(const Config *config, int player_index,
                                 const Rack *rack, ErrorStack *errors) {
  const Rack *initial = game_history_get_unplayed_initial_rack(
      config->game_history, player_index,
      game_history_get_num_played_events(config->game_history));
  if (initial && !racks_are_equal(initial, rack)) {
    error_stack_push(
        errors, ERROR_STATUS_GCG_PARSE_RACK_MALFORMED,
        get_formatted_string("The first recorded rack for player %d "
                             "conflicts with the starting CGP rack.",
                             player_index + 1));
    return false;
  }
  return true;
}

// Setting player rack

void impl_set_rack_internal(Config *config, const char *rack_str,
                            ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
        string_duplicate("cannot set player rack without lexicon"));
    return;
  }

  config_init_game(config);

  const int player_on_turn_index = game_get_player_on_turn_index(config->game);

  Rack new_rack;
  rack_copy(&new_rack, player_get_rack(game_get_player(config->game,
                                                       player_on_turn_index)));

  load_rack_or_push_to_error_stack(rack_str, config->ld,
                                   ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG,
                                   &new_rack, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  if (!initial_rack_matches(config, player_on_turn_index, &new_rack,
                            error_stack)) {
    return;
  }

  // Return letters on opponent rack that may have been inferred
  // due to an empty bag but are not known from previous phonies.
  const int player_off_turn_index = 1 - player_on_turn_index;
  Rack replaced_racks[2];
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    rack_copy(&replaced_racks[player_idx],
              player_get_rack(game_get_player(config->game, player_idx)));
  }
  return_rack_to_bag(config->game, player_off_turn_index);
  const Rack *opponent_known_rack = player_get_known_rack_from_phonies(
      game_get_player(config->game, player_off_turn_index));
  // With an empty bag the player on turn was given all the unseen tiles that
  // the opponent's rack left, which can be ones that the opponent's phony
  // showed. They go back to the bag for the opponent to have them.
  const bool returns_both_racks = !rack_is_drawable(
      config->game, player_off_turn_index, opponent_known_rack);
  if (returns_both_racks) {
    return_rack_to_bag(config->game, player_on_turn_index);
  }
  if (!draw_rack_from_bag(config->game, player_off_turn_index,
                          opponent_known_rack)) {
    log_fatal("unexpectedly failed to draw known letters from phonies for "
              "opponent from the bag in set rack command");
  }

  if (rack_is_drawable(config->game, player_on_turn_index, &new_rack)) {
    return_rack_to_bag(config->game, player_on_turn_index);
    if (!draw_rack_from_bag(config->game, player_on_turn_index, &new_rack)) {
      log_fatal(
          "unexpectedly failed to draw rack from the bag in set rack command");
    }
    if (bag_get_letters(game_get_bag(config->game)) <= (RACK_SIZE)) {
      draw_to_full_rack(config->game, 1 - player_on_turn_index);
    }
  } else {
    if (returns_both_racks) {
      return_rack_to_bag(config->game, player_off_turn_index);
      for (int player_idx = 0; player_idx < 2; player_idx++) {
        if (!draw_rack_from_bag(config->game, player_idx,
                                &replaced_racks[player_idx])) {
          log_fatal("unexpectedly failed to draw the replaced racks from the "
                    "bag in set rack command");
        }
      }
    }
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_RACK_NOT_IN_BAG,
                     get_formatted_string(
                         "rack '%s' is not available in the bag", rack_str));
  }
  config_reset_move_list_and_invalidate_sim_results(config);
}

void impl_set_rack(Config *config, const arg_token_t arg_token,
                   ErrorStack *error_stack) {
  const char *rack_str = config_get_parg_value(config, arg_token, 0);
  impl_set_rack_internal(config, rack_str, error_stack);
}

void impl_set_random_rack(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
        string_duplicate("cannot set player rack without lexicon"));
    return;
  }
  config_init_game(config);
  const int player_index = game_get_player_on_turn_index(config->game);
  return_rack_to_bag(config->game, player_index);
  draw_to_full_rack(config->game, player_index);
  if (bag_get_letters(game_get_bag(config->game)) <= (RACK_SIZE)) {
    draw_to_full_rack(config->game, 1 - player_index);
  }
  config_reset_move_list_and_invalidate_sim_results(config);
}

// Move generation

void impl_move_gen_override_record_type(Config *config,
                                        move_record_t move_record_type) {
  if (!config_get_use_small_plays(config)) {
    config_recreate_move_list(config, config_get_num_plays(config),
                              MOVE_LIST_TYPE_DEFAULT);
  } else {
    config_recreate_move_list(config, config_get_num_small_plays(config),
                              MOVE_LIST_TYPE_SMALL);
  }
  const MoveGenArgs args = {
      .game = config->game,
      .move_list = config->move_list,
      .eq_margin_movegen = config->eq_margin_movegen,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves_for_game_override_record_type(&args, move_record_type);
  move_list_sort_moves(config->move_list);
  sim_results_set_valid_for_current_game_state(config->sim_results, false);
  config->sim_used_valid_inference = false;
  config->opening_book_record = NULL;
}

void impl_move_gen(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot generate moves without lexicon"));
    return;
  }

  config_init_game(config);

  impl_move_gen_override_record_type(
      config, player_get_move_record_type(game_get_player(
                  config->game, game_get_player_on_turn_index(config->game))));
}

// Rack and gen

void impl_rack_and_gen(Config *config, ErrorStack *error_stack) {
  impl_set_rack(config, ARG_TOKEN_RACK_AND_GEN, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  impl_move_gen(config, error_stack);
}

// Inference

// Gives both autoplay players the run-wide -isteer settings.
static void config_steer_both_players(Config *config) {
  for (int player_index = 0; player_index < 2; player_index++) {
    config->player_inference_steer[player_index] = (ConfigInferenceSteer){
        .enabled = config->inference_steer,
        .racks = config->inference_steer_racks,
        .rollouts = config->inference_steer_rollouts,
        .max_bag = config->inference_steer_max_bag,
    };
  }
}

// Gives args each player's inference temperatures by bag, if any.
static void config_set_inference_temperatures(const Config *config,
                                              InferenceArgs *args) {
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    args->temperatures[player_idx] = players_data_get_inference_temperatures(
        config->players_data, player_idx);
  }
}

void config_fill_infer_args(const Config *config, bool use_game_history,
                            int target_index, Equity target_score,
                            int target_num_exch, Rack *target_played_tiles,
                            bool use_infer_cutoff_optimization,
                            Rack *target_known_rack, Rack *nontarget_known_rack,
                            InferenceArgs *args) {
  infer_args_fill(args, config->num_plays, config->eq_margin_inference,
                  config->game_history, config->game, config->num_threads, 0,
                  config->print_interval, config->thread_control,
                  use_game_history, use_infer_cutoff_optimization, target_index,
                  target_score, target_num_exch, target_played_tiles,
                  target_known_rack, nontarget_known_rack);
  args->temperature = config->inference_temperature;
  config_set_inference_temperatures(config, args);
  args->cube_trust = config->inference_cube_trust;
  // The tables follow the game history, so only its inferences use them.
  args->carry = config->inference_carry && use_game_history
                    ? config->inference_carry_tables
                    : NULL;
  args->steer_racks =
      config->inference_steer ? config->inference_steer_racks : 0;
  args->steer_rollouts = config->inference_steer_rollouts;
  args->steer_max_bag = config->inference_steer_max_bag;
}

// Use target_index < 0 to infer using the game history
void config_infer(const Config *config, bool use_game_history, int target_index,
                  Equity target_score, int target_num_exch,
                  Rack *target_played_tiles, Rack *target_known_rack,
                  Rack *nontarget_known_rack,
                  bool use_inference_cutoff_optimization,
                  InferenceResults *results, ErrorStack *error_stack) {
  InferenceArgs args;
  config_fill_infer_args(config, use_game_history, target_index, target_score,
                         target_num_exch, target_played_tiles,
                         use_inference_cutoff_optimization, target_known_rack,
                         nontarget_known_rack, &args);
  infer_without_ctx(&args, results, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  inference_results_set_valid_for_current_game_state(config->inference_results,
                                                     true);
}

// Whether an inference says what the belief networks made of the move. With
// -ibelief auto, a game they do not fit is inferred without a word of them.
static bool config_reports_belief(const Config *config) {
  return config->inference_belief &&
         (config->belief_sim != NULL || !config->inference_belief_auto);
}

// With -ibelief, infers the opponent's last move from the game history with
// the belief networks, as a sim would (belief_sim.h), into the inference
// results: conditioned on the tiles the opponent holds from a phony taken
// off, and, for the turn right after one, their rack as those tiles and a
// random draw. Returns false, with the results untouched, when they cannot:
// MAGPIE's own inference then infers. config->belief_report says what they
// made of it.
static bool config_infer_with_belief(Config *config) {
  memset(&config->belief_report, 0, sizeof(config->belief_report));
  if (!config->inference_belief || config->belief_sim == NULL) {
    return false;
  }
  const Game *game = config->game;
  const Rack *known = player_get_known_rack_from_phonies(
      game_get_player(game, 1 - game_get_player_on_turn_index(game)));
  bool filled =
      belief_sim_infer(config->belief_sim, config->game_history, game, known,
                       config->num_threads, config->seed, config->num_plays,
                       config->inference_results, &config->belief_report);
  if (!filled && config->belief_report.status == BELIEF_SIM_STATUS_PHONY) {
    filled = belief_sim_infer_after_phony(
        config->belief_sim, config->game_history, game, known, config->seed,
        config->num_plays, config->inference_results, &config->belief_report);
  }
  if (!filled) {
    return false;
  }
  inference_results_set_elapsed_seconds(config->inference_results,
                                        config->belief_report.seconds);
  inference_results_set_valid_for_current_game_state(config->inference_results,
                                                     true);
  return true;
}

void impl_infer(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot infer without lexicon"));
    return;
  }

  config_init_game(config);
  const LetterDistribution *ld = game_get_ld(config->game);
  const int ld_size = ld_get_size(game_get_ld(config->game));
  Rack target_played_tiles;
  rack_set_dist_size_and_reset(&target_played_tiles, ld_size);
  Rack target_known_rack;
  rack_set_dist_size_and_reset(&target_known_rack, ld_size);
  Rack nontarget_known_rack;
  rack_set_dist_size_and_reset(&nontarget_known_rack, ld_size);

  config->belief_report_on = false;
  if (config_get_parg_num_set_values(config, ARG_TOKEN_INFER) == 0) {
    config->belief_report_on = config_reports_belief(config);
    if (config_infer_with_belief(config)) {
      return;
    }
    config_infer(config, true, 0, 0, 0, &target_played_tiles,
                 &target_known_rack, &nontarget_known_rack, true,
                 config->inference_results, error_stack);
    return;
  }

  const char *target_name_or_index_str =
      config_get_parg_value(config, ARG_TOKEN_INFER, 0);
  int target_index;

  if (is_all_digits_or_empty(target_name_or_index_str)) {
    string_to_int_or_push_error("inferred player", target_name_or_index_str, 1,
                                2, ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG,
                                &target_index, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    // Convert from 1-indexed to 0-indexed
    target_index--;
  } else {
    target_index = -1;
    for (int i = 0; i < 2; i++) {
      if (strings_iequal(
              game_history_player_get_nickname(config->game_history, i),
              target_name_or_index_str)) {
        target_index = i;
        break;
      }
    }
    if (target_index == -1) {
      error_stack_push(error_stack,
                       ERROR_STATUS_CONFIG_LOAD_MALFORMED_PLAYER_NAME,
                       get_formatted_string("unrecognized player nickname '%s'",
                                            target_name_or_index_str));
      return;
    }
  }

  const char *target_played_tiles_or_num_exch_str =
      config_get_parg_value(config, ARG_TOKEN_INFER, 1);

  int target_num_exch = 0;
  bool is_tile_placement_move = false;

  if (is_all_digits_or_empty(target_played_tiles_or_num_exch_str)) {
    string_to_int_or_push_error(
        "inferred player number exchanged", target_played_tiles_or_num_exch_str,
        0, RACK_SIZE, ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG,
        &target_num_exch, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  } else {
    load_rack_or_push_to_error_stack(
        target_played_tiles_or_num_exch_str, ld,
        ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG, &target_played_tiles,
        error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    is_tile_placement_move = true;
  }

  Equity target_score = 0;
  int next_arg_index = 2;

  if (is_tile_placement_move) {
    const char *target_score_str =
        config_get_parg_value(config, ARG_TOKEN_INFER, 2);
    if (!target_score_str) {
      error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_MISSING_ARG,
                       string_duplicate("missing inferred player score"));
      return;
    }
    int target_score_int;
    string_to_int_or_push_error("inferred player score", target_score_str, 0,
                                INT_MAX,
                                ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG,
                                &target_score_int, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    target_score = int_to_equity(target_score_int);
    next_arg_index++;
  }

  const char *target_known_rack_str =
      config_get_parg_value(config, ARG_TOKEN_INFER, next_arg_index);
  if (target_known_rack_str) {
    if (!strings_equal(target_known_rack_str, "-")) {
      load_rack_or_push_to_error_stack(
          target_known_rack_str, ld,
          ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG, &target_known_rack,
          error_stack);
      if (!error_stack_is_empty(error_stack)) {
        return;
      }
    }
    next_arg_index++;
  }

  const char *nontarget_known_rack_str =
      config_get_parg_value(config, ARG_TOKEN_INFER, next_arg_index);
  if (nontarget_known_rack_str &&
      !strings_equal(nontarget_known_rack_str, "-")) {
    load_rack_or_push_to_error_stack(
        nontarget_known_rack_str, ld,
        ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG, &nontarget_known_rack,
        error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }

  config_infer(config, false, target_index, target_score, target_num_exch,
               &target_played_tiles, &target_known_rack, &nontarget_known_rack,
               true, config->inference_results, error_stack);
}

// Sim

// The value of a per-player option: the player's own one (e.g. patcand1)
// when set, else the global one (e.g. patcand), else NULL.
static const char *config_get_player_arg_value(const Config *config,
                                               arg_token_t global_token,
                                               arg_token_t p1_token,
                                               arg_token_t p2_token,
                                               int player_index) {
  const arg_token_t player_token = player_index == 0 ? p1_token : p2_token;
  if (config_get_parg_num_set_values(config, player_token) > 0) {
    return config_get_parg_value(config, player_token, 0);
  }
  return config_get_parg_value(config, global_token, 0);
}

static bool config_parse_bool_arg(const char *value, const char *name,
                                  bool *out, ErrorStack *error_stack) {
  if (has_iprefix(value, "true")) {
    *out = true;
  } else if (has_iprefix(value, "false")) {
    *out = false;
  } else {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_MALFORMED_BOOL_ARG,
                     get_formatted_string(
                         "failed to parse bool value for %s: %s", name, value));
    return false;
  }
  return true;
}

// The name of a lexicon's own pre-endgame adjustments: what pegfit writes by
// default, and what a player set to auto plays with. The caller frees.
static char *config_lexicon_peg_adjust_name(const char *lexicon) {
  return get_formatted_string("%s%s", lexicon, LEXICON_PEG_ADJUST_SUFFIX);
}

// Whether a pat or pegadjust option's value returns the choice to the
// player's lexicon: auto, as the table options say it, or default.
static bool config_arg_value_is_auto(const char *value) {
  return strings_iequal(value, "auto") || strings_iequal(value, "default");
}

// Whether a player's PAT weights or pre-endgame adjustments are on auto
// until an option sets them: the weights everywhere, the adjustments where
// the tables are (see ConfigArgs).
static bool config_lexicon_data_starts_auto(const Config *config,
                                            players_data_t type) {
  return type == PLAYERS_DATA_TYPE_PAT || config->auto_tables;
}

// Loads one player's PAT usage options (patcand, patclasses, patrollout,
// patrolloutclasses and patrolloutfast, each global or per player) into
// players_data.
static void config_load_player_pat_usage(Config *config, int player_index,
                                         ErrorStack *error_stack) {
  PlayersData *players_data = config->players_data;
  const char *value = config_get_player_arg_value(
      config, ARG_TOKEN_PAT_CANDIDATES, ARG_TOKEN_P1_PAT_CANDIDATES,
      ARG_TOKEN_P2_PAT_CANDIDATES, player_index);
  bool enabled = false;
  if (value) {
    if (!config_parse_bool_arg(value, "patcand", &enabled, error_stack)) {
      return;
    }
    players_data_set_pat_candidates_disabled(players_data, player_index,
                                             !enabled);
  }
  value = config_get_player_arg_value(config, ARG_TOKEN_PAT_ROLLOUT,
                                      ARG_TOKEN_P1_PAT_ROLLOUT,
                                      ARG_TOKEN_P2_PAT_ROLLOUT, player_index);
  if (value) {
    if (!config_parse_bool_arg(value, "patrollout", &enabled, error_stack)) {
      return;
    }
    players_data_set_pat_rollout_disabled(players_data, player_index, !enabled);
  }
  value = config_get_player_arg_value(
      config, ARG_TOKEN_PAT_ROLLOUT_FAST, ARG_TOKEN_P1_PAT_ROLLOUT_FAST,
      ARG_TOKEN_P2_PAT_ROLLOUT_FAST, player_index);
  if (value) {
    if (!config_parse_bool_arg(value, "patrolloutfast", &enabled,
                               error_stack)) {
      return;
    }
    players_data_set_pat_rollout_exact(players_data, player_index, !enabled);
  }
  value = config_get_player_arg_value(config, ARG_TOKEN_PAT_CLASSES,
                                      ARG_TOKEN_P1_PAT_CLASSES,
                                      ARG_TOKEN_P2_PAT_CLASSES, player_index);
  if (value) {
    const uint32_t enabled_mask = pat_parse_classes_mask(value, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    players_data_set_pat_disabled_classes_mask(
        players_data, player_index, PAT_CLASS_MASK_ALL & ~enabled_mask);
  }
  value = config_get_player_arg_value(
      config, ARG_TOKEN_PAT_ROLLOUT_CLASSES, ARG_TOKEN_P1_PAT_ROLLOUT_CLASSES,
      ARG_TOKEN_P2_PAT_ROLLOUT_CLASSES, player_index);
  if (value) {
    const uint32_t enabled_mask = pat_parse_classes_mask(value, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    players_data_set_pat_rollout_disabled_classes_mask(
        players_data, player_index, PAT_CLASS_MASK_ALL & ~enabled_mask);
  }
}

// LAMC's settings at their defaults, its features PLAY_FEATURE_DEFAULT_SET.
static void config_lamc_args_set_defaults(LamcArgs *lamc_args) {
  lamc_args_set_defaults(lamc_args);
  ErrorStack *error_stack = error_stack_create();
  play_feature_parse_set(PLAY_FEATURE_DEFAULT_SET, lamc_args->features,
                         error_stack);
  if (!error_stack_is_empty(error_stack)) {
    log_fatal("the default play feature set does not parse");
  }
  error_stack_destroy(error_stack);
}

// The LAMC settings for a sim: the run-wide ones or a player's, on or off.
static void config_set_sim_args_lamc(const LamcArgs *lamc_args,
                                     const bool enabled, SimArgs *sim_args) {
  sim_args->lamc_args = *lamc_args;
  sim_args->lamc_args.enabled = enabled;
}

// Copies the rollout PAT settings of the simming player (player_index) into
// sim_args (see SimArgs.pat_rollout_disabled).
static void config_set_sim_args_pat_rollout(const Config *config,
                                            int player_index,
                                            SimArgs *sim_args) {
  sim_args->pat_rollout_disabled =
      players_data_get_pat_rollout_disabled(config->players_data, player_index);
  sim_args->pat_rollout_disabled_classes_mask =
      players_data_get_pat_rollout_disabled_classes_mask(config->players_data,
                                                         player_index);
  sim_args->pat_rollout_exact =
      players_data_get_pat_rollout_exact(config->players_data, player_index);
}

// How many of autoplay's sims may each hold a census at once. A thread's plain
// sims share one, and each PlayChooser keeps its own for as long as its game
// lasts, in both games of a pair.
static int
config_get_autoplay_census_holders(const AutoplayArgs *autoplay_args) {
  const int games_at_once = autoplay_args->use_game_pairs ? 2 : 1;
  const SimArgs *sim_args[2] = {&autoplay_args->p1_sim_args,
                                &autoplay_args->p2_sim_args};
  int choosers = 0;
  bool plain_sims = false;
  for (int player_index = 0; player_index < 2; player_index++) {
    if (autoplay_args->use_play_chooser[player_index]) {
      choosers++;
    } else if (sim_args[player_index]->num_plies > 0) {
      plain_sims = true;
    }
  }
  const int holders = choosers * games_at_once + (plain_sims ? 1 : 0);
  return autoplay_args->num_threads * (holders > 0 ? holders : 1);
}

// Gives an autoplay player's sims the -scensus setting, for sims_at_once of
// them running at once. Call after config_set_sim_args_pat_rollout: a player
// whose rollouts have a PAT term the census cannot steer goes without it, as
// auto does, since the sims would refuse it in the middle of the run.
static void config_set_sim_args_autoplay_census(const Config *config,
                                                int sims_at_once,
                                                SimArgs *sim_args) {
  sim_args->census_rollout_auto = config->sim_census_rollout_auto;
  sim_args->use_census_rollout =
      config->sim_census_rollout &&
      (sim_args->pat_rollout_disabled || !sim_args->pat_rollout_exact);
  sim_args->census_rollout_sims_at_once = sims_at_once;
}

// Sets the sim's recursive search args, and with RLAMC on, RLAMC's own
// defaults for the per-play minimum and the time limit where the user has
// set neither (RLAMC_DEFAULT_SIM_*): the standard sim's defaults suit its
// fast rollouts, and with RLAMC's slow ones a larger minimum would
// keep BAI in round robin for the whole time limit. Likewise for the depth 0
// search's surrogate capacity, rounds and plays handed on
// (RLAMC_DEFAULT_LAMC_*), measured only with RLAMC's rollouts. Call after
// config_set_sim_args_lamc.
static void config_set_sim_args_rlamc(const Config *config,
                                      const RlamcArgs *rlamc_args,
                                      const bool min_play_iterations_set,
                                      const bool time_limit_set,
                                      SimArgs *sim_args) {
  sim_args->rlamc_args = *rlamc_args;
  if (!rlamc_args->enabled) {
    return;
  }
  if (!config->lamc_max_evaluated_set) {
    sim_args->lamc_args.max_evaluated = RLAMC_DEFAULT_LAMC_MAX_EVALUATED;
  }
  if (!config->lamc_max_rounds_set) {
    sim_args->lamc_args.max_rounds = RLAMC_DEFAULT_LAMC_MAX_ROUNDS;
  }
  if (!config->lamc_num_finalists_set) {
    sim_args->lamc_args.max_finalists = RLAMC_DEFAULT_LAMC_MAX_FINALISTS;
  }
  if (!min_play_iterations_set) {
    sim_args->bai_options.sample_minimum =
        RLAMC_DEFAULT_SIM_MIN_PLAY_ITERATIONS;
  }
  if (!time_limit_set) {
    sim_args->bai_options.time_limit_seconds =
        RLAMC_DEFAULT_SIM_TIME_LIMIT_SECONDS;
  }
}

void config_fill_sim_args(const Config *config, Rack *known_opp_rack,
                          Rack *target_played_tiles,
                          Rack *nontarget_known_tiles,
                          Rack *target_known_inference_tiles,
                          SimArgs *sim_args) {
  InferenceArgs inference_args;
  if (config->sim_with_inference) {
    config_fill_infer_args(config, true, 0, 0, 0, target_played_tiles,
                           /*use_infer_cutoff_optimization=*/true,
                           target_known_inference_tiles, nontarget_known_tiles,
                           &inference_args);
  }
  sim_args_fill(
      config->plies, config->move_list, config->num_plays, known_opp_rack,
      config->win_pcts, config->inference_results, config->thread_control,
      config->game, config->sim_with_inference, config->use_heat_map,
      config->num_threads, config->print_interval,
      config->max_num_display_plays, config->shplies, config->seed,
      config->max_iterations, config->min_play_iterations,
      config->stop_cond_pct, config->threshold, config->time_limit_seconds,
      config->sampling_rule, config->cutoff, config->utility_w_winpct,
      config->utility_w_spread, config->utility_spread_scale,
      config->sim_margin_forecast, &inference_args, sim_args);
  sim_args->bai_options.prune_options = config->prune_options;
  sim_args->bag_cycle = config->sim_bag_cycle;
  sim_args->belief_sim = config->inference_belief ? config->belief_sim : NULL;
  sim_args->time_limit_includes_inference =
      config->sim_time_limit_includes_inference;
  // A time limit that counts the inference bounds its steering too, which
  // otherwise takes as long as its rollouts do.
  if (config->sim_with_inference && config->sim_time_limit_includes_inference &&
      config->time_limit_seconds > 0) {
    sim_args->inference_args.steer_time_limit_seconds =
        config->time_limit_seconds * SIM_STEER_BUDGET_FRACTION;
  }
  sim_args->use_census_rollout = config->sim_census_rollout;
  config_set_sim_args_lamc(&config->lamc_args, config->sim_lamc, sim_args);
  config_set_sim_args_rlamc(config, &config->sim_rlamc,
                            config->min_play_iterations_set,
                            config->time_limit_set, sim_args);
  sim_args->finish_endgame = config->sim_finish;
  sim_args->census_rollout_auto = config->sim_census_rollout_auto;
  if (config->game) {
    config_set_sim_args_pat_rollout(
        config, game_get_player_on_turn_index(config->game), sim_args);
  }
}

// The win percentage table the config should use: the one named by
// -winpct, else the letter distribution's default table. NULL when neither
// is known yet. Caller owns the result.
static char *config_win_pct_target_name(const Config *config) {
  if (config->win_pct_explicit_name) {
    return string_duplicate(config->win_pct_explicit_name);
  }
  if (config->ld) {
    return win_pct_get_default_name(ld_get_name(config->ld));
  }
  return NULL;
}

// A game starts with every tile but the two racks in the bag, and every win
// percentage lookup (a simulation horizon, PAT's utility) happens at or below
// that, so a table covering smaller bags would fail mid-game. Checked
// whenever a table is loaded or the letter distribution changes, before
// anything reads the table.
static void config_check_win_pct_coverage(const Config *config,
                                          ErrorStack *error_stack) {
  if (!config->win_pcts || !config->ld) {
    return;
  }
  const int needed = ld_get_total_tiles(config->ld) - 2 * RACK_SIZE;
  const int covered = (int)win_pct_get_max_bag(config->win_pcts);
  if (covered < needed) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_WIN_PCT_TOO_SMALL,
        get_formatted_string(
            "win percentage table '%s' covers bags of up to %d tiles, but "
            "letter distribution '%s' starts with %d in the bag (%d tiles, "
            "rack size %d)",
            win_pct_get_name(config->win_pcts), covered,
            ld_get_name(config->ld), needed, ld_get_total_tiles(config->ld),
            RACK_SIZE));
  }
}

// Loads (or reloads) the table config_win_pct_target_name names when it
// differs from the loaded one, then checks its coverage.
static void config_ensure_win_pcts(Config *config, ErrorStack *error_stack) {
  char *target_name = config_win_pct_target_name(config);
  if (target_name == NULL) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_WIN_PCT_ERROR,
        string_duplicate("no win percentage table: set -winpct or a letter "
                         "distribution"));
    return;
  }
  if (config->win_pcts == NULL ||
      !strings_equal(win_pct_get_name(config->win_pcts), target_name)) {
    win_pct_destroy(config->win_pcts);
    config->win_pcts =
        win_pct_create(config->data_paths, target_name, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONFIG_LOAD_WIN_PCT_ERROR,
          config->win_pct_explicit_name
              ? get_formatted_string("could not load win percentage table '%s'",
                                     target_name)
              : get_formatted_string(
                    "could not load win percentage table '%s', the default "
                    "for letter distribution '%s'; name another with "
                    "-winpct",
                    target_name, ld_get_name(config->ld)));
      free(target_name);
      return;
    }
  }
  free(target_name);
  config_check_win_pct_coverage(config, error_stack);
}

void config_load_win_pcts(Config *config, ErrorStack *error_stack) {
  config_ensure_win_pcts(config, error_stack);
}

// A job's simming player names the win percentage table it plays with, and
// it becomes the config's explicit table, as -winpct would make it: loaded
// now, checked for coverage, and kept by the lazy load a simulation does,
// which otherwise puts the distribution's default (winpct_<distribution>) in
// its place -- a file the server pinned no hash for. A simulating task that
// names none -- or names it with something other than a string, which the
// required-key check lets through -- is refused rather than given that
// default.
static void config_contribute_use_win_pct(Config *config, const char *name,
                                          ErrorStack *error_stack) {
  if (!name) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
        string_duplicate("server sent a simulating player with no win% model"));
    return;
  }
  free(config->win_pct_explicit_name);
  config->win_pct_explicit_name = string_duplicate(name);
  config_ensure_win_pcts(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_WIN_PCT_ERROR,
        string_duplicate(
            "encountered an error loading the win percentage file"));
  }
}

// Whether a sim of the position infers the opponent's rack first: with
// -sinfer on and a move before this one to infer from. The game's first move
// has none, so its sim runs without inference.
static bool config_sim_infers(const Config *config) {
  return config->sim_with_inference &&
         game_history_get_most_recent_move_event_index(config->game_history) >=
             0;
}

void config_simulate(Config *config, SimCtx **sim_ctx, Rack *known_opp_rack,
                     SimResults *sim_results, int *arm_avoid_prune,
                     int num_arm_avoid_prune, ErrorStack *error_stack) {
  // Lazy load win_pcts if not already loaded
  config_load_win_pcts(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  SimArgs args;
  const int ld_size = ld_get_size(game_get_ld(config->game));
  Rack target_played_tiles;
  rack_set_dist_size_and_reset(&target_played_tiles, ld_size);
  Rack nontarget_known_tiles;
  rack_set_dist_size_and_reset(&nontarget_known_tiles, ld_size);
  // For inferences in a sim, this will always be empty.
  Rack target_known_inference_tiles;
  rack_set_dist_size_and_reset(&target_known_inference_tiles, ld_size);
  config_fill_sim_args(config, known_opp_rack, &target_played_tiles,
                       &nontarget_known_tiles, &target_known_inference_tiles,
                       &args);
  args.bai_options.arm_avoid_prune = arm_avoid_prune;
  args.bai_options.num_arm_avoid_prune = num_arm_avoid_prune;
  // The added plays still in the move list, by their index there, and how
  // many of them addmoves put in the list.
  int *added_play_indices = NULL;
  int num_added_plays = 0;
  int num_new_added_plays = 0;
  if (config->num_added_moves > 0 && config->move_list != NULL) {
    added_play_indices =
        malloc_or_die(sizeof(int) * (size_t)config->num_added_moves);
    const int num_moves = move_list_get_count(config->move_list);
    for (int added_idx = 0; added_idx < config->num_added_moves; added_idx++) {
      for (int move_idx = 0; move_idx < num_moves; move_idx++) {
        if (compare_moves_without_equity(
                &config->added_moves[added_idx],
                move_list_get_move(config->move_list, move_idx), true) == -1) {
          added_play_indices[num_added_plays++] = move_idx;
          num_new_added_plays += config->added_moves_new[added_idx] ? 1 : 0;
          break;
        }
      }
    }
  }
  args.added_play_indices = added_play_indices;
  args.num_added_plays = num_added_plays;
  args.num_new_added_plays = num_new_added_plays;
  args.candidate_adjustments = config->sim_adjustments;
  args.num_candidate_adjustments = config->num_sim_adjustments;
  if (!config_sim_infers(config)) {
    args.use_inference = false;
  } else if (config->sim_reuse_inference) {
    // The inference in inference_results is this position's: the sim draws
    // from it without inferring, so it took no time of this sim's.
    args.use_precomputed_inference = true;
    inference_results_set_elapsed_seconds(config->inference_results, 0.0);
    // A belief conditioned on the opponent's known tiles holds them in
    // every rack (config_infer_with_belief).
    args.inference_holds_known_opp_rack =
        config->belief_report_on && config->belief_sim != NULL &&
        config->belief_report.status == BELIEF_SIM_STATUS_USED &&
        config->belief_report.num_known > 0;
  }
  if (args.use_inference && !args.use_precomputed_inference) {
    // The sim infers: what the belief networks make of it is its report.
    config->belief_report_on = config_reports_belief(config);
    memset(&config->belief_report, 0, sizeof(config->belief_report));
    config->belief_report.status = BELIEF_SIM_STATUS_NOT_ASKED;
    args.belief_report = &config->belief_report;
    args.list_plays_during_inference = config->sim_lists_plays_during_inference;
  }
  if (sim_ctx) {
    simulate(&args, sim_ctx, sim_results, error_stack);
  } else {
    simulate_without_ctx(&args, sim_results, error_stack);
  }
  free(added_play_indices);
}

// Whether the player on turn makes the game's first move: nothing is on the
// board, no turn has been scoreless (a pass, an exchange or a withdrawn phony
// leaves the board empty but counts as one) and neither player has scored.
// Only then are the unseen tiles as random as in the sims the book pooled:
// after an opening exchange, say, inference about the opponent's rack changes
// them.
static bool config_game_is_at_first_move(const Game *game) {
  return board_get_tiles_played(game_get_board(game)) == 0 &&
         game_get_consecutive_scoreless_turns(game) == 0 &&
         player_get_score(game_get_player(game, 0)) == 0 &&
         player_get_score(game_get_player(game, 1)) == 0;
}

// Loads the opening book's plays for the rack on turn into the move list, in
// the book's order with its static equities, and returns true, when a book
// is loaded and applies: the game's first move, a full rack, no known
// opponent rack, and a book made for this game. Returns false, changing
// nothing, otherwise; the caller then simulates.
static bool config_load_opening_book_moves(Config *config,
                                           const Rack *known_opp_rack) {
  const OpeningBook *book = config->opening_book;
  const Game *game = config->game;
  if (book == NULL || !config->sim_use_book ||
      config_get_use_small_plays(config) || !rack_is_empty(known_opp_rack) ||
      !config_game_is_at_first_move(game)) {
    return false;
  }
  const int player_index = game_get_player_on_turn_index(game);
  const Rack *rack = player_get_rack(game_get_player(game, player_index));
  if (rack_get_total_letters(rack) != RACK_SIZE ||
      !opening_book_matches_game(book, game, player_index)) {
    return false;
  }
  const OpeningBookRecord *record =
      opening_book_lookup(book, game_get_ld(game), rack);
  if (record == NULL) {
    return false;
  }
  const int num_moves = opening_book_record_get_num_moves(record);
  Move moves[OPENING_BOOK_MOVES_PER_RACK];
  for (int move_idx = 0; move_idx < num_moves; move_idx++) {
    const OpeningBookMove *book_move =
        opening_book_record_get_move(record, move_idx);
    Move *move = &moves[move_idx];
    if (!opening_book_move_decode(book_move, rack, move)) {
      return false;
    }
    if (move_get_type(move) != GAME_EVENT_PASS) {
      move_set_equity(move, opening_book_move_get_equity(book_move));
    }
  }
  const int num_plays = config_get_num_plays(config);
  config_recreate_move_list(config,
                            num_plays > num_moves ? num_plays : num_moves,
                            MOVE_LIST_TYPE_DEFAULT);
  config_reset_move_list_and_invalidate_sim_results(config);
  for (int move_idx = 0; move_idx < num_moves; move_idx++) {
    move_list_append_move(config->move_list, &moves[move_idx]);
  }
  config->opening_book_record = record;
  return true;
}

static void impl_sim_searching(Config *config,
                               const arg_token_t known_opp_rack_arg_token,
                               const int known_opp_rack_str_index,
                               ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot simulate without lexicon"));
    return;
  }

  if (config->move_list == NULL ||
      move_list_get_count(config->move_list) == 0) {
    error_stack_push(error_stack, ERROR_STATUS_SIM_NO_MOVES,
                     string_duplicate("cannot simulate without any moves"));
    return;
  }
  config_init_game(config);

  const int ld_size = ld_get_size(game_get_ld(config->game));
  Rack known_opp_rack;
  rack_set_dist_size_and_reset(&known_opp_rack, ld_size);

  const char *known_opp_rack_str = config_get_parg_value(
      config, known_opp_rack_arg_token, known_opp_rack_str_index);
  if (known_opp_rack_str && !strings_equal(known_opp_rack_str, "-")) {
    load_rack_or_push_to_error_stack(
        known_opp_rack_str, game_get_ld(config->game),
        ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG, &known_opp_rack,
        error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  } else if (!known_opp_rack_str) {
    // If no input rack is specified, default to simming with the opponent's
    // currently known rack.
    rack_copy(
        &known_opp_rack,
        player_get_rack(game_get_player(
            config->game, 1 - game_get_player_on_turn_index(config->game))));
  }

  if (config_load_opening_book_moves(config, &known_opp_rack)) {
    return;
  }

  // Save inference validity: sim may run inference internally but should not
  // change what the user sees from a prior explicit infer command.
  const bool prev_inference_valid =
      inference_results_get_valid_for_current_game_state(
          config->inference_results);
  config_simulate(config, NULL, &known_opp_rack, config->sim_results, NULL, 0,
                  error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  // Only an inference this sim ran can have been interrupted: one a sim of
  // the game's first move skips leaves the flag as the last one set it.
  const bool use_inference_for_this_run = config_sim_infers(config);
  bool sim_results_valid = true;
  if (use_inference_for_this_run) {
    // Inference ran as a sim side effect; check interruption without touching
    // the user-visible inference validity flag (only explicit infer sets that).
    sim_results_valid =
        !inference_results_get_interrupted(config->inference_results);
    // Restore the user-visible flag (if inference was interrupted it stays
    // false; otherwise the prior explicit-infer state is preserved).
    inference_results_set_valid_for_current_game_state(
        config->inference_results, prev_inference_valid);
  }
  config->sim_used_valid_inference =
      use_inference_for_this_run && sim_results_valid;
  sim_results_set_valid_for_current_game_state(config->sim_results,
                                               sim_results_valid);
}

// Simulates within the player's movegen budget for the move (-movebudget),
// unless the caller is already searching within one -- an opening-rack task
// analysing a rack -- whose budget then covers this as well.
void impl_sim(Config *config, const arg_token_t known_opp_rack_arg_token,
              const int known_opp_rack_str_index, ErrorStack *error_stack) {
  if (config->movegen_budget == 0 || gen_get_movegen_budget() != NULL) {
    impl_sim_searching(config, known_opp_rack_arg_token,
                       known_opp_rack_str_index, error_stack);
    return;
  }
  MovegenBudget budget;
  movegen_budget_init(&budget, config->movegen_budget);
  MovegenBudget *previous = gen_set_movegen_budget(&budget);
  impl_sim_searching(config, known_opp_rack_arg_token, known_opp_rack_str_index,
                     error_stack);
  (void)gen_set_movegen_budget(previous);
}

// Rewrites a move list in the period format peg takes (8G.QI,8D.W.RD) to the
// space format: in each comma-separated move without a space, the first
// period separates the coordinate from the tiles, and later ones stay
// played-through markers. Moves already in the space format are unchanged.
static char *snoprune_moves_to_space_format(const char *moves_str) {
  char *space_form = string_duplicate(moves_str);
  bool in_spaced_move = false;
  bool separator_found = false;
  for (char *cursor = space_form; *cursor; cursor++) {
    if (*cursor == ',') {
      in_spaced_move = false;
      separator_found = false;
      continue;
    }
    if (separator_found || in_spaced_move) {
      continue;
    }
    if (*cursor == ' ') {
      // A space before any period: this move is in the space format, unless
      // the space only leads the move.
      const bool leading =
          cursor == space_form || *(cursor - 1) == ',' || *(cursor - 1) == ' ';
      in_spaced_move = !leading;
    } else if (*cursor == '.') {
      *cursor = ' ';
      separator_found = true;
    }
  }
  return space_form;
}

void impl_snoprune(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot simulate without lexicon"));
    return;
  }

  if (config->move_list == NULL ||
      move_list_get_count(config->move_list) == 0) {
    error_stack_push(error_stack, ERROR_STATUS_SIM_NO_MOVES,
                     string_duplicate("cannot simulate without any moves"));
    return;
  }

  config_init_game(config);

  const int ld_size = ld_get_size(game_get_ld(config->game));
  Rack known_opp_rack;
  rack_set_dist_size_and_reset(&known_opp_rack, ld_size);

  int *unpruned_move_idxs = NULL;
  int num_unpruned_moves = 0;

  const char *snoprune_arg =
      config_get_parg_value(config, ARG_TOKEN_SNOPRUNE, 0);
  const char *moves_str = NULL;
  bool rack_provided = false;

  const char *first_comma = snoprune_arg ? strchr(snoprune_arg, ',') : NULL;
  const char *first_period = snoprune_arg ? strchr(snoprune_arg, '.') : NULL;
  if (first_period && (!first_comma || first_period < first_comma)) {
    // A period before the first comma: a rack holds none, so the argument
    // is all moves, in the period format peg takes (8G.QI,8H.QI).
    moves_str = snoprune_arg;
  } else if (snoprune_arg && !is_string_empty_or_whitespace(snoprune_arg)) {
    // Format: [rack][optional whitespace],moves
    // The first comma separates the optional rack from the move list.
    // Example with rack:    "AB, H8 QI" or "-, H8 QI"
    // Example without rack: ", H8 QI"
    const char *comma = first_comma;
    if (!comma) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG,
          string_duplicate("snoprune requires a comma separating the optional "
                           "rack from the move list (e.g. ', H8 QI' or "
                           "'AB, H8 QI')"));
      return;
    }
    // Extract and trim the pre-comma portion as the optional rack
    const size_t pre_comma_len = (size_t)(comma - snoprune_arg);
    char *rack_str = malloc_or_die(pre_comma_len + 1);
    memcpy(rack_str, snoprune_arg, pre_comma_len);
    rack_str[pre_comma_len] = '\0';
    // Trim trailing whitespace from the rack string
    size_t trimmed_len = pre_comma_len;
    while (trimmed_len > 0 && rack_str[trimmed_len - 1] == ' ') {
      trimmed_len--;
    }
    rack_str[trimmed_len] = '\0';
    // Everything after the comma is the moves string; skip leading whitespace
    moves_str = comma + 1;
    while (*moves_str == ' ') {
      moves_str++;
    }
    if (trimmed_len == 0) {
      // No rack token before the comma; use the opponent's current rack
      rack_provided = false;
    } else {
      rack_provided = true;
      if (!strings_equal(rack_str, "-")) {
        load_rack_or_push_to_error_stack(
            rack_str, game_get_ld(config->game),
            ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG, &known_opp_rack,
            error_stack);
        if (!error_stack_is_empty(error_stack)) {
          free(rack_str);
          return;
        }
      }
    }
    free(rack_str);
  }

  if (!rack_provided) {
    // Default to the opponent's currently known rack.
    rack_copy(
        &known_opp_rack,
        player_get_rack(game_get_player(
            config->game, 1 - game_get_player_on_turn_index(config->game))));
  }

  if (moves_str && !is_string_empty_or_whitespace(moves_str)) {
    char *space_form = snoprune_moves_to_space_format(moves_str);
    ValidatedMoves *unpruned_vms = validated_moves_create(
        config->game, game_get_player_on_turn_index(config->game), space_form,
        true, true, error_stack);
    free(space_form);
    if (!error_stack_is_empty(error_stack)) {
      validated_moves_destroy(unpruned_vms);
      return;
    }
    validated_moves_sort_exchange_tiles(unpruned_vms);
    num_unpruned_moves = validated_moves_get_number_of_moves(unpruned_vms);
    const int num_moves = move_list_get_count(config->move_list);
    unpruned_move_idxs = malloc_or_die(num_unpruned_moves * sizeof(int));
    for (int unpruned_vm_idx = 0; unpruned_vm_idx < num_unpruned_moves;
         unpruned_vm_idx++) {
      unpruned_move_idxs[unpruned_vm_idx] = -1;
    }
    for (int move_idx = 0; move_idx < num_moves; move_idx++) {
      const Move *move = move_list_get_move(config->move_list, move_idx);
      for (int unpruned_vm_idx = 0; unpruned_vm_idx < num_unpruned_moves;
           unpruned_vm_idx++) {
        const Move *unpruned_move =
            validated_moves_get_move(unpruned_vms, unpruned_vm_idx);
        // A move given twice matches each time it is given.
        if (compare_moves_without_equity(move, unpruned_move, true) == -1) {
          unpruned_move_idxs[unpruned_vm_idx] = move_idx;
        }
      }
    }
    for (int unpruned_vm_idx = 0; unpruned_vm_idx < num_unpruned_moves;
         unpruned_vm_idx++) {
      if (unpruned_move_idxs[unpruned_vm_idx] < 0) {
        const Move *unfound_move =
            validated_moves_get_move(unpruned_vms, unpruned_vm_idx);
        StringBuilder *unfound_move_sb = string_builder_create();
        string_builder_add_move(unfound_move_sb, game_get_board(config->game),
                                unfound_move, game_get_ld(config->game), false);
        error_stack_push(
            error_stack, ERROR_STATUS_SIM_AVOID_PRUNE_MOVE_NOT_FOUND,
            get_formatted_string(
                "unpruned move '%s' was not found in the current move list",
                string_builder_peek(unfound_move_sb)));
        string_builder_destroy(unfound_move_sb);
        break;
      }
    }
    validated_moves_destroy(unpruned_vms);
    if (!error_stack_is_empty(error_stack)) {
      free(unpruned_move_idxs);
      return;
    }
    // Each move once, however often it was given.
    int num_distinct = 0;
    for (int unpruned_idx = 0; unpruned_idx < num_unpruned_moves;
         unpruned_idx++) {
      bool seen = false;
      for (int distinct_idx = 0; distinct_idx < num_distinct && !seen;
           distinct_idx++) {
        seen = unpruned_move_idxs[distinct_idx] ==
               unpruned_move_idxs[unpruned_idx];
      }
      if (!seen) {
        unpruned_move_idxs[num_distinct++] = unpruned_move_idxs[unpruned_idx];
      }
    }
    num_unpruned_moves = num_distinct;
  }

  const bool prev_inference_valid_snoprune =
      inference_results_get_valid_for_current_game_state(
          config->inference_results);
  config_simulate(config, NULL, &known_opp_rack, config->sim_results,
                  unpruned_move_idxs, num_unpruned_moves, error_stack);
  free(unpruned_move_idxs);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  const bool use_inference_for_this_run = config_sim_infers(config);
  bool sim_results_valid = true;
  if (use_inference_for_this_run) {
    sim_results_valid =
        !inference_results_get_interrupted(config->inference_results);
    inference_results_set_valid_for_current_game_state(
        config->inference_results, prev_inference_valid_snoprune);
  }
  config->sim_used_valid_inference =
      use_inference_for_this_run && sim_results_valid;
  sim_results_set_valid_for_current_game_state(config->sim_results,
                                               sim_results_valid);
}

char *status_sim(Config *config) {
  SimResults *sim_results = config->sim_results;
  if (!sim_results) {
    return string_duplicate("simmer has not been initialized");
  }
  return sim_results_get_string(
      config->game, sim_results, config->max_num_display_plays, config->shplies,
      -1, -1, NULL, 0, false, !config->human_readable, config->show_bu, NULL);
}

char *status_snoprune(Config *config) { return status_sim(config); }

// Gen and Sim

void impl_gen_and_sim(Config *config, ErrorStack *error_stack) {
  impl_move_gen(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  impl_sim(config, ARG_TOKEN_GEN_AND_SIM, 0, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
}

char *status_gen_and_sim(Config *config) { return status_sim(config); }

// Rack and gen and sim

void impl_rack_and_gen_and_sim(Config *config, ErrorStack *error_stack) {
  impl_set_rack(config, ARG_TOKEN_RACK_AND_GEN_AND_SIM, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  impl_move_gen(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  impl_sim(config, ARG_TOKEN_RACK_AND_GEN_AND_SIM, 1, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
}

char *status_rack_and_gen_and_sim(Config *config) { return status_sim(config); }

// Endgame

// The endgame TT outlives a solve, so the next solve can reuse what it found.
// Its keys hash the board, the racks and the player on turn, and nothing of
// the words, tile values, board layout, variant or bingo bonus the values were
// found under. After any of those change, a solve would read back values that
// no longer hold, so the table is cleared.
static void config_clear_endgame_tt(const Config *config) {
  if (config->endgame_ctx) {
    endgame_ctx_clear_transposition_table(config->endgame_ctx);
  }
}

void config_fill_endgame_args(Config *config, EndgameArgs *endgame_args) {
  // -etlim, where 0 is unlimited, bounds the endgame command and analyze's
  // endgame turns alike.
  endgame_args_fill(
      config->thread_control, config->game, config->tt_fraction_of_mem,
      config->endgame_plies, DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE,
      config->num_threads, /*use_heuristics=*/true, config->endgame_top_k,
      /*per_ply_callback=*/NULL, /*per_ply_callback_data=*/NULL,
      /*before_search_callback=*/NULL, /*before_search_callback_data=*/NULL,
      /*per_root_move_callback=*/NULL, /*per_root_move_callback_data=*/NULL,
      DUAL_LEXICON_MODE_IGNORANT, /*forced_pass_bypass=*/true,
      /*incremental_movegen=*/true,
      /*disable_best_reply_shortcuts=*/!config->endgame_best_reply_shortcuts,
      /*enable_pv_display=*/true,
      /*soft_time_limit=*/config->endgame_time_limit_seconds,
      /*hard_time_limit=*/config->endgame_time_limit_seconds, config->seed,
      /*skip_word_pruning=*/false, /*shared_tt=*/NULL, /*max_workers=*/0,
      /*first_win=*/false, /*first_win_fallback_moves=*/0,
      /*use_initial_window=*/false, /*initial_alpha=*/0, /*initial_beta=*/0,
      /*external_deadline_ns=*/0, /*actual_move=*/NULL, endgame_args);
}

// Keeps a solve of several lines' ranking at each depth its main worker
// completes, so a status reader can show every line while the solve runs.
static void keep_endgame_ranking(int depth, int32_t value,
                                 const PVLine *pv_line, const Game *game,
                                 const PVLine *ranked_pvs, int num_ranked_pvs,
                                 void *user_data) {
  (void)value;
  (void)pv_line;
  (void)game;
  endgame_results_set_ranked_pvlines((EndgameResults *)user_data, ranked_pvs,
                                     num_ranked_pvs, depth);
}

// Parses a space-free UCGI PEG move list (coordinate.tiles, comma-separated)
// into a ValidatedMoves plus a borrowed Move-pointer array. The shared move
// validator splits between moves on commas and within a move on whitespace, so
// the in-move period separators are translated to spaces first. On success
// returns the ValidatedMoves (caller frees with validated_moves_destroy),
// writes the move-pointer array (caller free()s it) to *moves_out and the count
// to *n_out. On parse error pushes onto error_stack and returns NULL.
static ValidatedMoves *config_parse_peg_move_list(const Config *config,
                                                  const char *move_str,
                                                  const Move ***moves_out,
                                                  int *n_out,
                                                  ErrorStack *error_stack) {
  char *whitespace_form = string_duplicate(move_str);
  for (char *cursor = whitespace_form; *cursor; cursor++) {
    if (*cursor == '.') {
      *cursor = ' ';
    }
  }
  const int mover_idx = game_get_player_on_turn_index(config->game);
  ValidatedMoves *vms = validated_moves_create(
      config->game, mover_idx, whitespace_form, true, true, error_stack);
  free(whitespace_form);
  if (!error_stack_is_empty(error_stack)) {
    validated_moves_destroy(vms);
    return NULL;
  }
  validated_moves_sort_exchange_tiles(vms);
  // Exchange validation (is_exchange_allowed) counts the game's bag plus the
  // opponent's rack against 2 * RACK_SIZE, as move generation does, so the
  // tiles of an unknown opponent rack, counted in the bag, do not let an
  // exchange validate. With a full mover rack a parsed exchange validates only
  // when the PEG-effective bag holds at least RACK_SIZE tiles, outside the
  // normal 1..PEG_MAX_BAG range; there peg_solve's bag-emptying-guarantee
  // check rejects it, since an exchange leaves the whole bag.
  const int num_moves = validated_moves_get_number_of_moves(vms);
  const Move **moves = malloc_or_die((size_t)num_moves * sizeof(Move *));
  for (int i = 0; i < num_moves; i++) {
    moves[i] = validated_moves_get_move(vms, i);
  }
  *moves_out = moves;
  *n_out = num_moves;
  return vms;
}

static void impl_endgame_with_pos_args(Config *config, const char *move_text,
                                       const char *tiles,
                                       ErrorStack *error_stack) {
  endgame_results_lock(config->endgame_results, ENDGAME_RESULT_DISPLAY);
  endgame_results_reset(config->endgame_results);
  endgame_results_unlock(config->endgame_results, ENDGAME_RESULT_DISPLAY);
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot run endgame without lexicon"));
    return;
  }
  config_init_game(config);
  // A bingo scored below an entry is part of its value. The bonus is set by
  // -bb and again by every contribute task, so it is checked here, before a
  // solve reads the table, rather than wherever it is set.
  const int bingo_bonus = game_get_bingo_bonus(config->game);
  if (bingo_bonus != config->endgame_tt_bingo_bonus) {
    config_clear_endgame_tt(config);
    config->endgame_tt_bingo_bonus = bingo_bonus;
  }
  EndgameArgs args;
  config_fill_endgame_args(config, &args);
  // A solve of one line shows its best line as it goes, and needs no ranking.
  if (args.num_top_moves > 1) {
    args.per_ply_callback = keep_endgame_ranking;
    args.per_ply_callback_data = config->endgame_results;
  }
  // "endgame only 8D.WORD,11J.MEH" ranks only those moves: the moves after
  // them are all searched.
  const bool only = move_text && tiles && strings_iequal(move_text, "only");
  ValidatedMoves *only_vms = NULL;
  const Move **only_moves = NULL;
  if (only) {
    only_vms = config_parse_peg_move_list(config, tiles, &only_moves,
                                          &args.num_only_moves, error_stack);
    if (!only_vms) {
      return;
    }
    args.only_moves = only_moves;
    // The table's root entry would hold a value over these moves alone, and
    // one from an earlier solve a value over moves outside them.
    config_clear_endgame_tt(config);
  }
  ValidatedMoves *actual = NULL;
  if (!only && move_text && !is_string_empty_or_whitespace(move_text)) {
    char *full_move = tiles ? get_formatted_string("%s %s", move_text, tiles)
                            : string_duplicate(move_text);
    actual = validated_moves_create(config->game,
                                    game_get_player_on_turn_index(config->game),
                                    full_move, false, true, error_stack);
    free(full_move);
    if (error_stack_is_empty(error_stack) &&
        validated_moves_get_number_of_moves(actual) != 1) {
      error_stack_push(
          error_stack, ERROR_STATUS_ENDGAME_INVALID_ACTUAL_MOVE,
          string_duplicate("endgame expects exactly one played move"));
    }
    if (!error_stack_is_empty(error_stack)) {
      validated_moves_destroy(actual);
      return;
    }
    args.actual_move = validated_moves_get_move(actual, 0);
  }
  endgame_solve(&config->endgame_ctx, &args, config->endgame_results,
                error_stack);
  if (actual && error_stack_is_empty(error_stack) &&
      !endgame_results_get_actual_move_found(config->endgame_results) &&
      thread_control_get_status(config->thread_control) !=
          THREAD_CONTROL_STATUS_USER_INTERRUPT) {
    error_stack_push(
        error_stack, ERROR_STATUS_ENDGAME_INVALID_ACTUAL_MOVE,
        string_duplicate(
            "played move was not evaluated by the endgame search"));
  }
  validated_moves_destroy(actual);
  if (only) {
    config_clear_endgame_tt(config);
    free(only_moves);
    validated_moves_destroy(only_vms);
  }
}

void impl_endgame(Config *config, ErrorStack *error_stack) {
  impl_endgame_with_pos_args(
      config, config_get_parg_value(config, ARG_TOKEN_ENDGAME, 0),
      config_get_parg_value(config, ARG_TOKEN_ENDGAME, 1), error_stack);
}

char *status_endgame(Config *config) {
  if (!config->endgame_results) {
    return string_duplicate("endgame results are not yet initialized.\n");
  }
  if (!endgame_results_get_valid_for_current_game_state(
          config->endgame_results)) {
    return get_formatted_string("endgame results are not yet initialized for "
                                "the current game state.\n");
  }
  return endgame_results_get_string(config->endgame_results, config->game,
                                    config->game_history);
}

// PEG (pre-endgame)

// Parse the -pegtopk override (comma-separated per-stage candidate counts) into
// config->peg_stage_top_k. Absent => leave the existing value (0 = built-in
// default schedule). Each count must be an integer >= 2 (a stage re-ranks a
// set, so a top-1 stage is meaningless).
// Parses a comma-separated list of integers, each at least `min`, of 1 to
// `max_count` items (exactly `max_count` when `exact`). Pushes an error naming
// `what` and returns 0 on a malformed list; returns the count otherwise.
static int config_parse_int_list(const char *value, int min, int max_count,
                                 bool exact, const char *what, int *out,
                                 ErrorStack *error_stack) {
  StringSplitter *split = split_string(value, ',', true);
  const int n = string_splitter_get_number_of_items(split);
  if (n < 1 || n > max_count || (exact && n != max_count)) {
    error_stack_push(
        error_stack, ERROR_STATUS_AUTOPLAY_INVALID_SOLVER_SETTINGS,
        exact ? get_formatted_string("%s needs exactly %d comma-separated "
                                     "values, got %d",
                                     what, max_count, n)
              : get_formatted_string("%s needs 1..%d comma-separated values, "
                                     "got %d",
                                     what, max_count, n));
    string_splitter_destroy(split);
    return 0;
  }
  for (int i = 0; i < n; i++) {
    const char *item = string_splitter_get_item(split, i);
    char *endptr = NULL;
    const long parsed = strtol(item, &endptr, 10);
    if (endptr == item || *endptr != '\0' || parsed < min || parsed > INT_MAX) {
      error_stack_push(error_stack,
                       ERROR_STATUS_AUTOPLAY_INVALID_SOLVER_SETTINGS,
                       get_formatted_string("%s values must be integers >= "
                                            "%d; got '%s'",
                                            what, min, item));
      string_splitter_destroy(split);
      return 0;
    }
    out[i] = (int)parsed;
  }
  string_splitter_destroy(split);
  return n;
}

// Loads a setting given in percentage points as a fraction, if it was given.
static void config_load_percent(const Config *config,
                                const arg_token_t arg_token, double *fraction,
                                ErrorStack *error_stack) {
  if (config_get_parg_value(config, arg_token, 0) == NULL) {
    return;
  }
  double percent = 0.0;
  config_load_double(config, arg_token, 0, 100, &percent, error_stack);
  if (error_stack_is_empty(error_stack)) {
    *fraction = percent / 100.0;
  }
}

// The settings of BAIPruneOptions, for the shared options or one player's.
typedef struct PruneOptionTokens {
  arg_token_t certain_margin;
  arg_token_t similar_margin;
  arg_token_t similar_samples;
} PruneOptionTokens;

static const PruneOptionTokens config_prune_tokens = {
    ARG_TOKEN_CERTAIN_MARGIN, ARG_TOKEN_PRUNE_MARGIN, ARG_TOKEN_PRUNE_SAMPLES};

static const PruneOptionTokens config_player_prune_tokens[2] = {
    {ARG_TOKEN_P1_CERTAIN_MARGIN, ARG_TOKEN_P1_PRUNE_MARGIN,
     ARG_TOKEN_P1_PRUNE_SAMPLES},
    {ARG_TOKEN_P2_CERTAIN_MARGIN, ARG_TOKEN_P2_PRUNE_MARGIN,
     ARG_TOKEN_P2_PRUNE_SAMPLES}};

static void config_load_prune_options_from(const Config *config,
                                           const PruneOptionTokens *tokens,
                                           BAIPruneOptions *prune_options,
                                           ErrorStack *error_stack) {
  config_load_percent(config, tokens->certain_margin,
                      &prune_options->certain_margin, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_percent(config, tokens->similar_margin,
                      &prune_options->similar_margin, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_uint64(config, tokens->similar_samples, 1,
                     &prune_options->similar_samples, error_stack);
}

// The shared settings overwrite both players' when given, and then each
// player's own override them, as for the other sim settings.
static void config_load_prune_options(Config *config, ErrorStack *error_stack) {
  config_load_prune_options_from(config, &config_prune_tokens,
                                 &config->prune_options, error_stack);
  for (int player_index = 0;
       player_index < 2 && error_stack_is_empty(error_stack); player_index++) {
    BAIPruneOptions *player_options =
        &config->player_prune_options[player_index];
    config_load_prune_options_from(config, &config_prune_tokens, player_options,
                                   error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    config_load_prune_options_from(config,
                                   &config_player_prune_tokens[player_index],
                                   player_options, error_stack);
  }
}

// The utility weights: the global ones, then each player's, which the global
// ones set when given and the per-player ones then override.
static void config_load_utility_weights(Config *config,
                                        ErrorStack *error_stack) {
  if (config_get_parg_value(config, ARG_TOKEN_UTILITY_W_WINPCT, 0)) {
    config_load_double(config, ARG_TOKEN_UTILITY_W_WINPCT, 0, 1e6,
                       &config->utility_w_winpct, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }
  if (config_get_parg_value(config, ARG_TOKEN_UTILITY_W_SPREAD, 0)) {
    config_load_double(config, ARG_TOKEN_UTILITY_W_SPREAD, 0, 1e6,
                       &config->utility_w_spread, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }
  if (config_get_parg_value(config, ARG_TOKEN_UTILITY_SPREAD_SCALE, 0)) {
    config_load_double(config, ARG_TOKEN_UTILITY_SPREAD_SCALE, 1e-6, 1e6,
                       &config->utility_spread_scale, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }
  if (config->utility_w_winpct + config->utility_w_spread <= 0) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_MALFORMED_DOUBLE_ARG,
                     string_duplicate("at least one of -uwin/-uspread must be "
                                      "positive"));
    return;
  }

  // Per-player utility (global overwrites both if user provided it, then
  // per-player tokens override).
  if (config_get_parg_value(config, ARG_TOKEN_UTILITY_W_WINPCT, 0)) {
    config->p1_utility_w_winpct = config->utility_w_winpct;
    config->p2_utility_w_winpct = config->utility_w_winpct;
  }
  if (config_get_parg_value(config, ARG_TOKEN_UTILITY_W_SPREAD, 0)) {
    config->p1_utility_w_spread = config->utility_w_spread;
    config->p2_utility_w_spread = config->utility_w_spread;
  }
  if (config_get_parg_value(config, ARG_TOKEN_UTILITY_SPREAD_SCALE, 0)) {
    config->p1_utility_spread_scale = config->utility_spread_scale;
    config->p2_utility_spread_scale = config->utility_spread_scale;
  }
  if (config_get_parg_value(config, ARG_TOKEN_P1_UTILITY_W_WINPCT, 0)) {
    config_load_double(config, ARG_TOKEN_P1_UTILITY_W_WINPCT, 0, 1e6,
                       &config->p1_utility_w_winpct, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }
  if (config_get_parg_value(config, ARG_TOKEN_P2_UTILITY_W_WINPCT, 0)) {
    config_load_double(config, ARG_TOKEN_P2_UTILITY_W_WINPCT, 0, 1e6,
                       &config->p2_utility_w_winpct, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }
  if (config_get_parg_value(config, ARG_TOKEN_P1_UTILITY_W_SPREAD, 0)) {
    config_load_double(config, ARG_TOKEN_P1_UTILITY_W_SPREAD, 0, 1e6,
                       &config->p1_utility_w_spread, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }
  if (config_get_parg_value(config, ARG_TOKEN_P2_UTILITY_W_SPREAD, 0)) {
    config_load_double(config, ARG_TOKEN_P2_UTILITY_W_SPREAD, 0, 1e6,
                       &config->p2_utility_w_spread, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }
  if (config_get_parg_value(config, ARG_TOKEN_P1_UTILITY_SPREAD_SCALE, 0)) {
    config_load_double(config, ARG_TOKEN_P1_UTILITY_SPREAD_SCALE, 1e-6, 1e6,
                       &config->p1_utility_spread_scale, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }
  if (config_get_parg_value(config, ARG_TOKEN_P2_UTILITY_SPREAD_SCALE, 0)) {
    config_load_double(config, ARG_TOKEN_P2_UTILITY_SPREAD_SCALE, 1e-6, 1e6,
                       &config->p2_utility_spread_scale, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }
  if (config->p1_utility_w_winpct + config->p1_utility_w_spread <= 0) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_MALFORMED_DOUBLE_ARG,
                     string_duplicate("at least one of -uwin1/-uspread1 (or "
                                      "the global -uwin/-uspread fallback) "
                                      "must be positive"));
    return;
  }
  if (config->p2_utility_w_winpct + config->p2_utility_w_spread <= 0) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_MALFORMED_DOUBLE_ARG,
                     string_duplicate("at least one of -uwin2/-uspread2 (or "
                                      "the global -uwin/-uspread fallback) "
                                      "must be positive"));
  }
}

// The players' movegen budgets per move: -movebudget sets both, and -mb1 and
// -mb2 then set one.
static void config_load_movegen_budgets(Config *config,
                                        ErrorStack *error_stack) {
  config_load_uint64(config, ARG_TOKEN_MOVE_BUDGET, 0, &config->movegen_budget,
                     error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  if (config_get_parg_value(config, ARG_TOKEN_MOVE_BUDGET, 0) != NULL) {
    config->p1_movegen_budget = config->movegen_budget;
    config->p2_movegen_budget = config->movegen_budget;
  }
  config_load_uint64(config, ARG_TOKEN_P1_MOVE_BUDGET, 0,
                     &config->p1_movegen_budget, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_uint64(config, ARG_TOKEN_P2_MOVE_BUDGET, 0,
                     &config->p2_movegen_budget, error_stack);
}

// ----- PlayChooser's own settings (-pcrlamc and the like) -----

typedef struct PlayChooserSettingInfo {
  play_chooser_setting_kind_t kind;
  double least;
  double most;
} PlayChooserSettingInfo;

#define PLAY_CHOOSER_SETTING_INFO(token, name, kind, least, most)              \
  {PLAY_CHOOSER_SETTING_KIND_##kind, least, most},
static const PlayChooserSettingInfo
    play_chooser_setting_infos[NUMBER_OF_PLAY_CHOOSER_SETTINGS] = {
        PLAY_CHOOSER_SETTINGS(PLAY_CHOOSER_SETTING_INFO)};
#undef PLAY_CHOOSER_SETTING_INFO

// The setting's option for one player, or for both with a player_index of -1.
static arg_token_t
config_get_play_chooser_setting_token(play_chooser_setting_t setting,
                                      int player_index) {
  return (arg_token_t)(ARG_TOKEN_PC_RLAMC +
                       (int)setting * PLAY_CHOOSER_FORMS_PER_SETTING +
                       player_index + 1);
}

// Loads the option's value into *value, which it leaves when the option is
// absent or refused.
static void config_load_play_chooser_setting(const Config *config,
                                             play_chooser_setting_t setting,
                                             arg_token_t arg_token,
                                             double *value,
                                             ErrorStack *error_stack) {
  const char *text = config_get_parg_value(config, arg_token, 0);
  if (text == NULL) {
    return;
  }
  if (strings_iequal(text, "auto")) {
    *value = 0.0;
    return;
  }
  const PlayChooserSettingInfo *info = &play_chooser_setting_infos[setting];
  switch (info->kind) {
  case PLAY_CHOOSER_SETTING_KIND_SWITCH: {
    bool is_on = false;
    config_load_bool(config, arg_token, &is_on, error_stack);
    if (error_stack_is_empty(error_stack)) {
      *value = is_on ? PLAY_CHOOSER_SWITCH_TRUE : PLAY_CHOOSER_SWITCH_FALSE;
    }
    break;
  }
  case PLAY_CHOOSER_SETTING_KIND_INT: {
    int number = 0;
    config_load_int(config, arg_token, (int)info->least, (int)info->most,
                    &number, error_stack);
    if (error_stack_is_empty(error_stack)) {
      *value = number;
    }
    break;
  }
  case PLAY_CHOOSER_SETTING_KIND_DOUBLE:
    config_load_double(config, arg_token, info->least, info->most, value,
                       error_stack);
    break;
  }
}

// An option for both players sets each, and then a player's own option sets
// that player. Nothing changes unless every option loads.
static void config_load_play_chooser_settings(Config *config,
                                              ErrorStack *error_stack) {
  PlayChooserSettings settings[2] = {config->play_chooser_settings[0],
                                     config->play_chooser_settings[1]};
  for (int setting_idx = 0; setting_idx < NUMBER_OF_PLAY_CHOOSER_SETTINGS;
       setting_idx++) {
    const play_chooser_setting_t setting = (play_chooser_setting_t)setting_idx;
    for (int player_index = 0; player_index < 2; player_index++) {
      double *value = &settings[player_index].values[setting];
      config_load_play_chooser_setting(
          config, setting, config_get_play_chooser_setting_token(setting, -1),
          value, error_stack);
      if (!error_stack_is_empty(error_stack)) {
        return;
      }
      config_load_play_chooser_setting(
          config, setting,
          config_get_play_chooser_setting_token(setting, player_index), value,
          error_stack);
      if (!error_stack_is_empty(error_stack)) {
        return;
      }
    }
  }
  config->play_chooser_settings[0] = settings[0];
  config->play_chooser_settings[1] = settings[1];
}

const PlayChooserSettings *
config_get_play_chooser_settings(const Config *config, int player_index) {
  return &config->play_chooser_settings[player_index];
}

// Whether the players play the book on turn 0: -book sets both, and -book1
// and -book2 then set one.
static void config_load_books(Config *config, ErrorStack *error_stack) {
  config_load_bool(config, ARG_TOKEN_BOOK, &config->use_book, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  if (config_get_parg_value(config, ARG_TOKEN_BOOK, 0) != NULL) {
    config->p1_use_book = config->use_book;
    config->p2_use_book = config->use_book;
  }
  config_load_bool(config, ARG_TOKEN_P1_BOOK, &config->p1_use_book,
                   error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_bool(config, ARG_TOKEN_P2_BOOK, &config->p2_use_book,
                   error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_bool(config, ARG_TOKEN_SIM_USE_BOOK, &config->sim_use_book,
                   error_stack);
}

static void config_unload_opening_book(Config *config) {
  opening_book_destroy(config->opening_book);
  config->opening_book = NULL;
  config->opening_book_record = NULL;
}

// Loads the opening book -obook names, or unloads it for false. A book that
// fails to load leaves the one loaded before.
static void config_load_opening_book(Config *config, ErrorStack *error_stack) {
  const char *name = config_get_parg_value(config, ARG_TOKEN_OPENING_BOOK, 0);
  if (name == NULL) {
    return;
  }
  if (strings_equal(name, "false")) {
    config_unload_opening_book(config);
    return;
  }
  if (config->opening_book != NULL &&
      strings_equal(opening_book_get_name(config->opening_book), name)) {
    return;
  }
  OpeningBook *book =
      opening_book_create(config->data_paths, name, error_stack);
  if (book == NULL) {
    if (error_stack_top(error_stack) == ERROR_STATUS_FILEPATH_FILE_NOT_FOUND) {
      error_stack_push(
          error_stack, ERROR_STATUS_FILEPATH_FILE_NOT_FOUND,
          get_formatted_string("the %s opening book is not installed; 'data "
                               "fetch book %s' downloads it, if MAGPIE-DATA "
                               "has one",
                               name, name));
    }
    return;
  }
  config_unload_opening_book(config);
  config->opening_book = book;
}

// The autoplay endgame and pre-endgame options: per player, plus the nested
// lookahead knobs and -ebestreply, which set both players. See
// AutoplaySolverSettings.
static void config_load_solver_settings(Config *config,
                                        ErrorStack *error_stack) {
  static const arg_token_t plies_tokens[2] = {ARG_TOKEN_P1_ENDGAME_PLIES,
                                              ARG_TOKEN_P2_ENDGAME_PLIES};
  static const arg_token_t bag_tokens[2] = {ARG_TOKEN_P1_PEG_MAX_BAG,
                                            ARG_TOKEN_P2_PEG_MAX_BAG};
  static const arg_token_t top_k_tokens[2] = {ARG_TOKEN_P1_PEG_TOP_K,
                                              ARG_TOKEN_P2_PEG_TOP_K};
  static const arg_token_t stride_tokens[2] = {ARG_TOKEN_P1_PEG_STRIDE,
                                               ARG_TOKEN_P2_PEG_STRIDE};
  static const arg_token_t pess_tokens[2] = {ARG_TOKEN_P1_PEG_PESSIMISTIC,
                                             ARG_TOKEN_P2_PEG_PESSIMISTIC};
  static const arg_token_t nested_tokens[2] = {ARG_TOKEN_P1_PEG_NESTED,
                                               ARG_TOKEN_P2_PEG_NESTED};
  for (int player_index = 0; player_index < 2; player_index++) {
    AutoplaySolverSettings *settings = &config->solver_settings[player_index];
    config_load_int(config, plies_tokens[player_index], 0, MAX_VARIANT_LENGTH,
                    &settings->endgame_plies, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    config_load_int(config, bag_tokens[player_index], 0, PEG_MAX_BAG,
                    &settings->peg_max_bag, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    const char *top_k =
        config_get_parg_value(config, top_k_tokens[player_index], 0);
    if (top_k) {
      int counts[AUTOPLAY_SOLVER_MAX_PEG_STAGES];
      const int n = config_parse_int_list(
          top_k, 2, AUTOPLAY_SOLVER_MAX_PEG_STAGES, false,
          config->pargs[top_k_tokens[player_index]]->name, counts, error_stack);
      if (!error_stack_is_empty(error_stack)) {
        return;
      }
      for (int i = 0; i < n; i++) {
        settings->peg_stage_top_k[i] = counts[i];
      }
      settings->peg_num_stages = n;
    }
    config_load_int(config, stride_tokens[player_index], 1, INT_MAX,
                    &settings->peg_scenario_stride, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    config_load_bool(config, pess_tokens[player_index],
                     &settings->peg_pessimistic, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    config_load_bool(config, nested_tokens[player_index], &settings->peg_nested,
                     error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }

  const char *caps =
      config_get_parg_value(config, ARG_TOKEN_PEG_NESTED_CAND_CAPS, 0);
  if (caps) {
    int values[AUTOPLAY_SOLVER_MAX_NESTED_CAND_CAPS];
    const int n = config_parse_int_list(
        caps, 1, AUTOPLAY_SOLVER_MAX_NESTED_CAND_CAPS, false,
        config->pargs[ARG_TOKEN_PEG_NESTED_CAND_CAPS]->name, values,
        error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    for (int player_index = 0; player_index < 2; player_index++) {
      for (int i = 0; i < n; i++) {
        config->solver_settings[player_index].peg_nested_cand_caps[i] =
            values[i];
      }
      config->solver_settings[player_index].peg_nested_num_cand_caps = n;
    }
    config->peg_nested_cand_caps_set = true;
  }
  int depth = 0;
  if (config_get_parg_value(config, ARG_TOKEN_PEG_NESTED_DEPTH, 0)) {
    config_load_int(config, ARG_TOKEN_PEG_NESTED_DEPTH, 1, PEG_MAX_NEST_DEPTH,
                    &depth, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    config->solver_settings[0].peg_nested_max_depth = depth;
    config->solver_settings[1].peg_nested_max_depth = depth;
    config->peg_nested_depth_set = true;
  }
  const char *strides =
      config_get_parg_value(config, ARG_TOKEN_PEG_NESTED_STRIDES, 0);
  if (strides) {
    int values[PEG_MAX_BAG];
    config_parse_int_list(strides, 1, PEG_MAX_BAG, true,
                          config->pargs[ARG_TOKEN_PEG_NESTED_STRIDES]->name,
                          values, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    for (int player_index = 0; player_index < 2; player_index++) {
      for (int bag = 1; bag <= PEG_MAX_BAG; bag++) {
        config->solver_settings[player_index].peg_nested_strides[bag] =
            values[bag - 1];
      }
    }
    config->peg_nested_strides_set = true;
  }
  if (config_get_parg_value(config, ARG_TOKEN_ENDGAME_BEST_REPLY, 0)) {
    bool best_reply_shortcuts = true;
    config_load_bool(config, ARG_TOKEN_ENDGAME_BEST_REPLY,
                     &best_reply_shortcuts, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    config->solver_settings[0].disable_best_reply_shortcuts =
        !best_reply_shortcuts;
    config->solver_settings[1].disable_best_reply_shortcuts =
        !best_reply_shortcuts;
  }
}

static void config_load_peg_stage_top_k(Config *config,
                                        ErrorStack *error_stack) {
  const char *value = config_get_parg_value(config, ARG_TOKEN_PEG_TOP_K, 0);
  if (!value) {
    return;
  }
  // "default" undoes an earlier -pegtopk, which the settings would otherwise
  // keep: "all" and 0 name the exhaustive stage, not the default.
  if (strcmp(value, "default") == 0) {
    config->peg_num_stages = 0;
    return;
  }
  StringSplitter *split = split_string(value, ',', true);
  const int n = string_splitter_get_number_of_items(split);
  if (n < 1 || n > CONFIG_PEG_MAX_STAGES) {
    error_stack_push(
        error_stack, ERROR_STATUS_PEG_INVALID_STAGE_COUNTS,
        get_formatted_string("pegtopk needs 1..%d comma-separated counts, "
                             "got %d",
                             CONFIG_PEG_MAX_STAGES, n));
    string_splitter_destroy(split);
    return;
  }
  int counts[CONFIG_PEG_MAX_STAGES];
  for (int i = 0; i < n; i++) {
    const char *item = string_splitter_get_item(split, i);
    // "all" (or 0) = no cap: keep every candidate at that stage. Stored as
    // INT_MAX so the solver's keep = min(field, count) keeps the whole field.
    // A single uncapped stage (bare "all"/"0") is the solver's exhaustive
    // mode — one deep full-depth-endgame stage over the whole field.
    if (strcmp(item, "all") == 0) {
      counts[i] = INT_MAX;
      continue;
    }
    char *endptr = NULL;
    const long count = strtol(item, &endptr, 10);
    // 1 is meaningless (a stage re-ranks a set, so it needs >= 2 to compare).
    if (endptr == item || *endptr != '\0' || count < 0 || count == 1 ||
        count > INT_MAX) {
      error_stack_push(
          error_stack, ERROR_STATUS_PEG_INVALID_STAGE_COUNTS,
          get_formatted_string("pegtopk stage counts must be 'all'/0 (no cap) "
                               "or an integer >= 2; got '%s'",
                               item));
      string_splitter_destroy(split);
      return;
    }
    counts[i] = count == 0 ? INT_MAX : (int)count;
  }
  string_splitter_destroy(split);
  for (int i = 0; i < n; i++) {
    config->peg_stage_top_k[i] = counts[i];
  }
  config->peg_num_stages = n;
}

// -pegplies: a depth of 1 or more plies, or end (or 0), stored as 0, for the
// end of the game.
static void config_load_peg_plies(Config *config, ErrorStack *error_stack) {
  const char *value = config_get_parg_value(config, ARG_TOKEN_PEG_PLIES, 0);
  if (!value) {
    return;
  }
  if (strings_iequal(value, "end")) {
    config->peg_plies = 0;
    return;
  }
  config_load_int(config, ARG_TOKEN_PEG_PLIES, 0, PEG_EXHAUSTIVE_PLIES,
                  &config->peg_plies, error_stack);
}

// The one stage of a complete solve: every candidate, solved in full.
static const int PEG_COMPLETE_STAGE_COUNTS[] = {INT_MAX};

void config_fill_peg_args(Config *config, PegArgs *peg_args) {
  // The time limit picks the strategy. With none (the default) and no
  // explicit -pegtopk, the solve is complete: after the greedy seed orders
  // them, every candidate is solved with first-win endgames -pegplies deep
  // (to the end of the game with -pegplies end), and cut only once it cannot
  // reach the best. With a limit, or an explicit -pegtopk, it is the staged
  // cascade, which always has an answer from its last completed stage.
  const bool complete =
      config->peg_time_limit_seconds == 0 && config->peg_num_stages == 0;
  const int complete_plies =
      config->peg_plies > 0 ? config->peg_plies : PEG_EXHAUSTIVE_PLIES;
  const int *stage_top_k = NULL;
  int num_stages = 0;
  if (config->peg_num_stages > 0) {
    stage_top_k = config->peg_stage_top_k;
    num_stages = config->peg_num_stages;
  } else if (complete) {
    stage_top_k = PEG_COMPLETE_STAGE_COUNTS;
    num_stages = 1;
  }
  // The nested schedule. A complete solve uses every inner candidate (up to
  // PEG_NEST_FIELD_MAX), every inner draw, inner endgames -pegplies deep
  // like its outer ones, and nesting until the game resolves. The cascade
  // keeps the cheaper schedule. Either way -pegncaps, -pegndepth and
  // -pegnstrides, once given, decide.
  const AutoplaySolverSettings *given = &config->solver_settings[0];
  int nested_n_caps = 0;
  const int *nested_caps = peg_get_default_nested_cand_caps(&nested_n_caps);
  if (config->peg_nested_cand_caps_set) {
    nested_caps = given->peg_nested_cand_caps;
    nested_n_caps = given->peg_nested_num_cand_caps;
  } else if (complete) {
    nested_caps = NULL;
    nested_n_caps = 0;
  }
  int nested_depth = complete ? PEG_MAX_NEST_DEPTH : PEG_NESTED_DEFAULT_DEPTH;
  if (config->peg_nested_depth_set) {
    nested_depth = given->peg_nested_max_depth;
  }
  const int nested_stride = complete ? 1 : 0;
  const int *nested_strides =
      config->peg_nested_strides_set ? given->peg_nested_strides : NULL;
  const int nested_n_strides =
      config->peg_nested_strides_set ? AUTOPLAY_SOLVER_NUM_NESTED_STRIDES : 0;
  // Nested inner-peg lookahead for non-emptier leaves is on by default at depth
  // 1 with the default inner stage schedule and the bag-size default scenario
  // stride (0). -pegnested false restores the flat rollout. Emptier (bag-empty)
  // leaves are unaffected -- they always solve exact endgames.
  // stage_top_k is the per-stage candidate-count override (NULL = built-in
  // default schedule). poll and the only/protect move sets are left unset here;
  // config_peg installs them after this call.
  peg_args_fill(
      config->game, config->thread_control, config->num_threads,
      /*time_budget_seconds=*/config->peg_time_limit_seconds,
      /*max_stage=*/0, /*greedy_seed_only=*/false, stage_top_k, num_stages,
      /*inner_top_k=*/0,
      config->peg_pessimistic ? PEG_OPP_PESSIMISTIC : PEG_OPP_RATIONAL,
      config->peg_scenario_stride, /*nested_enabled=*/config->peg_nested,
      /*nested_cand_cap=*/0, nested_caps, nested_n_caps, nested_stride,
      nested_strides, nested_n_strides,
      /*nested_emptier_ply_cap=*/complete ? complete_plies : 0, nested_depth,
      /*nested_score_actual=*/true,
      /*nested_pessimistic=*/config->peg_pessimistic,
      /*disable_best_reply_shortcuts=*/!config->endgame_best_reply_shortcuts,
      /*first_win=*/complete, /*early_cutoff=*/complete,
      /*opp_rack_known=*/true,
      // The cascade's stages before the last decide by win%: solved first-win
      // they took half the time or less for the same answer (pegcascade).
      // Skipping stages that cut nothing and a final-stage cutoff saved
      // nothing measurable, so they stay off.
      /*first_win_intermediate=*/!complete, /*skip_noncutting_stages=*/false,
      /*final_stage_cutoff=*/false,
      /*eval_bag_order=*/NULL,
      /*eval_bag_order_len=*/0,
      /*limit_tiles_left=*/true, /*max_tiles_left=*/1, /*only_moves=*/NULL,
      /*n_only_moves=*/0,
      /*protect_moves=*/NULL, /*n_protect_moves=*/0,
      /*include_per_scenario=*/config->peg_show_outcomes,
      /*on_stage_start=*/NULL, /*on_cand_done=*/NULL,
      /*on_scenario_done=*/NULL, /*user_data=*/NULL, /*poll=*/NULL,
      /*shared_endgame_tt=*/NULL, /*checkpoint=*/NULL, /*resume=*/false,
      peg_args);
  peg_args->tt_fraction_of_mem = config->tt_fraction_of_mem > 0
                                     ? config->tt_fraction_of_mem
                                     : PEG_TT_FRACTION_NO_TABLE;
  // A solve that keeps every candidate in one stage, the complete one or
  // -pegtopk all, searches its endgames -pegplies deep.
  peg_args->exhaustive_plies = config->peg_plies;
  // With spread, every endgame is solved for its exact spread, and no play is
  // cut for its win%, so every play's mean spread is exact.
  if (config->peg_rank_spread) {
    peg_args->exact_spread = true;
    peg_args->first_win = false;
    peg_args->first_win_intermediate = false;
    peg_args->early_cutoff = false;
    peg_args->final_stage_cutoff = false;
  }
}

// Parses the leaves<N> candidate set (and "empty", which is leaves0): the
// moves that leave at most N tiles in the bag. Case-insensitive.
static bool config_parse_peg_leaves(const char *str, int *max_tiles_left) {
  if (strings_iequal(str, "empty")) {
    *max_tiles_left = 0;
    return true;
  }
  if (!has_iprefix("leaves", str)) {
    return false;
  }
  const char *digits = str + string_length("leaves");
  if (*digits == '\0') {
    return false;
  }
  int value = 0;
  for (const char *cursor = digits; *cursor; cursor++) {
    if (*cursor < '0' || *cursor > '9' || value > RACK_SIZE * 2) {
      return false;
    }
    value = value * 10 + (*cursor - '0');
  }
  *max_tiles_left = value;
  return true;
}

void config_peg(Config *config, ErrorStack *error_stack) {
  // Free any prior ranking before overwriting it.
  peg_result_destroy(&config->peg_result);
  board_destroy(config->peg_outcomes_board);
  ld_destroy(config->peg_outcomes_ld);
  config->peg_outcomes_board = NULL;
  config->peg_outcomes_ld = NULL;
  if (config->peg_json) {
    config->peg_outcomes_board = board_duplicate(game_get_board(config->game));
    config->peg_outcomes_ld = malloc_or_die(sizeof(*config->peg_outcomes_ld));
    *config->peg_outcomes_ld = *game_get_ld(config->game);
    config->peg_outcomes_ld->name =
        string_duplicate(ld_get_name(game_get_ld(config->game)));
  }
  PegArgs peg_args;
  config_fill_peg_args(config, &peg_args);
  peg_args.poll = config->peg_poll;

  // The positionals: the candidate set, then the moves to add to it and
  // protect (or, for "only", the moves that are the set). `peg resume` reuses
  // the last solve's, so its checkpoint matches.
  const char *set_str = config_get_parg_value(config, ARG_TOKEN_PEG, 0);
  const char *moves_str = config_get_parg_value(config, ARG_TOKEN_PEG, 1);
  const bool resume = set_str && strings_iequal(set_str, "resume");
  if (resume && moves_str) {
    error_stack_push(error_stack, ERROR_STATUS_PEG_RESUME_TAKES_NO_MOVES,
                     string_duplicate("peg resume takes no moves: it resumes "
                                      "the last solve with its own"));
    return;
  }
  if (resume) {
    set_str = config->peg_last_set_str;
    moves_str = config->peg_last_moves_str;
  } else {
    free(config->peg_last_set_str);
    free(config->peg_last_moves_str);
    config->peg_last_set_str = set_str ? string_duplicate(set_str) : NULL;
    config->peg_last_moves_str = moves_str ? string_duplicate(moves_str) : NULL;
  }
  if (config->peg_json && config->peg_show_outcomes) {
    if (!config->peg_checkpoint) {
      config->peg_checkpoint = peg_checkpoint_create();
    }
    peg_args.checkpoint = config->peg_checkpoint;
    peg_args.resume = resume;
  }
  bool only = false;
  if (set_str) {
    int max_tiles_left = 0;
    if (strings_iequal(set_str, "all")) {
      peg_args.limit_tiles_left = false;
    } else if (strings_iequal(set_str, "only")) {
      only = true;
    } else if (config_parse_peg_leaves(set_str, &max_tiles_left)) {
      peg_args.limit_tiles_left = true;
      peg_args.max_tiles_left = max_tiles_left;
    } else {
      error_stack_push(
          error_stack, ERROR_STATUS_PEG_INVALID_CANDIDATE_SET,
          get_formatted_string(
              "peg's first argument is the candidate set -- all, empty, "
              "leaves<N>, only or resume -- not '%s'. To add moves and "
              "protect them, give them second (peg leaves1 %s); to solve "
              "only them, peg only %s",
              set_str, set_str, set_str));
      return;
    }
  }
  if (only && !moves_str) {
    error_stack_push(error_stack, ERROR_STATUS_PEG_ONLY_NEEDS_MOVES,
                     string_duplicate("peg only needs the moves to solve, "
                                      "e.g. peg only 8D.WORD,11J.MEH"));
    return;
  }
  ValidatedMoves *listed_vms = NULL;
  const Move **listed_moves = NULL;
  int n_listed = 0;
  if (moves_str) {
    listed_vms = config_parse_peg_move_list(config, moves_str, &listed_moves,
                                            &n_listed, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    for (int move_idx = 0; move_idx < n_listed; move_idx++) {
      if (move_get_type(listed_moves[move_idx]) == GAME_EVENT_EXCHANGE) {
        error_stack_push(error_stack, ERROR_STATUS_PEG_EXCHANGE_IN_MOVE_LIST,
                         string_duplicate("an exchange is not a pre-endgame "
                                          "move: the bag is too small"));
        free(listed_moves);
        validated_moves_destroy(listed_vms);
        return;
      }
    }
  }
  if (only) {
    peg_args.only_moves = listed_moves;
    peg_args.n_only_moves = n_listed;
  } else {
    peg_args.protect_moves = listed_moves;
    peg_args.n_protect_moves = n_listed;
  }

  peg_solve(&peg_args, &config->peg_result, error_stack);

  free(listed_moves);
  validated_moves_destroy(listed_vms);
}

void impl_peg(Config *config, ErrorStack *error_stack) {
  // PEG makes its own endgame table, as large as the endgame solver's, which
  // the solver keeps between solves: free the solver's first, so the two
  // never take memory at once. An analysis of several games otherwise held
  // both, half the memory, from an endgame turn to the next game's pre-endgame
  // turn. The next endgame solve makes its table again.
  endgame_results_lock(config->endgame_results, ENDGAME_RESULT_DISPLAY);
  endgame_results_reset(config->endgame_results);
  endgame_ctx_destroy(config->endgame_ctx);
  config->endgame_ctx = NULL;
  endgame_results_unlock(config->endgame_results, ENDGAME_RESULT_DISPLAY);

  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot run peg without lexicon"));
    return;
  }
  cpthread_mutex_lock(&config->peg_status_mutex);
  config_init_game(config);
  // The poll stays for the config's life, as status reads it from another
  // thread: each solve resets it rather than replacing it.
  peg_poll_arm(config->peg_poll);
  cpthread_mutex_unlock(&config->peg_status_mutex);
  config_peg(config, error_stack);
}

// Writes the untruncated peg chart to data/pegcharts/outcomes_<ts>.txt, where
// <ts> is the current wall-clock time down to microseconds. Returns the path
// (caller frees) or NULL on failure.
static char *config_write_peg_chart_file(const char *contents) {
  (void)cfile_mkdir("data");
  (void)cfile_mkdir("data/pegcharts");
  TimeSpec now;
  ctimer_clock_gettime_realtime(&now);
  struct tm local;
  char stamp[32] = "00000000_000000";
  if (cfile_localtime(now.tv_sec, &local)) {
    stamp[strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", &local)] = '\0';
  }
  char *path = get_formatted_string("data/pegcharts/outcomes_%s_%06ld.txt",
                                    stamp, (long)(now.tv_nsec / 1000));
  ErrorStack *error_stack = error_stack_create();
  write_string_to_file(path, "wb", contents, error_stack);
  const bool ok = error_stack_is_empty(error_stack);
  error_stack_destroy(error_stack);
  if (!ok) {
    free(path);
    return NULL;
  }
  return path;
}

// Renders the peg result for display, its ranking's first max_rows rows (0 =
// every play). When the outcomes column truncates any cell at the configured
// width/line caps, writes the full chart, every play with unlimited lines, to
// a data/pegcharts/ file and embeds its path above the table.
static char *config_peg_display_table(const Config *config,
                                      const PegResult *result, PegPoll *poll,
                                      int max_rows) {
  const int width = config->peg_out_width;
  const int lines = config->peg_out_lines;
  bool truncated = false;
  char *display =
      peg_result_get_string(result, config->game, config->peg_show_outcomes,
                            poll, max_rows, width, lines,
                            /*trunc_note=*/NULL, &truncated);
  if (!truncated) {
    return display;
  }
  free(display);
  char *full = peg_result_get_string(
      result, config->game, config->peg_show_outcomes, poll,
      /*max_rows=*/0, width, /*out_max_lines=*/0, NULL, NULL);
  char *path = config_write_peg_chart_file(full);
  free(full);
  char *note =
      path != NULL
          ? get_formatted_string("untruncated chart written to: %s", path)
          : NULL;
  char *out = peg_result_get_string(result, config->game,
                                    config->peg_show_outcomes, poll, max_rows,
                                    width, lines, note, /*out_truncated=*/NULL);
  free(note);
  free(path);
  return out;
}

static char *config_peg_display(const Config *config, const PegResult *result,
                                PegPoll *poll, int max_rows) {
  char *table = config_peg_display_table(config, result, poll, max_rows);
  if (!config->peg_json || !peg_poll_is_armed(config->peg_poll)) {
    return table;
  }
  char *json = peg_poll_get_json(config->peg_poll, config->game);
  char *output = get_formatted_string("peginfo %s\n%s", json, table);
  free(json);
  free(table);
  return output;
}

char *config_get_peg_outcomes(Config *config, const char *move) {
  return config->peg_outcomes_board
             ? peg_poll_outcomes_json(config->peg_poll,
                                      config->peg_outcomes_board,
                                      config->peg_outcomes_ld, move)
             : string_duplicate("null");
}

char *status_peg(Config *config) {
  cpthread_mutex_lock(&config->peg_status_mutex);
  if (!peg_poll_is_armed(config->peg_poll)) {
    cpthread_mutex_unlock(&config->peg_status_mutex);
    return string_duplicate("peg results are not yet initialized.\n");
  }
  // While the command runs its thread is writing the result, and the poll is
  // all another thread may read, even once the poll says the solve is done.
  const thread_control_status_t status =
      thread_control_get_status(config->thread_control);
  const bool running = status == THREAD_CONTROL_STATUS_STARTED ||
                       status == THREAD_CONTROL_STATUS_USER_INTERRUPT;
  char *display =
      config_peg_display(config, running ? NULL : &config->peg_result,
                         config->peg_poll, PEG_DISPLAY_ROWS);
  cpthread_mutex_unlock(&config->peg_status_mutex);
  return display;
}

// Autoplay

// Sets up the PlayChooser of player_index on num_threads threads, with
// sims_at_once sims, each with a census of its own, running at the same time.
// How it searches comes from PlayChooser's own settings alone: ordinary ones,
// such as -rlamc and -numplays, do not count. What describes the player or a
// good result is shared with ordinary play: the lexicon, leaves, PAT and
// utility weights, and the inference's margin and temperatures. The caller
// sets what depends on the game: the clock or fixed time, the overtime period,
// the challenges and the seed.
static void config_fill_play_chooser_strategy(const Config *config,
                                              int player_index, int num_threads,
                                              int sims_at_once,
                                              PlayChooserStrategy *strategy) {
  const bool is_player_one = player_index == 0;
  *strategy = (PlayChooserStrategy){
      .win_pcts = config->win_pcts,
      .num_threads = num_threads,
      .utility_w_winpct = is_player_one ? config->p1_utility_w_winpct
                                        : config->p2_utility_w_winpct,
      .utility_w_spread = is_player_one ? config->p1_utility_w_spread
                                        : config->p2_utility_w_spread,
      .utility_spread_scale = is_player_one ? config->p1_utility_spread_scale
                                            : config->p2_utility_spread_scale,
      .cube_style = config->cube_styles[player_index],
      .pat_rollout_disabled = players_data_get_pat_rollout_disabled(
          config->players_data, player_index),
      .pat_rollout_disabled_classes_mask =
          players_data_get_pat_rollout_disabled_classes_mask(
              config->players_data, player_index),
      .pat_rollout_exact = players_data_get_pat_rollout_exact(
          config->players_data, player_index),
      .sim_census_rollout_sims_at_once = sims_at_once,
  };
  InferenceArgs *inference_args = &strategy->sim_inference_args;
  infer_args_fill(inference_args, /*leave_list_capacity=*/0,
                  is_player_one ? config->p1_eq_margin_inference
                                : config->p2_eq_margin_inference,
                  /*game_history=*/NULL, /*game=*/NULL, num_threads,
                  /*parent_worker_thread_index=*/0, /*print_interval=*/0,
                  config->thread_control, /*use_game_history=*/false,
                  /*use_inference_cutoff_optimization=*/true,
                  /*target_index=*/0, /*target_score=*/0, /*target_num_exch=*/0,
                  /*target_played_tiles=*/NULL, /*target_known_rack=*/NULL,
                  /*nontarget_known_rack=*/NULL);
  inference_args->temperature = is_player_one
                                    ? config->p1_inference_temperature
                                    : config->p2_inference_temperature;
  config_set_inference_temperatures(config, inference_args);
  inference_args->cube_trust =
      config->player_inference_cube_trust[player_index];
  play_chooser_strategy_apply_settings(
      strategy, &config->play_chooser_settings[player_index]);
  if (strategy->use_book && config->opening_book != NULL) {
    // Checked once here: the check hashes the lexicon's word graph.
    GameArgs game_args;
    config_fill_game_args(config, &game_args);
    Game *game = game_create(&game_args);
    if (opening_book_matches_game(config->opening_book, game, player_index)) {
      strategy->opening_book = config->opening_book;
    }
    game_destroy(game);
  }
}

void config_fill_player_play_chooser_strategy(const Config *config,
                                              int player_index,
                                              PlayChooserStrategy *strategy) {
  config_fill_play_chooser_strategy(config, player_index, config->num_threads,
                                    /*sims_at_once=*/1, strategy);
}

void config_fill_autoplay_args(const Config *config,
                               AutoplayArgs *autoplay_args,
                               autoplay_t autoplay_type,
                               const char *num_games_or_min_rack_targets,
                               int games_before_force_draw_start,
                               const char *const *forced_racks,
                               int num_forced_racks) {
  autoplay_args->type = autoplay_type;
  autoplay_args->num_games_or_min_rack_targets = num_games_or_min_rack_targets;
  autoplay_args->games_before_force_draw_start = games_before_force_draw_start;
  autoplay_args->forced_racks = forced_racks;
  autoplay_args->num_forced_racks = num_forced_racks;
  autoplay_args->leavegen_max_games = config->leavegen_max_games;
  autoplay_args->leavegen_write_files = config->leavegen_write_files;
  autoplay_args->move_observer =
      config->task_watch ? task_watch_observe_move : NULL;
  autoplay_args->move_observer_data = config->task_watch;
  // A seat with no cap of its own keeps -numplays' display count.
  for (int player_index = 0; player_index < 2; player_index++) {
    autoplay_args->position_play_caps[player_index] =
        config->position_play_caps[player_index] > 0
            ? config->position_play_caps[player_index]
            : config->max_num_display_plays;
  }
  autoplay_args->use_game_pairs = config_get_use_game_pairs(config);
  autoplay_args->inference_carry = config->inference_carry;
  for (int player_index = 0; player_index < 2; player_index++) {
    const ConfigInferenceSteer *steer =
        &config->player_inference_steer[player_index];
    autoplay_args->inference_steer_racks[player_index] =
        config_get_player_inference_steer_racks(config, player_index);
    autoplay_args->inference_steer_rollouts[player_index] = steer->rollouts;
    autoplay_args->inference_steer_max_bag[player_index] = steer->max_bag;
    autoplay_args->inference_cube_trust[player_index] =
        config->player_inference_cube_trust[player_index];
  }
  autoplay_args->human_readable = config_get_human_readable(config);
  autoplay_args->print_boards = config->print_boards;
  autoplay_args->print_results = !config->contribute_task;
  autoplay_args->print_interval = config->print_interval;
  autoplay_args->seed = config->seed;
  autoplay_args->thread_control = config_get_thread_control(config);
  autoplay_args->data_paths = config_get_data_paths(config);
  autoplay_args->game_string_options = config->game_string_options;
  config_fill_game_args(config, autoplay_args->game_args);
  autoplay_args->multi_threading_mode = config->multi_threading_mode;
  autoplay_args->cutoff = config->cutoff;
  const double play_chooser_time_ms[2] = {config->p1_play_chooser_time_ms,
                                          config->p2_play_chooser_time_ms};
  for (int player_index = 0; player_index < 2; player_index++) {
    autoplay_args->use_play_chooser[player_index] =
        autoplay_type == AUTOPLAY_TYPE_DEFAULT &&
        play_chooser_time_ms[player_index] >= 0.0;
    autoplay_args->time_control_seconds[player_index] =
        autoplay_args->use_play_chooser[player_index]
            ? play_chooser_time_ms[player_index] / 1000.0
            : 0.0;
  }
  autoplay_args->overtime_penalty_points = config->overtime_penalty_points;
  autoplay_args->overtime_period_seconds = config->overtime_period_ms / 1000.0;
  // Solving is per player. Autoplay gives each solve its share of the run's
  // threads once it knows how many games it plays at once, which the
  // multi-threading mode below decides.
  autoplay_args->solver_settings[0] = config->solver_settings[0];
  autoplay_args->solver_settings[1] = config->solver_settings[1];
  autoplay_args->movegen_budget[0] = config->p1_movegen_budget;
  autoplay_args->movegen_budget[1] = config->p2_movegen_budget;
  // Leave and PAT generation learn from every turn, and a declined double
  // would cut games short.
  autoplay_args->cube_limit = autoplay_type == AUTOPLAY_TYPE_DEFAULT
                                  ? config->cube_limit
                                  : CUBE_LIMIT_OFF;
  autoplay_args->cube_styles[0] = config->cube_styles[0];
  autoplay_args->cube_styles[1] = config->cube_styles[1];
  autoplay_args->replay_cube_limit = CUBE_LIMIT_OFF;
  autoplay_args->replay_cube_styles = config->compared_cube_styles;
  autoplay_args->use_book[0] = config->p1_use_book;
  autoplay_args->use_book[1] = config->p2_use_book;
  autoplay_args->opening_book = config->opening_book;
  autoplay_args->static_until_bag = config->autoplay_static_bag;
  autoplay_args->total_num_threads = config->num_threads;
  autoplay_args->solver_tt_fraction_of_mem = config->tt_fraction_of_mem;

  autoplay_args->num_threads = config->num_threads;
  int num_worker_threads_per_sim = 1;
  const bool any_player_uses_play_chooser =
      autoplay_args->use_play_chooser[0] || autoplay_args->use_play_chooser[1];
  if (autoplay_args->multi_threading_mode ==
          MULTI_THREADING_MODE_INTRA_GAME_PARALLELISM &&
      (config->p1_sim_plies > 0 || config->p2_sim_plies > 0 ||
       any_player_uses_play_chooser)) {
    autoplay_args->num_threads = 1;
    num_worker_threads_per_sim = config->num_threads;
  }

  // Autoplay with inference must populate the following InferenceArgs fields
  // that are left unset here.
  // At startup:
  //  - game
  //  - parent_worker_thread_index;
  // For each move:
  //  - target_index
  //  - target_score
  //  - int target_num_exch
  //  - target_played_tiles
  //  - target_known_rack
  //  - nontarget_known_rack
  //  - previous play exists
  InferenceArgs p1_inference_args = {0};
  if (config->p1_sim_with_inference) {
    infer_args_fill(&p1_inference_args, 0, config->p1_eq_margin_inference, NULL,
                    NULL, num_worker_threads_per_sim, 0, config->print_interval,
                    config->thread_control, false, true, 0, 0, 0, NULL, NULL,
                    NULL);
    p1_inference_args.temperature = config->p1_inference_temperature;
    config_set_inference_temperatures(config, &p1_inference_args);
    p1_inference_args.steer_racks = autoplay_args->inference_steer_racks[0];
    p1_inference_args.steer_rollouts =
        autoplay_args->inference_steer_rollouts[0];
    p1_inference_args.steer_max_bag = autoplay_args->inference_steer_max_bag[0];
  }
  InferenceArgs p2_inference_args = {0};
  if (config->p2_sim_with_inference) {
    infer_args_fill(&p2_inference_args, 0, config->p2_eq_margin_inference, NULL,
                    NULL, num_worker_threads_per_sim, 0, config->print_interval,
                    config->thread_control, false, true, 0, 0, 0, NULL, NULL,
                    NULL);
    p2_inference_args.temperature = config->p2_inference_temperature;
    config_set_inference_temperatures(config, &p2_inference_args);
    p2_inference_args.steer_racks = autoplay_args->inference_steer_racks[1];
    p2_inference_args.steer_rollouts =
        autoplay_args->inference_steer_rollouts[1];
    p2_inference_args.steer_max_bag = autoplay_args->inference_steer_max_bag[1];
  }

  // Autoplay with sims must populate the following SimArgs fields that are left
  // unset here.
  // At startup:
  //  - move list
  //  - inference results
  //  - parent_worker_thread_index;
  // For each game:
  //  - seed
  // For each move:
  //  - game

  sim_args_fill(
      config->p1_sim_plies, /*move_list=*/NULL, config->p1_num_plays,
      /*known_opp_rack=*/NULL, config->win_pcts, /*inference_results=*/NULL,
      config->thread_control, /*game=*/NULL, config->p1_sim_with_inference,
      /*use_heat_map=*/false,
      /*num_threads=*/num_worker_threads_per_sim, /*print_interval=*/0,
      config->p1_num_plays, config->shplies,
      /*seed=*/0, config->p1_max_iterations, config->p1_min_play_iterations,
      config->p1_stop_cond_pct, config->p1_threshold,
      config->p1_time_limit_seconds, config->p1_sampling_rule, config->cutoff,
      config->p1_utility_w_winpct, config->p1_utility_w_spread,
      config->p1_utility_spread_scale, config->p1_sim_margin_forecast,
      &p1_inference_args, &autoplay_args->p1_sim_args);
  autoplay_args->p1_sim_args.bai_options.prune_options =
      config->player_prune_options[0];
  autoplay_args->p1_sim_args.bag_cycle = config->p1_sim_bag_cycle;
  config_set_sim_args_lamc(&config->p1_lamc_args, config->p1_sim_lamc,
                           &autoplay_args->p1_sim_args);
  config_set_sim_args_rlamc(
      config, &config->p1_sim_rlamc, config->p1_min_play_iterations_set,
      config->p1_time_limit_set, &autoplay_args->p1_sim_args);
  autoplay_args->p1_sim_args.finish_endgame = config->p1_sim_finish;
  autoplay_args->p1_sim_args.belief_sim =
      config->inference_belief ? config->belief_sim : NULL;

  sim_args_fill(
      config->p2_sim_plies, /*move_list=*/NULL, config->p2_num_plays,
      /*known_opp_rack=*/NULL, config->win_pcts,
      /*inference_results=*/NULL, config->thread_control,
      /*game=*/NULL, config->p2_sim_with_inference, /*use_heat_map=*/false,
      /*num_threads=*/num_worker_threads_per_sim, /*print_interval=*/0,
      config->p2_num_plays, config->shplies,
      /*seed=*/0, config->p2_max_iterations, config->p2_min_play_iterations,
      config->p2_stop_cond_pct, config->p2_threshold,
      config->p2_time_limit_seconds, config->p2_sampling_rule, config->cutoff,
      config->p2_utility_w_winpct, config->p2_utility_w_spread,
      config->p2_utility_spread_scale, config->p2_sim_margin_forecast,
      &p2_inference_args, &autoplay_args->p2_sim_args);
  autoplay_args->p2_sim_args.bai_options.prune_options =
      config->player_prune_options[1];
  autoplay_args->p2_sim_args.bag_cycle = config->p2_sim_bag_cycle;
  config_set_sim_args_lamc(&config->p2_lamc_args, config->p2_sim_lamc,
                           &autoplay_args->p2_sim_args);
  config_set_sim_args_rlamc(
      config, &config->p2_sim_rlamc, config->p2_min_play_iterations_set,
      config->p2_time_limit_set, &autoplay_args->p2_sim_args);
  autoplay_args->p2_sim_args.finish_endgame = config->p2_sim_finish;
  autoplay_args->p2_sim_args.belief_sim =
      config->inference_belief ? config->belief_sim : NULL;

  config_set_sim_args_pat_rollout(config, 0, &autoplay_args->p1_sim_args);
  config_set_sim_args_pat_rollout(config, 1, &autoplay_args->p2_sim_args);
  const int census_holders = config_get_autoplay_census_holders(autoplay_args);
  config_set_sim_args_autoplay_census(config, census_holders,
                                      &autoplay_args->p1_sim_args);
  config_set_sim_args_autoplay_census(config, census_holders,
                                      &autoplay_args->p2_sim_args);

  autoplay_args->pat_label_plies = config->pat_label_plies;

  for (int player_index = 0; player_index < 2; player_index++) {
    config_fill_play_chooser_strategy(
        config, player_index, num_worker_threads_per_sim, census_holders,
        &autoplay_args->play_chooser_strategies[player_index]);
  }
}

void config_set_contribute_run(Config *config, TaskWatch *watch,
                               const char *settings_path) {
  config->task_watch = watch;
  config->contribute_settings_path = settings_path;
}

// Tells whoever watches a contribute run what the task's games are played
// with, once the task's settings are loaded, and whether its games are played
// by searching players one at a time.
static void config_tell_watch_rules(const Config *config, bool one_at_a_time) {
  if (!config->task_watch) {
    return;
  }
  const int plies[2] = {config->p1_sim_plies, config->p2_sim_plies};
  // At 0 or more, PlayChooser plays: on a clock, or untimed on a budget of
  // move generations as birdtest's players are.
  const double play_chooser_time_ms[2] = {config->p1_play_chooser_time_ms,
                                          config->p2_play_chooser_time_ms};
  char *players[2];
  for (int player_index = 0; player_index < 2; player_index++) {
    if (play_chooser_time_ms[player_index] >= 0.0) {
      players[player_index] = string_duplicate("PlayChooser");
    } else if (plies[player_index] > 0) {
      players[player_index] =
          get_formatted_string("%d-ply sim", plies[player_index]);
    } else {
      players[player_index] = string_duplicate("static");
    }
  }
  StringBuilder *variant = string_builder_create();
  string_builder_add_game_variant(variant, config->game_variant);
  task_watch_set_rules(config->task_watch,
                       players_data_get_data_name(config->players_data,
                                                  PLAYERS_DATA_TYPE_KWG, 0),
                       board_layout_get_name(config->board_layout),
                       ld_get_name(config->ld), string_builder_peek(variant),
                       players[0], players[1], one_at_a_time);
  string_builder_destroy(variant);
  free(players[0]);
  free(players[1]);
}

void config_autoplay(const Config *config, AutoplayResults *autoplay_results,
                     autoplay_t autoplay_type,
                     const char *num_games_or_min_rack_targets,
                     int games_before_force_draw_start,
                     const char *const *forced_racks, int num_forced_racks,
                     const char *pat_gen_output_name, ErrorStack *error_stack) {
  AutoplayArgs args;
  GameArgs game_args;
  args.game_args = &game_args;
  config_fill_autoplay_args(
      config, &args, autoplay_type, num_games_or_min_rack_targets,
      games_before_force_draw_start, forced_racks, num_forced_racks);
  args.pat_gen_output_name = pat_gen_output_name;
  if ((autoplay_results_get_options(autoplay_results) &
       autoplay_results_build_option(AUTOPLAY_RECORDER_TYPE_CUBE_STYLES)) !=
      0) {
    // That recorder has the cube, and the games are played without it.
    args.replay_cube_limit = args.cube_limit;
    args.cube_limit = CUBE_LIMIT_OFF;
  }
  // Static players' games are over too soon to be worth recording unasked,
  // even on one thread.
  const bool any_player_searches =
      config->p1_sim_plies > 0 || config->p2_sim_plies > 0 ||
      args.use_play_chooser[0] || args.use_play_chooser[1];
  config_tell_watch_rules(config, any_player_searches && args.num_threads == 1);
  autoplay(&args, autoplay_results, error_stack);
}

void config_fill_autoplay_player_sim_args(const Config *config,
                                          int player_index, SimArgs *sim_args) {
  AutoplayArgs args;
  GameArgs game_args;
  args.game_args = &game_args;
  config_fill_autoplay_args(config, &args, AUTOPLAY_TYPE_DEFAULT, "1", 0, NULL,
                            0);
  *sim_args = player_index == 0 ? args.p1_sim_args : args.p2_sim_args;
}

// Says why there are no belief networks, if there are none and it was not said.
static void config_tell_no_belief_sim(Config *config) {
  if (config->belief_sim_untold != NULL) {
    thread_control_print(config_get_thread_control(config),
                         config->belief_sim_untold);
    free(config->belief_sim_untold);
    config->belief_sim_untold = NULL;
  }
}

// Loads the belief networks of the players' lexicon
// (belief_sim.h) unless they are the ones held. When the game is not one the
// networks fit, or the lexicon has none, the sims infer as they do with the
// option off, and unless it is auto a line says so: once for each lexicon and
// game the networks are looked for with, not at every command. Players with
// different lexica both use the first one's: the networks have no words of
// their own, and read each game's moves in its players' lexica.
//
// The play chooser looks for them too, whatever -ibelief says (see
// config_fill_choose_strategy). is_quiet: there is nothing to say without them.
static void config_find_belief_sim(Config *config, bool is_quiet) {
  if (config->ld == NULL) {
    return;
  }
  const char *lexicon_names[2];
  for (int player_index = 0; player_index < 2; player_index++) {
    lexicon_names[player_index] = players_data_get_data_name(
        config->players_data, PLAYERS_DATA_TYPE_KWG, player_index);
    if (lexicon_names[player_index] == NULL) {
      return;
    }
  }
  const char *layout_name = board_layout_get_name(config->board_layout);
  char *key = get_formatted_string(
      "%s|%s|%s|%s|%s|%d", config->data_paths ? config->data_paths : "",
      lexicon_names[0], lexicon_names[1], ld_get_name(config->ld),
      layout_name ? layout_name : "", (int)config->game_variant);
  if (config->belief_sim_key != NULL &&
      strings_equal(key, config->belief_sim_key)) {
    free(key);
    if (!is_quiet) {
      config_tell_no_belief_sim(config);
    }
    return;
  }
  free(config->belief_sim_key);
  config->belief_sim_key = key;
  belief_sim_destroy(config->belief_sim);
  config->belief_sim = NULL;
  free(config->belief_sim_unavailable);
  config->belief_sim_unavailable = NULL;
  free(config->belief_sim_untold);
  config->belief_sim_untold = NULL;
  char *reason = NULL;
  if (!strings_equal(ld_get_name(config->ld),
                     ENGLISH_LETTER_DISTRIBUTION_NAME) ||
      config->game_variant != GAME_VARIANT_CLASSIC ||
      (layout_name != NULL && !board_layout_is_name_default(layout_name))) {
    reason = string_duplicate("the networks are of classic English games "
                              "on the standard board");
  } else {
    ErrorStack *load_errors = error_stack_create();
    config->belief_sim =
        belief_sim_create(config->data_paths, lexicon_names[0], load_errors);
    if (config->belief_sim == NULL) {
      reason = error_stack_get_string_and_reset(load_errors);
      config->belief_sim_unavailable =
          get_formatted_string("no belief networks for %s", lexicon_names[0]);
    }
    error_stack_destroy(load_errors);
  }
  if (reason != NULL) {
    config->belief_sim_untold = get_formatted_string(
        "ibelief: no belief inference for %s, so sims infer as they do "
        "with ibelief off: %s\n",
        lexicon_names[0], reason);
    if (!is_quiet) {
      config_tell_no_belief_sim(config);
    }
    if (config->belief_sim_unavailable == NULL) {
      config->belief_sim_unavailable = get_formatted_string(
          "no belief networks for %s: %s", lexicon_names[0], reason);
    }
    free(reason);
  }
}

// The play chooser strategy of the choose and decidechallenge commands for
// player_index: PlayChooser's own choices, but where its own settings (-pc...)
// say otherwise, as in autoplay, on the configuration's threads and with the
// win% and spread weights and the inference margin, temperatures and trust in
// the cube of the analysis settings. Its own plays are searched under the
// configuration's thread control, so stopping the command ends a search with
// its best play so far. It takes the time limits as they are, zero for none
// given.
static void config_fill_choose_strategy(Config *config, int player_index,
                                        PlayChooserStrategy *strategy) {
  const PlayChooserSettings *settings =
      &config->play_chooser_settings[player_index];
  config_fill_play_chooser_strategy(config, player_index, config->num_threads,
                                    /*sims_at_once=*/1, strategy);
  strategy->overtime_period_seconds = config->overtime_period_ms / 1000.0;
  strategy->enable_challenges = true;
  strategy->utility_w_winpct = config->utility_w_winpct;
  strategy->utility_w_spread = config->utility_w_spread;
  strategy->utility_spread_scale = config->utility_spread_scale;
  strategy->sim_inference_args.equity_margin = config->eq_margin_inference;
  strategy->sim_inference_args.temperature = config->inference_temperature;
  strategy->sim_inference_args.cube_trust = config->inference_cube_trust;
  if (play_chooser_settings_get_switch(settings, PLAY_CHOOSER_SETTING_PC_BELIEF,
                                       /*auto_value=*/true)) {
    config_find_belief_sim(
        config, play_chooser_settings_is_auto(settings,
                                              PLAY_CHOOSER_SETTING_PC_BELIEF));
    strategy->sim_belief = config->belief_sim;
  }
  strategy->seed = config->seed;
  strategy->thread_control = config->thread_control;
}

// Whether the position allows choosing a play, with the win percentages the
// chooser's sims need loaded.
static bool config_check_choose_position(Config *config,
                                         ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot choose a play without lexicon"));
    return false;
  }
  if (game_over(config->game)) {
    error_stack_push(error_stack, ERROR_STATUS_COMMIT_GAME_OVER,
                     string_duplicate("the game is over"));
    return false;
  }
  config_load_win_pcts(config, error_stack);
  return error_stack_is_empty(error_stack);
}

static double config_parse_seconds(const char *text, ErrorStack *error_stack) {
  const double seconds = string_to_double(text, error_stack);
  if (error_stack_is_empty(error_stack) && !(seconds >= 0.0)) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_DOUBLE_ARG_OUT_OF_BOUNDS,
        get_formatted_string("'%s' isn't a number of seconds", text));
  }
  return seconds;
}

// The command's value_index'th value as a number of seconds, 0 when it is
// not given.
static double config_get_seconds_arg(const Config *config,
                                     arg_token_t arg_token, int value_index,
                                     ErrorStack *error_stack) {
  const char *text = config_get_parg_value(config, arg_token, value_index);
  return text == NULL ? 0.0 : config_parse_seconds(text, error_stack);
}

// Reads player_index's clock into the timer from the command's values at
// value_index on: the seconds used and in all, and an optional increment.
// Returns whether it was given one.
static bool config_load_clock_args(const Config *config, arg_token_t arg_token,
                                   int value_index, int player_index,
                                   GameTimer *game_timer,
                                   double *increment_seconds,
                                   ErrorStack *error_stack) {
  game_timer_reset(game_timer, 0.0);
  if (config_get_parg_value(config, arg_token, value_index) == NULL) {
    return false;
  }
  if (config_get_parg_value(config, arg_token, value_index + 1) == NULL) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_INSUFFICIENT_NUMBER_OF_VALUES,
        string_duplicate("a clock needs its used and total seconds"));
    return false;
  }
  game_timer->seconds_used[player_index] =
      config_get_seconds_arg(config, arg_token, value_index, error_stack);
  game_timer->time_per_player_seconds[player_index] =
      config_get_seconds_arg(config, arg_token, value_index + 1, error_stack);
  *increment_seconds =
      config_get_seconds_arg(config, arg_token, value_index + 2, error_stack);
  return true;
}

// The position before the last play of the player on turn's opponent, for
// the chooser to infer from, or NULL: when there is none, or it was
// challenged off and told nothing. The caller destroys it. *move_out is that
// play.
static Game *config_game_before_opponent_move(Config *config,
                                              const Move **move_out,
                                              ErrorStack *error_stack) {
  GameHistory *game_history = config->game_history;
  const int num_played = game_history_get_num_played_events(game_history);
  const int move_index =
      game_history_get_most_recent_move_event_index(game_history);
  if (move_index < 0 || game_event_get_player_index(
                            game_history_get_event(game_history, move_index)) ==
                            game_get_player_on_turn_index(config->game)) {
    return NULL;
  }
  for (int event_idx = move_index + 1; event_idx < num_played; event_idx++) {
    if (game_event_get_type(game_history_get_event(game_history, event_idx)) ==
        GAME_EVENT_PHONY_TILES_RETURNED) {
      return NULL;
    }
  }
  Game *game_before_move = game_duplicate(config->game);
  game_play_n_events(game_history, game_before_move, move_index, false,
                     error_stack);
  if (!error_stack_is_empty(error_stack)) {
    game_destroy(game_before_move);
    return NULL;
  }
  *move_out = validated_moves_get_move(
      game_event_get_vms(game_history_get_event(game_history, move_index)), 0);
  return game_before_move;
}

// Reads the seconds of the choose command's untimed searches into the strategy:
// one number for all, or a sim's, a pre-endgame solve's and an endgame solve's,
// separated by commas.
static void
config_load_choose_seconds(const Config *config,
                           // cppcheck-suppress constParameterPointer
                           PlayChooserStrategy *strategy,
                           ErrorStack *error_stack) {
  StringSplitter *values = split_string(
      config_get_parg_value(config, ARG_TOKEN_CHOOSE, 0), ',', false);
  const int num_values = string_splitter_get_number_of_items(values);
  double *const seconds[] = {&strategy->fixed_seconds_per_move,
                             &strategy->fixed_peg_seconds,
                             &strategy->fixed_endgame_seconds};
  const int max_values = (int)(sizeof(seconds) / sizeof(seconds[0]));
  if (num_values != 1 && num_values != max_values) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_INSUFFICIENT_NUMBER_OF_VALUES,
        string_duplicate("choose takes one number of seconds, or a sim's, a "
                         "pre-endgame's and an endgame's"));
  }
  for (int value_idx = 0; value_idx < num_values && value_idx < max_values &&
                          error_stack_is_empty(error_stack);
       value_idx++) {
    *seconds[value_idx] = config_parse_seconds(
        string_splitter_get_item(values, value_idx), error_stack);
  }
  string_splitter_destroy(values);
}

void impl_choose(Config *config, ErrorStack *error_stack) {
  config->has_chosen_move = false;
  config->chosen_move_seconds = 0.0;
  if (!config_check_choose_position(config, error_stack)) {
    return;
  }
  Game *game = config->game;
  const int player_index = game_get_player_on_turn_index(game);
  GameTimer game_timer;
  double increment_seconds = 0.0;
  const bool timed =
      config_load_clock_args(config, ARG_TOKEN_CHOOSE, 1, player_index,
                             &game_timer, &increment_seconds, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  PlayChooserStrategy strategy;
  config_fill_choose_strategy(config, player_index, &strategy);
  if (timed) {
    strategy.game_timer = &game_timer;
    strategy.increment_seconds = increment_seconds;
  } else {
    config_load_choose_seconds(config, &strategy, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }
  config->chosen_move_seconds =
      play_chooser_get_seconds_for_move(&strategy, game);
  PlayChooser *play_chooser = play_chooser_create(&strategy);
  const Move *previous_move = NULL;
  Game *game_before_move =
      config_game_before_opponent_move(config, &previous_move, error_stack);
  if (game_before_move != NULL) {
    play_chooser_set_previous_move(play_chooser, game_before_move,
                                   previous_move);
    // The chooser lasts this one play, so its inference of the opponent's
    // carries over from their earlier plays through the game history, in the
    // tables the config keeps between commands: up to date already with the
    // opponent's play before, when it was inferred for the last choose.
    play_chooser_set_game_history(
        play_chooser, config->game_history,
        strategy.sim_inference_carry ? config->inference_carry_tables : NULL);
  }
  if (error_stack_is_empty(error_stack)) {
    play_chooser_choose_move(play_chooser, game, &config->chosen_move,
                             error_stack);
    config->has_chosen_move = error_stack_is_empty(error_stack);
    config->choose_report = *play_chooser_get_report(play_chooser);
  }
  if (game_before_move != NULL) {
    game_destroy(game_before_move);
  }
  play_chooser_destroy(play_chooser);
}

void impl_challenge_decide(Config *config, ErrorStack *error_stack) {
  config->challenge_move_is_phony = false;
  config->challenge_should_challenge = false;
  if (!config_check_choose_position(config, error_stack)) {
    return;
  }
  const double seconds = config_get_seconds_arg(
      config, ARG_TOKEN_CHALLENGE_DECIDE, 1, error_stack);
  GameTimer game_timer;
  double increment_seconds = 0.0;
  const Game *game = config->game;
  const int player_index = game_get_player_on_turn_index(game);
  const bool timed = config_load_clock_args(config, ARG_TOKEN_CHALLENGE_DECIDE,
                                            2, 1 - player_index, &game_timer,
                                            &increment_seconds, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  char *move_text = snoprune_moves_to_space_format(
      config_get_parg_value(config, ARG_TOKEN_CHALLENGE_DECIDE, 0));
  ValidatedMoves *vms =
      validated_moves_create(game, player_index, move_text,
                             /*allow_phonies=*/true,
                             /*allow_playthrough=*/true, error_stack);
  free(move_text);
  if (!error_stack_is_empty(error_stack)) {
    validated_moves_destroy(vms);
    return;
  }
  // The challenger knows only the play's tiles of the rack on turn: the rest
  // go back to the bag and are drawn again at random, unless the bag is
  // empty, when the rack is all the unseen tiles and they know it.
  Game *game_before_move = game_duplicate(game);
  const Move *move = validated_moves_get_move(vms, 0);
  if (bag_get_letters(game_get_bag(game_before_move)) > 0 &&
      move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
    const int ld_size = ld_get_size(config->ld);
    Rack leave;
    rack_set_dist_size_and_reset(&leave, ld_size);
    get_leave_for_move(move, game, &leave);
    Rack played;
    rack_set_dist_size_and_reset(&played, ld_size);
    rack_copy(&played, player_get_rack(game_get_player(game, player_index)));
    rack_subtract_using_floor_zero(&played, &leave);
    return_rack_to_bag(game_before_move, player_index);
    if (draw_rack_from_bag(game_before_move, player_index, &played)) {
      draw_to_full_rack(game_before_move, player_index);
    }
  }
  PlayChooserStrategy strategy;
  config_fill_choose_strategy(config, 1 - player_index, &strategy);
  strategy.challenge_decision_seconds = timed ? 0.0 : seconds;
  if (timed) {
    strategy.game_timer = &game_timer;
    strategy.increment_seconds = increment_seconds;
  }
  PlayChooser *play_chooser = play_chooser_create(&strategy);
  ChallengeDecision decision;
  play_chooser_decide_challenge(play_chooser, game_before_move, move, &decision,
                                error_stack);
  if (error_stack_is_empty(error_stack)) {
    config->challenge_move_is_phony = decision.move_is_phony;
    config->challenge_should_challenge = decision.should_challenge;
  }
  play_chooser_destroy(play_chooser);
  game_destroy(game_before_move);
  validated_moves_destroy(vms);
}

const Move *config_get_chosen_move(const Config *config) {
  return config->has_chosen_move ? &config->chosen_move : NULL;
}

const PlayChooserReport *config_get_choose_report(const Config *config) {
  return config->has_chosen_move ? &config->choose_report : NULL;
}

double config_get_chosen_move_seconds(const Config *config) {
  return config->chosen_move_seconds;
}

bool config_get_challenge_decision(const Config *config,
                                   bool *should_challenge) {
  *should_challenge = config->challenge_should_challenge;
  return config->challenge_move_is_phony;
}

// The choose command's result: the play in UCGI form, its score and the
// seconds it was given.
static char *config_chosen_move_string(const Config *config) {
  if (!config->has_chosen_move) {
    return empty_string();
  }
  StringBuilder *sb = string_builder_create();
  string_builder_add_ucgi_move(sb, &config->chosen_move,
                               game_get_board(config->game), config->ld);
  string_builder_add_formatted_string(
      sb, " %d %.1f\n", equity_to_int(move_get_score(&config->chosen_move)),
      config->chosen_move_seconds);
  char *text = string_builder_dump(sb, NULL);
  string_builder_destroy(sb);
  return text;
}

// The decidechallenge command's result: valid, challenge or accept.
static char *config_challenge_decision_string(const Config *config) {
  const char *verdict = "valid";
  if (config->challenge_move_is_phony) {
    verdict = config->challenge_should_challenge ? "challenge" : "accept";
  }
  return get_formatted_string("%s\n", verdict);
}

void impl_autoplay(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot autoplay without lexicon"));
    return;
  }

  if (config->p1_sim_plies > 0 || config->p2_sim_plies > 0 ||
      config->p1_play_chooser_time_ms >= 0.0 ||
      config->p2_play_chooser_time_ms >= 0.0) {
    config_load_win_pcts(config, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }

  autoplay_results_set_options(
      config->autoplay_results,
      config_get_parg_value(config, ARG_TOKEN_AUTOPLAY, 0), error_stack);

  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  const char *num_games_str =
      config_get_parg_value(config, ARG_TOKEN_AUTOPLAY, 1);

  config_autoplay(config, config->autoplay_results, AUTOPLAY_TYPE_DEFAULT,
                  num_games_str, 0, /*forced_racks=*/NULL,
                  /*num_forced_racks=*/0, /*pat_gen_output_name=*/NULL,
                  error_stack);
}

char *status_autoplay(Config *config) {
  AutoplayResults *autoplay_results = config->autoplay_results;
  if (!autoplay_results) {
    return string_duplicate("autoplay has not been initialized");
  }
  return autoplay_results_get_status(autoplay_results);
}

// Conversion

void config_fill_conversion_args(const Config *config, ConversionArgs *args) {
  args->conversion_type_string =
      config_get_parg_value(config, ARG_TOKEN_CONVERT, 0);
  args->data_paths = config_get_data_paths(config);
  args->input_and_output_name =
      config_get_parg_value(config, ARG_TOKEN_CONVERT, 1);
  args->ld_name = config_get_parg_value(config, ARG_TOKEN_CONVERT, 2);
  // The XS conversions' third and fourth arguments (see xs_convert); NULL
  // for every other conversion.
  args->klv_name = config_get_parg_value(config, ARG_TOKEN_CONVERT, 3);
  args->wmp_name = config_get_parg_value(config, ARG_TOKEN_CONVERT, 4);
  args->num_threads = config_get_num_threads(config);
}

void config_convert(const Config *config, ConversionResults *results,
                    ErrorStack *error_stack) {
  ConversionArgs args;
  config_fill_conversion_args(config, &args);
  convert(&args, results, error_stack);
}

void impl_convert(Config *config, ErrorStack *error_stack) {
  conversion_results_set_report(config->conversion_results, NULL);
  config_convert(config, config->conversion_results, error_stack);
  const char *report =
      conversion_results_get_report(config->conversion_results);
  if (report != NULL) {
    thread_control_print(config->thread_control, report);
  }
}

// Leave Gen

void impl_leave_gen(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
        string_duplicate("cannot generate leaves without lexicon"));
    return;
  }

  if (!players_data_get_is_shared(config->players_data,
                                  PLAYERS_DATA_TYPE_KWG) ||
      !players_data_get_is_shared(config->players_data,
                                  PLAYERS_DATA_TYPE_KLV)) {
    error_stack_push(
        error_stack, ERROR_STATUS_LEAVE_GEN_DIFFERENT_LEXICA_OR_LEAVES,
        string_duplicate("cannot generate leaves with different lexica or "
                         "different leaves for the players"));
    return;
  }

  autoplay_results_set_options(config->autoplay_results, "games", error_stack);

  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  const char *min_rack_targets_str =
      config_get_parg_value(config, ARG_TOKEN_LEAVE_GEN, 0);

  const char *games_before_force_draw_start_str =
      config_get_parg_value(config, ARG_TOKEN_LEAVE_GEN, 1);
  int games_before_force_draw_start;
  string_to_int_or_push_error("games before force draw start",
                              games_before_force_draw_start_str, 0, INT_MAX,
                              ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS,
                              &games_before_force_draw_start, error_stack);

  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // A hand-run leavegen never restricts which racks are eligible to be
  // forced as rare: every rack is, as rack_list_create's unrestricted mode
  // expects. Only a contribute leave_generation task, whose forced racks
  // come from the server in its request, passes a restriction.
  config_autoplay(config, config->autoplay_results, AUTOPLAY_TYPE_LEAVE_GEN,
                  min_rack_targets_str, games_before_force_draw_start,
                  /*forced_racks=*/NULL, /*num_forced_racks=*/0,
                  /*pat_gen_output_name=*/NULL, error_stack);
}

// Census

void impl_census(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot run a census without lexicon"));
    return;
  }
  config_init_game(config);
  const char *recipe = config_get_parg_value(config, ARG_TOKEN_CENSUS, 0);
  const char *output_name = config_get_parg_value(config, ARG_TOKEN_CENSUS, 1);
  const char *start = config_get_parg_value(config, ARG_TOKEN_CENSUS, 2);
  bool null_start = true;
  bool table_only = false;
  if (start) {
    if (strings_equal(start, "leaves")) {
      null_start = false;
    } else if (strings_equal(start, "table")) {
      null_start = false;
      table_only = true;
    } else if (!strings_equal(start, "null")) {
      error_stack_push(
          error_stack, ERROR_STATUS_CENSUS_MALFORMED_RECIPE,
          get_formatted_string(
              "the census starts from 'null' or 'leaves' or writes only a "
              "'table', not '%s'",
              start));
      return;
    }
  }
  char *default_output_name = NULL;
  if (!output_name) {
    default_output_name = get_formatted_string(
        "%s_census",
        kwg_get_name(player_get_kwg(game_get_player(config->game, 0))));
    output_name = default_output_name;
  }
  const CensusGenArgs args = {
      .game = config->game,
      .recipe = recipe,
      .output_name = output_name,
      .data_paths = config->data_paths,
      .seed = config_get_seed(config),
      .number_of_threads = config_get_num_threads(config),
      .null_start = null_start,
      .table_only = table_only,
      .thread_control = config->thread_control,
  };
  census_gen(&args, error_stack);
  free(default_output_name);
}

// Leave Blend

void impl_leave_blend(const Config *config, ErrorStack *error_stack) {
  const char *weight_str =
      config_get_parg_value(config, ARG_TOKEN_LEAVE_BLEND, 2);
  const double weight = string_to_double(weight_str, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  leave_blend(config->data_paths,
              config_get_parg_value(config, ARG_TOKEN_LEAVE_BLEND, 0),
              config_get_parg_value(config, ARG_TOKEN_LEAVE_BLEND, 1), weight,
              config_get_parg_value(config, ARG_TOKEN_LEAVE_BLEND, 3),
              error_stack);
}

// PAT Gen

void impl_pat_gen(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
        string_duplicate("cannot generate PAT weights without lexicon"));
    return;
  }

  // The feature scans read cross sets at cross index 0, which requires
  // both players to share a lexicon; the trained weights object must also
  // be shared so one regression trains one set of weights.
  if (!players_data_get_is_shared(config->players_data,
                                  PLAYERS_DATA_TYPE_KWG)) {
    error_stack_push(
        error_stack, ERROR_STATUS_PAT_GEN_UNSHARED_DATA,
        string_duplicate("cannot generate PAT weights with different "
                         "lexica for the players"));
    return;
  }

  PATWeights *pat = players_data_get_pat(config->players_data, 0);
  if (pat && pat != players_data_get_pat(config->players_data, 1)) {
    error_stack_push(error_stack, ERROR_STATUS_PAT_GEN_UNSHARED_DATA,
                     string_duplicate("cannot generate PAT weights when the "
                                      "players have different weights loaded"));
    return;
  }
  if (!pat) {
    // Bootstrap from zero weights shared by both players. Ownership
    // transfers to players_data.
    char *bootstrap_name =
        get_formatted_string("%s_pat", ld_get_name(config_get_ld(config)));
    pat = pat_create_zeroed(bootstrap_name);
    pat_set_combine_gamma(pat, PAT_TRAINING_COMBINE_GAMMA);
    free(bootstrap_name);
    players_data_set_data(config->players_data, PLAYERS_DATA_TYPE_PAT, 0, pat);
    players_data_set_data(config->players_data, PLAYERS_DATA_TYPE_PAT, 1, pat);
    players_data_set_is_shared(config->players_data, PLAYERS_DATA_TYPE_PAT,
                               true);
  }
  pat_prepare_hook_flex(pat, players_data_get_kwg(config->players_data, 0),
                        config_get_ld(config));
  pat_prepare_utility(pat, config->data_paths, config_get_ld(config),
                      error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  autoplay_results_set_options(config->autoplay_results, "games", error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  const char *games_per_gen_str =
      config_get_parg_value(config, ARG_TOKEN_PAT_GEN, 0);
  const char *output_name = config_get_parg_value(config, ARG_TOKEN_PAT_GEN, 1);
  if (!output_name) {
    output_name = pat_get_name(pat);
  }

  config_autoplay(config, config->autoplay_results, AUTOPLAY_TYPE_PAT_GEN,
                  games_per_gen_str, 0, /*forced_racks=*/NULL,
                  /*num_forced_racks=*/0, output_name, error_stack);
}

// Inference temperature fit

// How each player chooses its plays, for the fitted table's header. The
// caller frees.
static char *config_players_summary(const Config *config) {
  StringBuilder *sb = string_builder_create();
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    const int plies = config_get_player_sim_plies(config, player_idx);
    string_builder_add_formatted_string(
        sb, "%sp%d ", player_idx == 0 ? "" : ", ", player_idx + 1);
    if (plies > 0) {
      const bool infers = player_idx == 0 ? config->p1_sim_with_inference
                                          : config->p2_sim_with_inference;
      string_builder_add_formatted_string(
          sb, "sim %d plies %llu iterations%s", plies,
          (unsigned long long)config_get_player_max_iterations(config,
                                                               player_idx),
          infers ? " with inference" : "");
    } else {
      string_builder_add_string(sb, "static");
    }
  }
  return string_builder_dump_and_destroy(sb, NULL);
}

void impl_inference_temperature_fit(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot fit inference temperatures "
                                      "without lexicon"));
    return;
  }
  const char *num_games_str =
      config_get_parg_value(config, ARG_TOKEN_INFERENCE_TEMPERATURE_FIT, 0);
  int number_of_games;
  string_to_int_or_push_error("games", num_games_str, 1, INT_MAX,
                              ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG,
                              &number_of_games, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  if (config->p1_sim_plies > 0 || config->p2_sim_plies > 0 ||
      config->p1_play_chooser_time_ms >= 0.0 ||
      config->p2_play_chooser_time_ms >= 0.0) {
    config_load_win_pcts(config, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }
  autoplay_results_set_options(config->autoplay_results, "games", error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_init_game(config);
  const char *leaves_name = players_data_get_data_name(
      config->players_data, PLAYERS_DATA_TYPE_KLV, 0);
  const char *output_name =
      config_get_parg_value(config, ARG_TOKEN_INFERENCE_TEMPERATURE_FIT, 1);
  char *default_output_name = NULL;
  if (!output_name) {
    default_output_name = get_formatted_string(
        "%s%s", leaves_name, LEAVES_INFERENCE_TEMPERATURES_SUFFIX);
    output_name = default_output_name;
  }
  AutoplayArgs autoplay_args;
  GameArgs game_args;
  autoplay_args.game_args = &game_args;
  config_fill_autoplay_args(config, &autoplay_args, AUTOPLAY_TYPE_DEFAULT,
                            num_games_str, 0, /*forced_racks=*/NULL,
                            /*num_forced_racks=*/0);
  autoplay_args.pat_gen_output_name = NULL;
  autoplay_args.print_results = false;
  autoplay_args.cube_limit = CUBE_LIMIT_OFF;
  char *players_summary = config_players_summary(config);
  const LetterDistribution *ld = config_get_ld(config);
  const InferenceTemperatureFitArgs args = {
      .autoplay_args = &autoplay_args,
      .autoplay_results = config->autoplay_results,
      .output_name = output_name,
      .data_paths = config->data_paths,
      .lexicon_name = players_data_get_data_name(config->players_data,
                                                 PLAYERS_DATA_TYPE_KWG, 0),
      .leaves_name = leaves_name,
      .ld_name = ld_get_name(ld),
      .players_summary = players_summary,
      .number_of_games = number_of_games,
      .seed = config_get_seed(config),
      .starting_bag_size = ld_get_total_tiles(ld) - (2 * (RACK_SIZE)),
      .thread_control = config->thread_control,
  };
  inference_temperature_fit(&args, error_stack);
  free(players_summary);
  free(default_output_name);
}

// Pre-endgame fit

void impl_peg_fit(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot fit pre-endgame adjustments "
                                      "without lexicon"));
    return;
  }
  int number_of_games;
  string_to_int_or_push_error(
      "games", config_get_parg_value(config, ARG_TOKEN_PEG_FIT, 0), 1, INT_MAX,
      ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG, &number_of_games,
      error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  int rollouts_per_class;
  string_to_int_or_push_error(
      "rollouts", config_get_parg_value(config, ARG_TOKEN_PEG_FIT, 1), 1,
      INT_MAX, ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG, &rollouts_per_class,
      error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  int endgame_plies;
  string_to_int_or_push_error(
      "endgame plies", config_get_parg_value(config, ARG_TOKEN_PEG_FIT, 2), 0,
      MAX_VARIANT_LENGTH, ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG,
      &endgame_plies, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  // The most tiles a fitted play leaves in the bag, which sets the table's
  // length.
  int tiles_left = PEG_ADJUST_STANDARD_VALUES_LENGTH - RACK_SIZE - 1;
  const char *tiles_left_arg =
      config_get_parg_value(config, ARG_TOKEN_PEG_FIT, 4);
  if (tiles_left_arg) {
    string_to_int_or_push_error("tiles left", tiles_left_arg, 0,
                                PEG_ADJUST_MAX_VALUES_LENGTH - RACK_SIZE - 1,
                                ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG,
                                &tiles_left, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }
  // Self-play fits the one table both players play with.
  if (players_data_get_peg_adjust(config->players_data, 0) !=
      players_data_get_peg_adjust(config->players_data, 1)) {
    error_stack_push(error_stack, ERROR_STATUS_PEG_FIT_DIFFERENT_TABLES,
                     string_duplicate("cannot fit pre-endgame adjustments "
                                      "when the players have different "
                                      "adjustments loaded"));
    return;
  }
  config_init_game(config);
  const char *output_name = config_get_parg_value(config, ARG_TOKEN_PEG_FIT, 3);
  char *default_output_name = NULL;
  if (!output_name) {
    default_output_name = config_lexicon_peg_adjust_name(
        kwg_get_name(player_get_kwg(game_get_player(config->game, 0))));
    output_name = default_output_name;
  }
  const PegFitArgs args = {
      .game = config->game,
      .number_of_games = number_of_games,
      .rollouts_per_class = rollouts_per_class,
      .endgame_plies = endgame_plies,
      .number_of_values = RACK_SIZE + tiles_left + 1,
      .tt_fraction_of_mem = config->tt_fraction_of_mem,
      .output_name = output_name,
      .data_paths = config->data_paths,
      .seed = config_get_seed(config),
      .number_of_threads = config_get_num_threads(config),
      .thread_control = config->thread_control,
  };
  peg_fit(&args, error_stack);
  free(default_output_name);
}

// Create

// This only implements creating a klv for now.
void impl_create_data(const Config *config, ErrorStack *error_stack) {
  const char *create_type_str =
      config_get_parg_value(config, ARG_TOKEN_CREATE_DATA, 0);

  if (has_iprefix(create_type_str, "klv")) {
    const char *klv_name_str =
        config_get_parg_value(config, ARG_TOKEN_CREATE_DATA, 1);
    const char *ld_name_arg =
        config_get_parg_value(config, ARG_TOKEN_CREATE_DATA, 2);
    LetterDistribution *ld = config_get_ld(config);
    if (ld_name_arg) {
      ld = ld_create(config_get_data_paths(config), ld_name_arg, error_stack);
      if (!error_stack_is_empty(error_stack)) {
        return;
      }
    }

    if (!ld) {
      error_stack_push(
          error_stack, ERROR_STATUS_CREATE_DATA_MISSING_LETTER_DISTRIBUTION,
          get_formatted_string("cannot create %s without letter distribution",
                               create_type_str));
      return;
    }

    KLV *klv = klv_create_empty(ld, klv_name_str);
    klv_write(klv, config_get_data_paths(config), klv_name_str, error_stack);
    klv_destroy(klv);
    if (ld_name_arg) {
      ld_destroy(ld);
    }
  } else {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_CREATE_DATA_TYPE,
        get_formatted_string("data creation not supported for type %s",
                             create_type_str));
  }
}

// Show game

char *impl_show_game(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot show game without lexicon"));
    return empty_string();
  }

  config_init_game(config);

  // Create string builder to hold the game display
  StringBuilder *game_string = string_builder_create();

  // Add the game to the string builder
  string_builder_add_game(config->game, NULL, config->game_string_options,
                          config->game_history, game_string);

  // Get the string and destroy the builder
  char *result = string_builder_dump_and_destroy(game_string, NULL);

  return result;
}

void execute_show_game(Config *config, ErrorStack *error_stack) {
  char *result = impl_show_game(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    thread_control_print(config->thread_control, result);
  }
  free(result);
}

char *str_api_show_game(Config *config, ErrorStack *error_stack) {
  return impl_show_game(config, error_stack);
}

// The game as shgame shows it, for shgame typed while a command runs. It only
// reads the game: config_init_game would update it under the running command.
// NULL when there is no game yet.
char *config_show_game_while_running(const Config *config) {
  if (!config->game) {
    return NULL;
  }
  StringBuilder *game_string = string_builder_create();
  string_builder_add_game(config->game, NULL, config->game_string_options,
                          config->game_history, game_string);
  return string_builder_dump_and_destroy(game_string, NULL);
}

// Show moves

// Parses a board coordinate string in vertical ("d12") or horizontal ("12d")
// notation into 0-indexed row and col. Returns true on success.
static bool parse_move_coord(const char *str, int *row, int *col,
                             ErrorStack *error_stack) {
  int len = (int)strlen(str);
  if (len < 2) {
    return false;
  }
  if (isalpha((unsigned char)str[0])) {
    // Vertical notation: single letter then digits (e.g. "d12")
    for (int i = 1; i < len; i++) {
      if (!isdigit((unsigned char)str[i])) {
        return false;
      }
    }
    *col = tolower((unsigned char)str[0]) - 'a';
    *row = string_to_int(str + 1, error_stack) - 1;
    if (!error_stack_is_empty(error_stack)) {
      return false;
    }
    return true;
  }
  if (isdigit((unsigned char)str[0])) {
    // Horizontal notation: digits then single letter (e.g. "12d")
    int i = 1;
    while (i < len && isdigit((unsigned char)str[i])) {
      i++;
    }
    if (i >= len || i != len - 1 || !isalpha((unsigned char)str[i])) {
      return false;
    }
    char row_str[BOARD_DIM];
    memcpy(row_str, str, (size_t)i);
    row_str[i] = '\0';
    *row = string_to_int(row_str, error_stack) - 1;
    if (!error_stack_is_empty(error_stack)) {
      return false;
    }
    *col = tolower((unsigned char)str[i]) - 'a';
    return true;
  }
  return false;
}

// The GameEvent for the turn the game is currently positioned to play next
// (i.e. wherever "goto"/"next"/"prev" navigation last left
// num_played_events), or NULL if that turn's event doesn't exist yet (we're
// at the live frontier, past the end of recorded history). This is where
// per-turn results (see config_save_live_results_to_game_event) are looked
// up when nothing's currently live.
//
// This must be the event at index num_played_events, not
// num_played_events - 1: the player on turn right now, at this exact
// position, is whoever is about to play that event, using that event's own
// recorded rack. The event at num_played_events - 1 is the turn that was
// *just* played to reach this position, whose own rack belongs to the
// player who moved before us, not the current on-turn player, so falling
// back to it would show analysis for a rack that no longer matches what's
// on screen.
static const GameEvent *config_get_current_game_event(const Config *config) {
  if (!config->game_history) {
    return NULL;
  }
  const int num_played_events =
      game_history_get_num_played_events(config->game_history);
  const int num_events = game_history_get_num_events(config->game_history);
  if (num_played_events < 0 || num_played_events >= num_events) {
    return NULL;
  }
  return game_history_get_event(config->game_history, num_played_events);
}

// Resolves the move_list/sim_results that count as "the current results"
// right now: whatever's live, or (if nothing's live) whatever was
// generated/simmed for the game event the history is currently positioned
// at, if anything was saved for it. Shared by "shmoves" (so it has
// something to display) and by "commit by index" (so the move it commits
// is guaranteed to be the same move being displayed, even right after
// navigating to a past position with nothing live). Returns false, with
// both outputs left NULL, if there is nothing to fall back to either.
static bool config_resolve_current_moves(const Config *config,
                                         MoveList **out_move_list,
                                         SimResults **out_sim_results) {
  *out_move_list = NULL;
  *out_sim_results = NULL;
  bool use_sim_results =
      sim_results_get_valid_for_current_game_state(config->sim_results);
  MoveList *move_list = config->move_list;
  SimResults *sim_results = config->sim_results;
  const bool have_live_results =
      use_sim_results ||
      (config->move_list && move_list_get_count(config->move_list) > 0);
  if (!have_live_results) {
    const GameEvent *current_event = config_get_current_game_event(config);
    SimResults *event_sim_results =
        current_event ? game_event_get_sim_results(current_event) : NULL;
    MoveList *event_move_list =
        current_event ? game_event_get_move_list(current_event) : NULL;
    if (event_sim_results) {
      use_sim_results = true;
      sim_results = event_sim_results;
    } else if (event_move_list && move_list_get_count(event_move_list) > 0) {
      use_sim_results = false;
      move_list = event_move_list;
    } else {
      return false;
    }
  }
  if (use_sim_results) {
    *out_sim_results = sim_results;
  } else {
    *out_move_list = move_list;
  }
  return true;
}

// Which of a move list shmoves and threats show, from the command's
// arguments (see shmoves' help): how many, and those at a square, starting
// with some letters, or exchanges and passes only.
typedef struct MoveDisplayArgs {
  int max_num_display_plays;
  int filter_row;
  int filter_col;
  bool exclude_tile_placement_moves;
  MachineLetter prefix_mls[BOARD_DIM];
  int prefix_len;
} MoveDisplayArgs;

static void config_load_move_display_args(const Config *config,
                                          arg_token_t arg_token,
                                          MoveDisplayArgs *display_args,
                                          ErrorStack *error_stack) {
  display_args->max_num_display_plays = config->max_num_display_plays;
  display_args->filter_row = -1;
  display_args->filter_col = -1;
  display_args->exclude_tile_placement_moves = false;
  display_args->prefix_len = 0;

  const char *arg0 = config_get_parg_value(config, arg_token, 0);
  const char *arg1 = config_get_parg_value(config, arg_token, 1);
  const char *prefix_str = NULL;
  if (arg0) {
    int coord_row;
    int coord_col;
    bool is_coord = parse_move_coord(arg0, &coord_row, &coord_col, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    if (is_coord) {
      if (coord_row < 0 || coord_row >= BOARD_DIM || coord_col < 0 ||
          coord_col >= BOARD_DIM) {
        error_stack_push(
            error_stack, ERROR_STATUS_CONFIG_LOAD_MOVE_COORDS_OUT_OF_BOUNDS,
            get_formatted_string("move filter coordinate '%s' is out of bounds",
                                 arg0));
        return;
      }
      display_args->filter_row = coord_row;
      display_args->filter_col = coord_col;
      if (arg1) {
        prefix_str = arg1;
      }
    } else if (strings_equal(arg0, "-")) {
      display_args->exclude_tile_placement_moves = true;
      if (arg1) {
        prefix_str = arg1;
      }
    } else {
      // Check if arg0 is all digits (a max count)
      bool all_digits = true;
      for (int i = 0; arg0[i]; i++) {
        if (!isdigit((unsigned char)arg0[i])) {
          all_digits = false;
          break;
        }
      }
      if (all_digits) {
        string_to_int_or_push_error(
            "max num display plays", arg0, 1, INT_MAX,
            ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS,
            &display_args->max_num_display_plays, error_stack);
        if (!error_stack_is_empty(error_stack)) {
          return;
        }
      } else {
        prefix_str = arg0;
      }
    }
  }

  if (prefix_str) {
    display_args->prefix_len = ld_str_to_mls(
        config->ld, prefix_str, false, display_args->prefix_mls, BOARD_DIM);
    if (display_args->prefix_len < 0) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG,
          get_formatted_string("invalid prefix letters '%s'", prefix_str));
    }
  }
}

// The game shown beside a move list when show_game_with_moves is set, or NULL.
// The caller frees it.
static char *config_get_board_beside_moves(const Config *config) {
  if (!config->show_game_with_moves) {
    return NULL;
  }
  StringBuilder *game_sb = string_builder_create();
  string_builder_add_game(config->game, NULL, config->game_string_options,
                          config->game_history, game_sb);
  char *game_board_string = string_builder_dump_and_destroy(game_sb, NULL);
  // The board string starts with a leading '\n'; skip it so the board's
  // column-header line aligns with the moves header row.
  if (game_board_string[0] != '\n') {
    return game_board_string;
  }
  char *board_string = string_duplicate(game_board_string + 1);
  free(game_board_string);
  return board_string;
}

// The opening book's record that the last sim showed (see
// config_load_opening_book_moves), as the sim's results would be shown.
static char *config_opening_book_record_string(const Config *config,
                                               ErrorStack *error_stack) {
  MoveDisplayArgs display_args;
  config_load_move_display_args(config, ARG_TOKEN_SHOW_MOVES, &display_args,
                                error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }
  char *board_string = config_get_board_beside_moves(config);
  char *result = opening_book_record_get_string(
      config->game, config->opening_book, config->opening_book_record,
      config->move_list, display_args.max_num_display_plays, config->shplies,
      !config->human_readable, config->show_bu, board_string);
  free(board_string);
  return result;
}

char *impl_show_moves_or_sim_results(const Config *config,
                                     ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot show game without lexicon"));
    return empty_string();
  }
  if (!config->game) {
    error_stack_push(error_stack, ERROR_STATUS_NO_MOVES_TO_SHOW,
                     string_duplicate("no moves to show"));
    return empty_string();
  }

  if (config->opening_book_record != NULL) {
    return config_opening_book_record_string(config, error_stack);
  }

  MoveList *display_move_list = NULL;
  SimResults *display_sim_results = NULL;
  if (!config_resolve_current_moves(config, &display_move_list,
                                    &display_sim_results)) {
    error_stack_push(error_stack, ERROR_STATUS_NO_MOVES_TO_SHOW,
                     string_duplicate("no moves to show"));
    return empty_string();
  }
  const bool use_sim_results = display_sim_results != NULL;

  MoveDisplayArgs display_args;
  config_load_move_display_args(config, ARG_TOKEN_SHOW_MOVES, &display_args,
                                error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }
  char *board_string = config_get_board_beside_moves(config);
  char *result = NULL;
  if (use_sim_results) {
    result = sim_results_get_string(
        config->game, display_sim_results, display_args.max_num_display_plays,
        config->shplies, display_args.filter_row, display_args.filter_col,
        display_args.prefix_mls, display_args.prefix_len,
        display_args.exclude_tile_placement_moves, !config->human_readable,
        config->show_bu, board_string);
  } else {
    result = move_list_get_string(
        display_move_list, game_get_board(config->game), config->ld,
        display_args.max_num_display_plays, display_args.filter_row,
        display_args.filter_col, display_args.prefix_mls,
        display_args.prefix_len, display_args.exclude_tile_placement_moves,
        !config->human_readable, /*show_leave_and_equity=*/true, board_string);
  }
  free(board_string);
  return result;
}

void execute_show_moves_or_sim_results(Config *config,
                                       ErrorStack *error_stack) {
  char *result = impl_show_moves_or_sim_results(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    thread_control_print(config->thread_control, result);
  }
  free(result);
}

char *str_api_show_moves_or_sim_results(Config *config,
                                        ErrorStack *error_stack) {
  return impl_show_moves_or_sim_results(config, error_stack);
}

// Show inference results

char *impl_show_inference(Config *config, ErrorStack *error_stack) {
  if (!config->game) {
    error_stack_push(error_stack, ERROR_STATUS_NO_INFERENCE_TO_SHOW,
                     string_duplicate("no inference results to show"));
    return empty_string();
  }

  InferenceResults *display_inference_results = config->inference_results;
  if (!inference_results_get_valid_for_current_game_state(
          config->inference_results)) {
    // Nothing live to show; fall back to whatever was inferred for the
    // game event the history is currently positioned at, if anything was
    // saved for it.
    const GameEvent *current_event = config_get_current_game_event(config);
    InferenceResults *event_inference_results =
        current_event ? game_event_get_inference_results(current_event) : NULL;
    if (!event_inference_results) {
      error_stack_push(error_stack, ERROR_STATUS_NO_INFERENCE_TO_SHOW,
                       string_duplicate("no inference results to show"));
      return empty_string();
    }
    display_inference_results = event_inference_results;
  }

  const char *max_num_display_leaves_str =
      config_get_parg_value(config, ARG_TOKEN_SHOW_INFERENCE, 0);

  int max_num_display_leaves = config->max_num_display_plays;
  if (max_num_display_leaves_str) {
    string_to_int_or_push_error("max num display leaves",
                                max_num_display_leaves_str, 1, INT_MAX,
                                ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS,
                                &max_num_display_leaves, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return empty_string();
    }
  }

  return inference_result_get_string(display_inference_results, config->ld,
                                     max_num_display_leaves,
                                     !config->human_readable);
}

void execute_show_inference(Config *config, ErrorStack *error_stack) {
  char *result = impl_show_inference(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    thread_control_print(config->thread_control, result);
  }
  free(result);
}

char *str_api_show_inference(Config *config, ErrorStack *error_stack) {
  return impl_show_inference(config, error_stack);
}

// Threats

char *impl_threats(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
        string_duplicate("cannot generate threats without lexicon"));
    return empty_string();
  }
  config_init_game(config);
  // The threat search follows the classic rules: in wordsmog or woadwage it
  // would list plays the variant forbids and miss others it allows.
  if (game_get_variant(config->game) != GAME_VARIANT_CLASSIC) {
    error_stack_push(
        error_stack, ERROR_STATUS_THREATS_UNSUPPORTED_GAME,
        string_duplicate("threats supports only the classic game variant"));
    return empty_string();
  }

  // An optional known opponent rack, or - for none, then an optional count;
  // the first argument is a count when it is all digits.
  const char *arg0 = config_get_parg_value(config, ARG_TOKEN_THREATS, 0);
  const char *arg1 = config_get_parg_value(config, ARG_TOKEN_THREATS, 1);
  const char *known_rack_str = NULL;
  const char *num_threats_str = NULL;
  if (arg0 && is_all_digits_or_empty(arg0)) {
    num_threats_str = arg0;
    if (arg1) {
      error_stack_push(
          error_stack, ERROR_STATUS_THREATS_EXTRANEOUS_ARG,
          get_formatted_string("extraneous argument '%s' after the number of "
                               "threats; give the opponent's rack first",
                               arg1));
      return empty_string();
    }
  } else {
    known_rack_str = arg0;
    num_threats_str = arg1;
  }

  // As many threats as are shown: the count given, or -maxnumdplays.
  int num_threats = config->max_num_display_plays;
  if (num_threats_str) {
    string_to_int_or_push_error("number of threats", num_threats_str, 1,
                                INT_MAX,
                                ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS,
                                &num_threats, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return empty_string();
    }
  }
  if (num_threats > CONFIG_MAX_THREATS) {
    num_threats = CONFIG_MAX_THREATS;
  }

  Rack unseen;
  threats_get_unseen_tiles(config->game, &unseen);
  // The known part of the opponent's rack: the one given, none for -, or as
  // simulate does, the opponent's rack in the game, which holds the tiles of
  // it that are known.
  Rack known;
  if (!known_rack_str) {
    rack_copy(&known, player_get_rack(game_get_player(
                          config->game,
                          1 - game_get_player_on_turn_index(config->game))));
  } else {
    rack_set_dist_size_and_reset(&known, ld_get_size(config->ld));
    if (!strings_equal(known_rack_str, "-")) {
      load_rack_or_push_to_error_stack(
          known_rack_str, config->ld,
          ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG, &known, error_stack);
      if (!error_stack_is_empty(error_stack)) {
        return empty_string();
      }
      for (int ml_idx = 0; ml_idx < rack_get_dist_size(&known); ml_idx++) {
        const MachineLetter ml = (MachineLetter)ml_idx;
        if (rack_get_letter(&known, ml) > rack_get_letter(&unseen, ml)) {
          error_stack_push(
              error_stack, ERROR_STATUS_THREATS_OPP_RACK_NOT_IN_BAG,
              get_formatted_string("opponent rack '%s' is not among the "
                                   "unseen tiles",
                                   known_rack_str));
          return empty_string();
        }
      }
    }
  }

  MoveList *threats = move_list_create(num_threats);
  generate_threats(config->game, &unseen, &known, threats);

  char *board_string = config_get_board_beside_moves(config);
  char *result = move_list_get_string(
      threats, game_get_board(config->game), config->ld, num_threats,
      /*filter_row=*/-1, /*filter_col=*/-1, /*prefix_mls=*/NULL,
      /*prefix_len=*/0, /*exclude_tile_placement_moves=*/false,
      !config->human_readable, /*show_leave_and_equity=*/false, board_string);
  free(board_string);
  move_list_destroy(threats);
  return result;
}

void execute_threats(Config *config, ErrorStack *error_stack) {
  char *result = impl_threats(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    thread_control_print(config->thread_control, result);
  }
  free(result);
}

char *str_api_threats(Config *config, ErrorStack *error_stack) {
  return impl_threats(config, error_stack);
}

// Show endgame

char *impl_show_endgame(const Config *config, ErrorStack *error_stack) {
  if (!config->game) {
    error_stack_push(error_stack, ERROR_STATUS_NO_ENDGAME_TO_SHOW,
                     string_duplicate("no endgame results to show"));
    return empty_string();
  }

  EndgameResults *display_endgame_results = config->endgame_results;
  if (!endgame_results_get_valid_for_current_game_state(
          config->endgame_results)) {
    // Nothing live to show; fall back to whatever was solved for the
    // game event the history is currently positioned at, if anything was
    // saved for it.
    const GameEvent *current_event = config_get_current_game_event(config);
    EndgameResults *event_endgame_results =
        current_event ? game_event_get_endgame_results(current_event) : NULL;
    if (!event_endgame_results) {
      error_stack_push(error_stack, ERROR_STATUS_NO_ENDGAME_TO_SHOW,
                       string_duplicate("no endgame results to show"));
      return empty_string();
    }
    display_endgame_results = event_endgame_results;
  }

  const char *pv_index_str =
      config_get_parg_value(config, ARG_TOKEN_SHOW_ENDGAME, 0);
  if (!pv_index_str) {
    return endgame_results_get_string(display_endgame_results, config->game,
                                      config->game_history);
  }

  // Optional pv_index: show a single PV line in full move-by-move detail.
  const int num_pvs = endgame_results_get_num_pvs(display_endgame_results);
  int pv_index;
  string_to_int_or_push_error("pv index", pv_index_str, 1, num_pvs,
                              ERROR_STATUS_ENDGAME_PV_INDEX_OUT_OF_RANGE,
                              &pv_index, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }
  // Convert from 1-indexed user input to 0-indexed internal.
  pv_index--;

  const Game *source_game =
      endgame_results_get_start_game(display_endgame_results);
  if (!source_game) {
    source_game = config->game;
  }

  StringBuilder *sb = string_builder_create();
  string_builder_endgame_single_pv(sb, display_endgame_results, source_game,
                                   config->game_history, pv_index);
  char *result = string_builder_dump_and_destroy(sb, NULL);
  return result;
}

void execute_show_endgame(Config *config, ErrorStack *error_stack) {
  char *result = impl_show_endgame(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    thread_control_print(config->thread_control, result);
  }
  free(result);
}

char *str_api_show_endgame(Config *config, ErrorStack *error_stack) {
  return impl_show_endgame(config, error_stack);
}

// Show PEG

// Shows the PEG result as status shows a running one: the first rows of its
// ranking, PEG_DISPLAY_ROWS of them or as many as the optional argument asks
// ("all" for every play), then the solved plays ranked below them.
char *impl_show_peg(const Config *config, ErrorStack *error_stack) {
  if (!config->game || config->peg_result.last_completed_stage < 0) {
    error_stack_push(error_stack, ERROR_STATUS_NO_PEG_TO_SHOW,
                     string_duplicate("no PEG results to show"));
    return empty_string();
  }
  int max_rows = PEG_DISPLAY_ROWS;
  const char *rows_arg = config_get_parg_value(config, ARG_TOKEN_SHOW_PEG, 0);
  if (rows_arg != NULL) {
    if (strings_iequal(rows_arg, "all")) {
      max_rows = 0;
    } else {
      string_to_int_or_push_error(
          "number of PEG rows", rows_arg, 1, INT_MAX,
          ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS, &max_rows,
          error_stack);
      if (!error_stack_is_empty(error_stack)) {
        return empty_string();
      }
    }
  }
  return config_peg_display(config, &config->peg_result, NULL, max_rows);
}

void execute_show_peg(Config *config, ErrorStack *error_stack) {
  char *result = impl_show_peg(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    thread_control_print(config->thread_control, result);
  }
  free(result);
}

char *str_api_show_peg(Config *config, ErrorStack *error_stack) {
  return impl_show_peg(config, error_stack);
}

// Show heat map

char *impl_show_heat_map(const Config *config, ErrorStack *error_stack) {
  if (!config->game ||
      !sim_results_get_valid_for_current_game_state(config->sim_results)) {
    error_stack_push(error_stack, ERROR_STATUS_NO_HEAT_MAP_TO_SHOW,
                     string_duplicate("no heat map to show"));
    return empty_string();
  }

  const int num_plays = sim_results_get_number_of_plays(config->sim_results);
  const int num_plies = sim_results_get_num_plies(config->sim_results);
  const char *play_index_by_win_pct_str =
      config_get_parg_value(config, ARG_TOKEN_SHOW_HEAT_MAP, 0);

  int play_index_by_win_pct;
  string_to_int_or_push_error("move index", play_index_by_win_pct_str, 1,
                              num_plays,
                              ERROR_STATUS_HEAT_MAP_MOVE_INDEX_OUT_OF_RANGE,
                              &play_index_by_win_pct, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }
  // Convert from 1-indexed user input to 0-indexed internal
  play_index_by_win_pct--;

  const char *ply_index_str = NULL;
  const char *type_str = NULL;

  const char *pos_arg_2 =
      config_get_parg_value(config, ARG_TOKEN_SHOW_HEAT_MAP, 1);
  const char *pos_arg_3 =
      config_get_parg_value(config, ARG_TOKEN_SHOW_HEAT_MAP, 2);

  if (pos_arg_2) {
    if (is_all_digits_or_empty(pos_arg_2)) {
      ply_index_str = pos_arg_2;
    } else {
      type_str = pos_arg_2;
    }
    if (pos_arg_3) {
      if (type_str) {
        error_stack_push(error_stack, ERROR_STATUS_EXTRANEOUS_HEAT_MAP_ARG,
                         string_duplicate("extraneous heat map argument"));
        return empty_string();
      }
      type_str = pos_arg_3;
    }
  }

  int ply_index = 0;

  if (ply_index_str) {
    string_to_int_or_push_error("ply index", ply_index_str, 1, num_plies,
                                ERROR_STATUS_HEAT_MAP_PLY_INDEX_OUT_OF_RANGE,
                                &ply_index, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return empty_string();
    }
    // Convert from 1-indexed user input to 0-indexed internal
    ply_index--;
  }

  // The heat maps are only stored in the actual simmed plays and not the
  // display simmed plays to save space. Therefore, we need to get the actual
  // simmed play from the display simmed play by using the play index by sort
  // type, which is the index of the play in the sim results before it was
  // sorted by win pct.
  const SimmedPlay *display_simmed_play = sim_results_get_display_simmed_play(
      config->sim_results, play_index_by_win_pct);
  const HeatMap *heat_map = simmed_play_get_heat_map(
      sim_results_get_simmed_play(
          config->sim_results,
          simmed_play_get_play_index_by_sort_type(display_simmed_play)),
      ply_index);

  if (!heat_map) {
    error_stack_push(error_stack, ERROR_STATUS_NO_HEAT_MAP_TO_SHOW,
                     string_duplicate("no heat map to show"));
    return empty_string();
  }

  heat_map_t heat_map_type = HEAT_MAP_TYPE_ALL;
  if (type_str) {
    if (has_iprefix(type_str, "all")) {
      heat_map_type = HEAT_MAP_TYPE_ALL;
    } else if (has_iprefix(type_str, "bingos")) {
      heat_map_type = HEAT_MAP_TYPE_BINGO;
    } else {
      error_stack_push(
          error_stack, ERROR_STATUS_HEAT_MAP_UNRECOGNIZED_TYPE,
          get_formatted_string("unrecognized heat map type '%s'", type_str));
      return empty_string();
    }
  }

  char *result = NULL;
  StringBuilder *hm_string = string_builder_create();

  string_builder_add_simmed_play_ply_counts(
      hm_string, game_get_board(config->game), config->ld, display_simmed_play,
      ply_index);

  if (config->game_string_options->board_color ==
      GAME_STRING_BOARD_COLOR_NONE) {
    string_builder_add_heat_map(hm_string, heat_map, heat_map_type,
                                config->max_num_display_plays);
  } else {
    Game *game_dupe = game_duplicate(config->game);
    Move move;
    move_copy(&move, simmed_play_get_move(sim_results_get_display_simmed_play(
                         config->sim_results, play_index_by_win_pct)));
    const int play_on_turn_index = game_get_player_on_turn_index(game_dupe);
    Rack leave;
    get_leave_for_move(&move, game_dupe, &leave);
    play_move_without_drawing_tiles(&move, game_dupe);
    return_rack_to_bag(game_dupe, play_on_turn_index);
    draw_rack_from_bag(game_dupe, play_on_turn_index, &leave);
    string_builder_add_game_with_heat_map(
        game_dupe, NULL, config->game_string_options, config->game_history,
        heat_map, heat_map_type, hm_string);
    game_destroy(game_dupe);
  }
  result = string_builder_dump_and_destroy(hm_string, NULL);

  return result;
}

void execute_show_heat_map(Config *config, ErrorStack *error_stack) {
  char *result = impl_show_heat_map(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    thread_control_print(config->thread_control, result);
  }
  free(result);
}

char *str_api_show_heat_map(Config *config, ErrorStack *error_stack) {
  return impl_show_heat_map(config, error_stack);
}

// Export GCG

void impl_export_internal(Config *config, ErrorStack *error_stack,
                          const char *filename) {
  // Set a default filename if none exists
  if (filename || !game_history_get_gcg_filename(config->game_history)) {
    game_history_set_gcg_filename(config->game_history, filename);
  }

  write_gcg(game_history_get_gcg_filename(config->game_history), config->ld,
            config->game_history, error_stack);
}

// Writes the current game history to a GCG file if autosave is enabled
// and the game history has a filename.
void impl_export_if_autosave(Config *config, ErrorStack *error_stack) {
  if (config->autosave_gcg &&
      game_history_get_gcg_filename(config->game_history)) {
    impl_export_internal(config, error_stack, NULL);
  }
}

char *impl_export(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot export game without lexicon"));
    return empty_string();
  }
  if (game_history_get_num_events(config->game_history) == 0 &&
      game_history_get_last_offer(config->game_history) == CUBE_OFFER_NONE &&
      !game_history_get_initial_cgp(config->game_history)) {
    error_stack_push(error_stack, ERROR_STATUS_EXPORT_NO_GAME_EVENTS,
                     string_duplicate("cannot export an empty game history"));
    return empty_string();
  }
  config_init_game(config);

  impl_export_internal(config, error_stack,
                       config_get_parg_value(config, ARG_TOKEN_EXPORT, 0));

  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }

  return get_formatted_string(
      "Saved GCG file to %s\n",
      game_history_get_gcg_filename(config->game_history));
}

void execute_export(Config *config, ErrorStack *error_stack) {
  char *result = impl_export(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    thread_control_print(config->thread_control, result);
  }
  free(result);
}

char *str_api_export(Config *config, ErrorStack *error_stack) {
  return impl_export(config, error_stack);
}

// Start new game

char *impl_new_game(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
        string_duplicate("cannot create new game without lexicon"));
    return empty_string();
  }
  const char *user_provided_filename =
      config_get_parg_value(config, ARG_TOKEN_NEW_GAME, 0);
  if (config->fg_required && !user_provided_filename) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_MISSING_ARG,
        string_duplicate("cannot create a new game without a filename while "
                         "the fgrequired option is enabled"));
    return empty_string();
  }
  config_init_game(config);
  game_reset(config->game);
  // Nothing analysed for the previous game applies to this one. Left valid,
  // its moves would be committed by index onto the empty board, replayed by
  // heatmap against the new racks, and saved onto this game's first turn.
  config_invalidate_everything(config, false);
  update_game_history_with_config(config);
  if (user_provided_filename) {
    game_history_set_gcg_filename(config->game_history, user_provided_filename);
  }
  impl_export_if_autosave(config, error_stack);
  return empty_string();
}

void execute_new_game(Config *config, ErrorStack *error_stack) {
  char *result = impl_new_game(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    execute_show_game(config, error_stack);
    thread_control_print(config->thread_control, result);
  }
  free(result);
}

char *str_api_new_game(Config *config, ErrorStack *error_stack) {
  return impl_new_game(config, error_stack);
}

// The doubling cube

// Pushes an error if a double at the position the history is at waits for its
// answer, or was declined, so that the player can't do the action.
static void config_check_last_double_allows(const Config *config,
                                            const char *action,
                                            ErrorStack *error_stack) {
  if (!game_history_is_at_last_offer(config->game_history)) {
    return;
  }
  const cube_offer_t offer = game_history_get_last_offer(config->game_history);
  if (offer == CUBE_OFFER_PENDING) {
    error_stack_push(
        error_stack, ERROR_STATUS_NOT_ALLOWED_AFTER_DOUBLE,
        get_formatted_string(
            "cannot %s until the double is accepted or declined", action));
  } else if (offer == CUBE_OFFER_DECLINED) {
    error_stack_push(
        error_stack, ERROR_STATUS_NOT_ALLOWED_AFTER_DOUBLE,
        get_formatted_string(
            "cannot %s in a game that a declined double has ended", action));
  }
}

// Commit move

void config_backup_game_and_history(Config *config) {
  game_destroy(config->game_backup);
  config->game_backup = game_duplicate(config->game);
  game_history_destroy(config->game_history_backup);
  config->game_history_backup = game_history_duplicate(config->game_history);
}

void config_restore_game_and_history(Config *config) {
  game_destroy(config->game);
  config->game = config->game_backup;
  config->game_backup = NULL;
  game_history_destroy(config->game_history);
  config->game_history = config->game_history_backup;
  config->game_history_backup = NULL;
}

// Whether a rack is known to the last tile: a full one, or with an empty bag
// any that the record doesn't mark as having unknown tiles.
static bool end_rack_is_whole(const Rack *rack, int num_unknown_tiles,
                              bool empty_bag) {
  const int num_tiles = rack_get_total_letters(rack);
  return num_unknown_tiles == 0 &&
         (num_tiles == RACK_SIZE ||
          (empty_bag && num_tiles > 0 && num_tiles < RACK_SIZE));
}

// Whether the rack has all the given tiles.
static bool rack_has_tiles(const Rack *rack, const Rack *tiles) {
  Rack rack_left;
  rack_copy(&rack_left, rack);
  return rack_subtract(&rack_left, tiles);
}

// Updates the rack to have at least the tiles that the move places.
static void rack_union_with_placed_tiles(Rack *rack, const Move *move) {
  Rack placed_tiles;
  rack_set_dist_size_and_reset(&placed_tiles, rack_get_dist_size(rack));
  for (int tile_idx = 0; tile_idx < move_get_tiles_length(move); tile_idx++) {
    const MachineLetter tile = move_get_tile(move, tile_idx);
    if (tile != PLAYED_THROUGH_MARKER) {
      rack_add_letter(&placed_tiles,
                      get_is_blanked(tile) ? BLANK_MACHINE_LETTER : tile);
    }
  }
  rack_union(rack, &placed_tiles);
}

// Finds the rack that a player holds at the end of a history whose last turn
// was lost to a challenge: the one set for the end of the game, or that of
// their last pass or lost turn. When the record has only some tiles of that
// one, an older one serves if no tiles were drawn since and it has those.
// Returns false if none is known to the last tile.
static bool find_rack_after_lost_turn(GameHistory *game_history,
                                      const LetterDistribution *ld,
                                      int player_index, bool empty_bag,
                                      Rack *rack) {
  const Rack *rack_to_draw =
      game_history_player_get_rack_to_draw_before_pass_out_game_end(
          game_history, player_index);
  if (end_rack_is_whole(rack_to_draw, 0, empty_bag)) {
    rack_copy(rack, rack_to_draw);
    return true;
  }
  const int num_events = game_history_get_num_events(game_history);
  Rack known_tiles;
  rack_set_dist_size_and_reset(&known_tiles, ld_get_size(ld));
  bool play_came_off = false;
  for (int event_idx = num_events - 1; event_idx >= 0; event_idx--) {
    const GameEvent *event = game_history_get_event(game_history, event_idx);
    if (game_event_get_player_index(event) != player_index) {
      continue;
    }
    const game_event_t event_type = game_event_get_type(event);
    if (event_type == GAME_EVENT_EXCHANGE ||
        (event_type == GAME_EVENT_TILE_PLACEMENT_MOVE && !play_came_off)) {
      return false;
    }
    if (event_type == GAME_EVENT_TILE_PLACEMENT_MOVE) {
      // The tiles of the play that came off, which its rack may not show.
      rack_union_with_placed_tiles(
          &known_tiles, validated_moves_get_move(game_event_get_vms(event), 0));
    }
    play_came_off = event_type == GAME_EVENT_PHONY_TILES_RETURNED;
    if (!play_came_off && event_type != GAME_EVENT_PASS) {
      continue;
    }
    const Rack *event_rack = game_event_get_const_rack(event);
    if (end_rack_is_whole(event_rack,
                          game_event_get_num_unknown_rack_tiles(event),
                          empty_bag)) {
      rack_copy(rack, event_rack);
      return rack_has_tiles(event_rack, &known_tiles);
    }
    rack_union(&known_tiles, event_rack);
  }
  const Rack *initial_rack = game_history_get_unplayed_initial_rack(
      game_history, player_index, num_events);
  if (!initial_rack || !end_rack_is_whole(initial_rack, 0, empty_bag)) {
    return false;
  }
  rack_copy(rack, initial_rack);
  return rack_has_tiles(initial_rack, &known_tiles);
}

// Finds the racks that the players of a game ended by a challenge are penalized
// for, without guessing a tile. Returns the index of a player whose rack isn't
// known, or -1 when both are.
static int find_racks_after_ending_challenge(GameHistory *game_history,
                                             const Game *game, bool empty_bag,
                                             Rack racks[2]) {
  const int ld_size = ld_get_size(game_get_ld(game));
  Rack unseen_tiles;
  rack_set_dist_size_and_reset(&unseen_tiles, ld_size);
  for (int ml = 0; ml < ld_size; ml++) {
    rack_add_letters(&unseen_tiles, ml, bag_get_letter(game_get_bag(game), ml));
  }
  rack_add(&unseen_tiles, player_get_rack(game_get_player(game, 0)));
  rack_add(&unseen_tiles, player_get_rack(game_get_player(game, 1)));
  const int num_unseen_tiles = rack_get_total_letters(&unseen_tiles);
  bool is_known[2];
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    is_known[player_idx] =
        find_rack_after_lost_turn(game_history, game_get_ld(game), player_idx,
                                  empty_bag, &racks[player_idx]);
  }
  if (empty_bag && is_known[0] != is_known[1]) {
    // One player's rack gives the other's.
    const int unknown_player_index = is_known[0] ? 1 : 0;
    is_known[unknown_player_index] =
        rack_subtract(&unseen_tiles, &racks[1 - unknown_player_index]) &&
        end_rack_is_whole(&unseen_tiles, 0, empty_bag);
    rack_copy(&racks[unknown_player_index], &unseen_tiles);
  }
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    if (!is_known[player_idx]) {
      return player_idx;
    }
  }
  if (empty_bag &&
      rack_get_total_letters(&racks[0]) + rack_get_total_letters(&racks[1]) !=
          num_unseen_tiles) {
    return game_get_player_on_turn_index(game);
  }
  return -1;
}

// Plays the played events of the history. With requires_end_racks, it is an
// error for a challenge to end the game while the racks that the players are
// penalized for aren't known. Without it, as when stepping through a record,
// such a game ends with no penalties.
static void config_game_play_events_internal(Config *config,
                                             bool requires_end_racks,
                                             ErrorStack *error_stack) {
  Game *game = config->game;
  GameHistory *game_history = config->game_history;
  game_play_n_events(game_history, game,
                     game_history_get_num_played_events(game_history), true,
                     error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  const int num_events = game_history_get_num_events(game_history);
  const int num_played_events =
      game_history_get_num_played_events(game_history);

  const int player_on_turn_index = game_get_player_on_turn_index(game);
  const Rack *player_off_turn_rack =
      player_get_rack(game_get_player(game, 1 - player_on_turn_index));
  game_history_set_waiting_for_final_pass_or_challenge(
      game_history,
      num_played_events > 0 &&
          game_get_game_end_reason(game) == GAME_END_REASON_STANDARD &&
          game_event_get_type(
              game_history_get_event(game_history, num_played_events - 1)) ==
              GAME_EVENT_TILE_PLACEMENT_MOVE &&
          rack_is_empty(player_off_turn_rack) &&
          bag_is_empty(game_get_bag(game)));

  if (num_events == 0 || num_played_events < num_events ||
      !game_reached_max_scoreless_turns(game) ||
      game_history_contains_end_rack_penalty_event(game_history)) {
    // We have either:
    //
    //  - played into the "middle" of the game history with more events
    //    that have yet to be played, which are either more moves or other end
    //    of game events
    //
    //  - the game has not reached the maximum number of scoreless turns
    //
    //  - the game already has end rack penalty events
    //
    // so there is no need to create the end rack penalty events
    return;
  }

  // Add the consecutive pass rack end penalties for both players.
  //
  // The racks for both players are resolved before either is drawn. When the
  // game ends on consecutive passes with an empty (or nearly empty) bag, the
  // tiles one player must draw are sitting on the other player's rack, so
  // drawing them one player at a time would fail.
  const int first_player_index = game_get_player_on_turn_index(game);
  const LetterDistribution *ld = game_get_ld(game);
  const Rack *racks_to_draw[2] = {NULL, NULL};
  // No tiles are left to draw when the racks can hold all the unseen ones.
  const bool empty_bag =
      bag_get_letters(game_get_bag(game)) +
          rack_get_total_letters(player_get_rack(game_get_player(game, 0))) +
          rack_get_total_letters(player_get_rack(game_get_player(game, 1))) <=
      2 * RACK_SIZE;
  Rack racks_after_challenge[2];
  const bool ended_by_challenge =
      game_event_get_type(game_history_get_event(
          game_history, num_events - 1)) == GAME_EVENT_PHONY_TILES_RETURNED;
  if (ended_by_challenge) {
    const int unknown_player_index = find_racks_after_ending_challenge(
        game_history, game, empty_bag, racks_after_challenge);
    if (unknown_player_index >= 0) {
      if (requires_end_racks) {
        error_stack_push(
            error_stack, ERROR_STATUS_COMMIT_PREVIOUS_PASS_NOT_FOUND,
            get_formatted_string(
                unknown_player_index == player_on_turn_index
                    ? "the challenge ends the game, but the rack that player "
                      "'%s' is penalized for is not fully known; set it with "
                      "the rack command first"
                    : "the challenge ends the game, but the rack that player "
                      "'%s' made the phony from is not fully known; go back to "
                      "the turn before the phony, set the rack with the rack "
                      "command, and commit the phony again first",
                game_history_player_get_name(game_history,
                                             unknown_player_index)));
      }
      return;
    }
  }
  for (int i = 0; i < 2; i++) {
    const int player_index =
        i == 0 ? first_player_index : 1 - first_player_index;
    if (ended_by_challenge) {
      racks_to_draw[i] = &racks_after_challenge[player_index];
      continue;
    }
    const Rack *rack_to_draw_before_pass_out_game_end =
        game_history_player_get_rack_to_draw_before_pass_out_game_end(
            game_history, player_index);
    if (rack_get_dist_size(rack_to_draw_before_pass_out_game_end) != 0) {
      racks_to_draw[i] = rack_to_draw_before_pass_out_game_end;
      continue;
    }
    // Get the rack from the previous pass, even one before an exchange, or from
    // a later lost turn when its rack is known and wasn't exchanged since.
    bool exchanged_since = false;
    for (int j = num_events - 1; j >= 0; j--) {
      const GameEvent *game_event = game_history_get_event(game_history, j);
      if (game_event_get_player_index(game_event) != player_index) {
        continue;
      }
      const game_event_t event_type = game_event_get_type(game_event);
      if (event_type == GAME_EVENT_EXCHANGE) {
        exchanged_since = true;
      }
      if (event_type == GAME_EVENT_PASS ||
          (event_type == GAME_EVENT_PHONY_TILES_RETURNED && !exchanged_since &&
           end_rack_is_whole(game_event_get_const_rack(game_event),
                             game_event_get_num_unknown_rack_tiles(game_event),
                             empty_bag))) {
        racks_to_draw[i] = game_event_get_const_rack(game_event);
        break;
      }
    }
    if (!racks_to_draw[i]) {
      racks_to_draw[i] = game_history_get_unplayed_initial_rack(
          game_history, player_index, num_events);
    }
    if (!racks_to_draw[i]) {
      error_stack_push(
          error_stack, ERROR_STATUS_COMMIT_PREVIOUS_PASS_NOT_FOUND,
          get_formatted_string(
              "did not find expected previous pass for player '%s' when "
              "processing consecutive pass game end penalty",
              game_history_player_get_name(game_history, player_index)));
      return;
    }
  }

  // Both racks go back to the bag before either player draws so that the
  // tiles held by one player are available to the other.
  return_rack_to_bag(game, 0);
  return_rack_to_bag(game, 1);

  for (int i = 0; i < 2; i++) {
    const int player_index =
        i == 0 ? first_player_index : 1 - first_player_index;
    if (!rack_is_drawable(game, player_index, racks_to_draw[i])) {
      StringBuilder *sb = string_builder_create();
      string_builder_add_rack(sb, racks_to_draw[i], ld, false);
      error_stack_push(
          error_stack, ERROR_STATUS_COMMIT_PASS_OUT_RACK_NOT_IN_BAG,
          get_formatted_string(
              "rack to draw before game end pass out '%s' for player '%s'"
              "is not available in the bag",
              string_builder_peek(sb),
              game_history_player_get_name(game_history, player_index)));
      string_builder_destroy(sb);
      return;
    }
    draw_rack_from_bag(game, player_index, racks_to_draw[i]);
  }

  for (int i = 0; i < 2; i++) {
    const int player_index =
        i == 0 ? first_player_index : 1 - first_player_index;
    draw_to_full_rack(game, player_index);
  }

  for (int i = 0; i < 2; i++) {
    const int player_index =
        i == 0 ? first_player_index : 1 - first_player_index;
    const Player *player = game_get_player(game, player_index);
    const Rack *player_rack = player_get_rack(player);
    const Equity end_rack_penalty = calculate_end_rack_penalty(player_rack, ld);
    GameEvent *rack_penalty_event =
        game_history_add_game_event(game_history, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    game_event_set_player_index(rack_penalty_event, player_index);
    game_event_set_type(rack_penalty_event, GAME_EVENT_END_RACK_PENALTY);
    rack_copy(game_event_get_rack(rack_penalty_event), player_rack);
    game_event_set_score_adjustment(rack_penalty_event, end_rack_penalty);
    game_event_set_cumulative_score(
        rack_penalty_event, player_get_score(player) + end_rack_penalty);
    game_event_set_cgp_move_string(rack_penalty_event, NULL);
    game_event_set_move_score(rack_penalty_event, 0);
    game_history_next(game_history, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }
  // Replay the game with the added end rack penalties
  game_play_n_events(game_history, game,
                     // Play to the end
                     game_history_get_num_events(game_history), true,
                     error_stack);
}

// Runs game_play_n_events and then calculates if
// - the consecutive pass game end procedures should be applied
// - the game history needs to wait for the final pass/challenge from the user
// If there are no resulting errors, the move list is reset if it exists
static void config_game_play_events_and_reset(Config *config,
                                              bool requires_end_racks,
                                              ErrorStack *error_stack) {
  config_game_play_events_internal(config, requires_end_racks, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  // Invalidate the moves when moving to a new position
  config_reset_move_list_and_invalidate_sim_results(config);
}

void config_game_play_events(Config *config, ErrorStack *error_stack) {
  config_game_play_events_and_reset(config, false, error_stack);
}

void config_add_end_rack_points(Config *config, const int player_index,
                                ErrorStack *error_stack) {
  game_history_truncate_to_played_events(config->game_history);

  GameEvent *game_event =
      game_history_add_game_event(config->game_history, error_stack);

  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  const Rack *end_rack_points_rack =
      player_get_rack(game_get_player(config->game, player_index));
  const Equity end_rack_points_equity =
      calculate_end_rack_points(end_rack_points_rack, config->ld);
  const int end_rack_points_player_index = 1 - player_index;

  // Find previous game event for player
  const int num_events = game_history_get_num_events(config->game_history);
  // Start at num_events - 2 to avoid the game event that was just added
  int cumulative_score = 0;
  bool found_previous_game_event = false;
  for (int i = num_events - 2; i >= 0; i--) {
    const GameEvent *gei = game_history_get_event(config->game_history, i);
    if (game_event_get_player_index(gei) == end_rack_points_player_index) {
      cumulative_score = game_event_get_cumulative_score(gei);
      found_previous_game_event = true;
      break;
    }
  }
  if (!found_previous_game_event) {
    log_fatal(
        "failed to find previous game event when adding end rack points\n");
  }

  game_event_set_player_index(game_event, end_rack_points_player_index);
  game_event_set_type(game_event, GAME_EVENT_END_RACK_POINTS);
  game_event_set_cgp_move_string(game_event, NULL);
  game_event_set_score_adjustment(game_event, end_rack_points_equity);
  game_event_set_cumulative_score(game_event,
                                  cumulative_score + end_rack_points_equity);
  game_event_set_move_score(game_event, 0);
  rack_copy(game_event_get_rack(game_event), end_rack_points_rack);

  game_history_next(config->game_history, error_stack);
}

// Duplicates whatever's currently live and valid (move_list/sim_results/
// inference_results/endgame_results) onto game_event, which represents the
// position that analysis was actually computed for. Called right before
// the position changes, so results stay associated with the turn they
// belong to rather than only the most recently played one. Display-only
// snapshots: never a basis for a new sim/commit (see
// config_reset_move_list_and_invalidate_sim_results, which still governs
// the live config->move_list/config->sim_results).
void config_save_live_results_to_game_event(const Config *config,
                                            GameEvent *game_event) {
  if (config->move_list && move_list_get_count(config->move_list) > 0 &&
      !config_get_use_small_plays(config)) {
    game_event_set_move_list(game_event,
                             move_list_duplicate(config->move_list));
  }
  if (sim_results_get_valid_for_current_game_state(config->sim_results)) {
    game_event_set_sim_results(game_event,
                               sim_results_duplicate(config->sim_results));
  }
  // A sim that ran inference internally leaves inference_results's own
  // valid flag restored to its pre-sim state (so an explicit "infer"
  // command's display isn't clobbered by a sim side effect), so also check
  // sim_used_valid_inference to still archive that inference alongside the
  // sim's results on this event.
  if (inference_results_get_valid_for_current_game_state(
          config->inference_results) ||
      config->sim_used_valid_inference) {
    game_event_set_inference_results(
        game_event, inference_results_duplicate(config->inference_results));
  }
  if (endgame_results_get_valid_for_current_game_state(
          config->endgame_results)) {
    game_event_set_endgame_results(
        game_event, endgame_results_duplicate(config->endgame_results));
  }
}

void config_add_game_event(Config *config, const int player_index,
                           game_event_t game_event_type, const Move *move,
                           const char *ucgi_move_string,
                           const Rack *player_rack,
                           const Equity score_adjustment,
                           ErrorStack *error_stack) {
  game_history_truncate_to_played_events(config->game_history);
  const bool waiting_for_final_pass_or_challenge =
      game_history_get_waiting_for_final_pass_or_challenge(
          config->game_history);
  if (waiting_for_final_pass_or_challenge &&
      (game_event_type != GAME_EVENT_PASS &&
       game_event_type != GAME_EVENT_CHALLENGE_BONUS &&
       game_event_type != GAME_EVENT_PHONY_TILES_RETURNED)) {
    error_stack_push(error_stack,
                     ERROR_STATUS_COMMIT_WAITING_FOR_PASS_OR_CHALLENGE_BONUS,
                     string_duplicate("waiting for final pass or challenge but "
                                      "got a different game event"));
    return;
  }

  Equity cumulative_score = EQUITY_INITIAL_VALUE;
  Equity move_score = EQUITY_INITIAL_VALUE;
  Rack game_event_rack;
  rack_set_dist_size_and_reset(&game_event_rack, ld_get_size(config->ld));
  int game_event_num_unknown_rack_tiles = 0;
  bool add_event_to_history = true;
  bool add_rack_end_points = false;
  switch (game_event_type) {
  case GAME_EVENT_TILE_PLACEMENT_MOVE:
  case GAME_EVENT_EXCHANGE:
    rack_copy(&game_event_rack, player_rack);
    cumulative_score =
        player_get_score(game_get_player(config->game, player_index)) +
        move_get_score(move);
    move_score = move_get_score(move);
    break;
  case GAME_EVENT_PASS:
    if (waiting_for_final_pass_or_challenge) {
      // End the game by adding an end rack points event
      add_rack_end_points = true;
      add_event_to_history = false;
      cumulative_score =
          player_get_score(game_get_player(config->game, player_index));
    } else {
      // Add an actual pass
      rack_copy(&game_event_rack, player_rack);
      cumulative_score =
          player_get_score(game_get_player(config->game, player_index)) +
          move_get_score(move);
      move_score = move_get_score(move);
    }
    break;
  case GAME_EVENT_PHONY_TILES_RETURNED:;
    const GameEvent *previous_game_event = game_history_get_event(
        config->game_history,
        game_history_get_num_played_events(config->game_history) - 1);
    rack_copy(&game_event_rack, game_event_get_const_rack(previous_game_event));
    // A play from a rack that the record doesn't fully know returns that
    // rack, unknown tiles and all.
    game_event_num_unknown_rack_tiles =
        game_event_get_num_unknown_rack_tiles(previous_game_event);
    cumulative_score =
        player_get_score(game_get_player(config->game, player_index)) -
        game_event_get_move_score(previous_game_event);
    move_score = 0;
    break;
  case GAME_EVENT_CHALLENGE_BONUS:
    // Challenge bonus events are handled elsewhere by inserting, not
    // appending to the history
    log_fatal("got unexpected challenge bonus game event when adding "
              "event to game history in the config\n");
    break;
  case GAME_EVENT_TIME_PENALTY:
    // Time penalty events are never submitted directly by the user and
    // should have been handled automatically
    log_fatal("got unexpected time penalty game event when adding "
              "event to game history in the config\n");
    break;
  case GAME_EVENT_END_RACK_POINTS:
    // End rack points events are never submitted directly by the user and are
    // handled elsewhere
    log_fatal("got unexpected end rack points game event when adding "
              "event to game history in the config\n");
    break;
  case GAME_EVENT_END_RACK_PENALTY:
    // End rack penalty events are never submitted directly by the user and
    // are handled elsewhere
    log_fatal("got unexpected end rack penalty game event when adding "
              "event to game history in the config\n");
    break;
  case GAME_EVENT_UNKNOWN:
    log_fatal("got unknown game event type when adding event to game history "
              "in the config\n");
    break;
  }

  if (add_event_to_history) {
    GameEvent *game_event =
        game_history_add_game_event(config->game_history, error_stack);

    if (!error_stack_is_empty(error_stack)) {
      return;
    }

    game_event_set_player_index(game_event, player_index);
    game_event_set_type(game_event, game_event_type);
    if (game_history_get_last_offer(config->game_history) ==
        CUBE_OFFER_ACCEPTED) {
      // This is the turn the doubler still had to take.
      game_event_set_began_with_double(game_event, true);
      game_history_set_last_offer(config->game_history, CUBE_OFFER_NONE,
                                  CUBE_NO_PLAYER);
    }
    game_event_set_cgp_move_string(
        game_event, string_duplicate_allow_null(ucgi_move_string));
    game_event_set_score_adjustment(game_event, score_adjustment);
    game_event_set_cumulative_score(game_event, cumulative_score);
    game_event_set_move_score(game_event, move_score);
    rack_copy(game_event_get_rack(game_event), &game_event_rack);
    game_event_set_num_unknown_rack_tiles(game_event,
                                          game_event_num_unknown_rack_tiles);
    config_save_live_results_to_game_event(config, game_event);

    game_history_next(config->game_history, error_stack);

    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }

  if (add_rack_end_points) {
    config_add_end_rack_points(config, player_index, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }

  config_game_play_events_and_reset(config, true, error_stack);

  if (!error_stack_is_empty(error_stack)) {
    return;
  }
}

void parse_commit(Config *config, StringBuilder *move_string_builder,
                  ValidatedMoves **vms, ErrorStack *error_stack,
                  const char *commit_pos_arg_1, const char *commit_pos_arg_2,
                  const char *commit_pos_arg_3) {
  Move move;
  const int player_on_turn_index = game_get_player_on_turn_index(config->game);
  const Rack *player_rack =
      player_get_rack(game_get_player(config->game, player_on_turn_index));
  game_event_t game_event_type = GAME_EVENT_UNKNOWN;
  const char *rack_to_draw_before_pass_out_game_end_str = NULL;
  if (strings_iequal(commit_pos_arg_1, UCGI_PASS_MOVE)) {
    // Commit pass
    if (commit_pos_arg_2) {
      error_stack_push(
          error_stack, ERROR_STATUS_COMMIT_EXTRANEOUS_ARG,
          get_formatted_string(
              "extraneous argument '%s' provided when committing pass move",
              commit_pos_arg_3));
      return;
    }
    move_set_as_pass(&move);
    string_builder_add_string(move_string_builder, UCGI_PASS_MOVE);
    game_event_type = GAME_EVENT_PASS;
  } else if (is_all_digits_or_empty(commit_pos_arg_1)) {
    // Commit move by index
    if (commit_pos_arg_3) {
      error_stack_push(
          error_stack, ERROR_STATUS_COMMIT_EXTRANEOUS_ARG,
          get_formatted_string("extraneous argument '%s' provided when "
                               "committing move by index",
                               commit_pos_arg_3));
      return;
    }
    // Falls back to whatever's saved for the position we're at, same as
    // "shmoves", so committing by index commits the move actually being
    // displayed even when nothing is live -- e.g. right after navigating
    // back to a past position with no fresh gen/sim of its own.
    MoveList *commit_move_list = NULL;
    SimResults *commit_sim_results = NULL;
    config_resolve_current_moves(config, &commit_move_list,
                                 &commit_sim_results);
    int num_moves = 0;
    if (commit_sim_results) {
      num_moves = sim_results_get_number_of_plays(commit_sim_results);
    } else if (commit_move_list) {
      num_moves = move_list_get_count(commit_move_list);
    }
    if (num_moves == 0) {
      error_stack_push(
          error_stack, ERROR_STATUS_COMMIT_MOVE_INDEX_OUT_OF_RANGE,
          get_formatted_string(
              "cannot commit move with index '%s' with no generated moves",
              commit_pos_arg_1));
      return;
    }
    // If no second arg is provided and the first arg is all digits, the
    // digits represent the rank of the move to commit.

    int commit_move_index;
    string_to_int_or_push_error("move index", commit_pos_arg_1, 1, num_moves,
                                ERROR_STATUS_COMMIT_MOVE_INDEX_OUT_OF_RANGE,
                                &commit_move_index, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    // Convert from 1-indexed user input to 0-indexed internal representation
    commit_move_index--;
    if (commit_sim_results) {
      move_copy(&move, simmed_play_get_move(sim_results_get_display_simmed_play(
                           commit_sim_results, commit_move_index)));
    } else {
      move_copy(&move, move_list_get_move(commit_move_list, commit_move_index));
    }

    if (move_get_type(&move) != GAME_EVENT_EXCHANGE && commit_pos_arg_2) {
      error_stack_push(
          error_stack, ERROR_STATUS_COMMIT_EXTRANEOUS_ARG,
          get_formatted_string("extraneous argument '%s' provided when "
                               "committing non-exchange move by index",
                               commit_pos_arg_2));
      return;
    }
    string_builder_add_ucgi_move(move_string_builder, &move,
                                 game_get_board(config->game), config->ld);
    game_event_type = move_get_type(&move);
    rack_to_draw_before_pass_out_game_end_str = commit_pos_arg_2;
  } else {
    // Commit UCGI move
    if (!commit_pos_arg_2) {
      error_stack_push(
          error_stack, ERROR_STATUS_COMMIT_MISSING_EXCHANGE_OR_PLAY,
          get_formatted_string("missing exchange or play for commit '%s'",
                               commit_pos_arg_1));
      return;
    }
    string_builder_add_formatted_string(move_string_builder, "%s %s",
                                        commit_pos_arg_1, commit_pos_arg_2);
    *vms = game_history_validate_move(
        config->game_history, config->game, player_on_turn_index,
        string_builder_peek(move_string_builder), true, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    move_copy(&move, validated_moves_get_move(*vms, 0));
    if (move_get_type(&move) != GAME_EVENT_EXCHANGE && commit_pos_arg_3) {
      error_stack_push(
          error_stack, ERROR_STATUS_COMMIT_EXTRANEOUS_ARG,
          get_formatted_string("extraneous argument '%s' provided when "
                               "committing non-exchange move by index",
                               commit_pos_arg_3));
      return;
    }
    game_event_type = move_get_type(&move);
    rack_to_draw_before_pass_out_game_end_str = commit_pos_arg_3;
  }

  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // First, as it clears the racks that belong to the discarded turns.
  game_history_truncate_to_played_events(config->game_history);
  Rack *rack_to_draw_before_pass_out_game_end =
      game_history_player_get_rack_to_draw_before_pass_out_game_end(
          config->game_history, player_on_turn_index);
  if (rack_to_draw_before_pass_out_game_end_str) {
    int num_mls =
        rack_set_to_string(config->ld, rack_to_draw_before_pass_out_game_end,
                           rack_to_draw_before_pass_out_game_end_str);
    if (num_mls < 0) {
      error_stack_push(error_stack, ERROR_STATUS_COMMIT_INVALID_PASS_OUT_RACK,
                       get_formatted_string(
                           "invalid rack '%s' for consecutive pass game end",
                           rack_to_draw_before_pass_out_game_end_str));
      return;
    }
    if (num_mls > RACK_SIZE) {
      error_stack_push(
          error_stack, ERROR_STATUS_COMMIT_INVALID_PASS_OUT_RACK,
          get_formatted_string("rack '%s' for consecutive pass game end has %d "
                               "tiles which exceeds the "
                               "maximum rack size of %d",
                               rack_to_draw_before_pass_out_game_end_str,
                               num_mls, RACK_SIZE));
      return;
    }
  } else {
    memset(rack_to_draw_before_pass_out_game_end, 0, sizeof(Rack));
  }

  config_add_game_event(config, player_on_turn_index, game_event_type, &move,
                        string_builder_peek(move_string_builder), player_rack,
                        0, error_stack);
}

char *impl_commit_with_pos_args(Config *config, ErrorStack *error_stack,
                                const char *commit_pos_arg_1,
                                const char *commit_pos_arg_2,
                                const char *commit_pos_arg_3,
                                const bool autosave) {
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot commit a move without lexicon"));
    return empty_string();
  }

  config_init_game(config);

  if (!game_history_get_waiting_for_final_pass_or_challenge(
          config->game_history) &&
      game_get_game_end_reason(config->game) != GAME_END_REASON_NONE) {
    error_stack_push(error_stack, ERROR_STATUS_COMMIT_GAME_OVER,
                     string_duplicate("cannot commit a move in a game that has "
                                      "already ended"));
    return empty_string();
  }
  config_check_last_double_allows(config, "commit a move", error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }

  const int on_turn = game_get_player_on_turn_index(config->game);
  if (!initial_rack_matches(
          config, on_turn,
          player_get_rack(game_get_player(config->game, on_turn)),
          error_stack)) {
    return empty_string();
  }

  StringBuilder *sb = string_builder_create();
  ValidatedMoves *vms = NULL;

  config_backup_game_and_history(config);

  const bool bag_empty_before_commit = bag_is_empty(game_get_bag(config->game));
  const int noncommit_player_index =
      1 - game_get_player_on_turn_index(config->game);
  Rack noncommit_player_rack;
  rack_copy(&noncommit_player_rack, player_get_rack(game_get_player(
                                        config->game, noncommit_player_index)));

  Board *precommit_board_copy = board_duplicate(game_get_board(config->game));

  parse_commit(config, sb, &vms, error_stack, commit_pos_arg_1,
               commit_pos_arg_2, commit_pos_arg_3);

  char *return_str = NULL;
  if (error_stack_is_empty(error_stack)) {
    string_builder_clear(sb);
    string_builder_add_validated_moves_phonies(sb, vms, config->ld,
                                               precommit_board_copy);
    return_str = string_builder_dump(sb, NULL);
  } else {
    return_str = empty_string();
  }

  board_destroy(precommit_board_copy);
  string_builder_destroy(sb);
  validated_moves_destroy(vms);

  if (!error_stack_is_empty(error_stack)) {
    config_restore_game_and_history(config);
    return return_str;
  }

  if (bag_empty_before_commit) {
    return_rack_to_bag(config->game, 0);
    return_rack_to_bag(config->game, 1);
    draw_rack_from_bag(config->game, noncommit_player_index,
                       &noncommit_player_rack);
    draw_to_full_rack(config->game, 1 - noncommit_player_index);
  }

  if (autosave) {
    impl_export_if_autosave(config, error_stack);

    if (!error_stack_is_empty(error_stack)) {
      config_restore_game_and_history(config);
      return return_str;
    }
  }

  return return_str;
}

char *config_commit_move(Config *config, const char *move_text,
                         const Rack *exchange_rack, ErrorStack *error_stack) {
  StringSplitter *parts = split_string_by_whitespace(move_text, true);
  const int num_parts = string_splitter_get_number_of_items(parts);
  if (num_parts < 1 || num_parts > 2) {
    error_stack_push(
        error_stack, ERROR_STATUS_COMMIT_EXTRANEOUS_ARG,
        string_duplicate(
            "expected a move position and tiles, pass, or exchange"));
    string_splitter_destroy(parts);
    return empty_string();
  }
  const bool exchange =
      strings_iequal(string_splitter_get_item(parts, 0), UCGI_EXCHANGE_MOVE);
  StringBuilder *ending = string_builder_create();
  if (exchange && exchange_rack) {
    string_builder_add_rack(ending, exchange_rack, config->ld, true);
  }
  const char *ending_rack =
      exchange && exchange_rack ? string_builder_peek(ending) : NULL;
  char *result = impl_commit_with_pos_args(
      config, error_stack, string_splitter_get_item(parts, 0),
      num_parts == 2 ? string_splitter_get_item(parts, 1) : NULL, ending_rack,
      false);
  string_builder_destroy(ending);
  string_splitter_destroy(parts);
  return result;
}

char *impl_commit(Config *config, ErrorStack *error_stack) {
  const char *commit_pos_arg_1 =
      config_get_parg_value(config, ARG_TOKEN_COMMIT, 0);
  const char *commit_pos_arg_2 =
      config_get_parg_value(config, ARG_TOKEN_COMMIT, 1);
  const char *commit_pos_arg_3 =
      config_get_parg_value(config, ARG_TOKEN_COMMIT, 2);
  return impl_commit_with_pos_args(config, error_stack, commit_pos_arg_1,
                                   commit_pos_arg_2, commit_pos_arg_3, true);
}

void execute_commit(Config *config, ErrorStack *error_stack) {
  char *result = impl_commit(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    execute_show_game(config, error_stack);
    thread_control_print(config->thread_control, result);
  }
  free(result);
}

char *str_api_commit(Config *config, ErrorStack *error_stack) {
  return impl_commit(config, error_stack);
}

// Commit with note

// The number of moves a note's $N can name: a live simulation's plays, else
// the generated moves, else the lines of the endgame solved for this
// position, of which $N names the first play. 0 when there are none.
static int note_interpolation_get_num_moves(const Config *config) {
  if (sim_results_get_valid_for_current_game_state(config->sim_results)) {
    return sim_results_get_number_of_plays(config->sim_results);
  }
  if (config->move_list && move_list_get_count(config->move_list) > 0) {
    return move_list_get_count(config->move_list);
  }
  if (endgame_results_get_valid_for_current_game_state(
          config->endgame_results)) {
    return endgame_results_get_num_pvs(config->endgame_results);
  }
  return 0;
}

// Copies the move a note's $N names, from the source that
// note_interpolation_get_num_moves counted, where move_idx is N - 1.
static void note_interpolation_get_move(const Config *config,
                                        const int move_idx, Move *move) {
  if (sim_results_get_valid_for_current_game_state(config->sim_results)) {
    move_copy(move, simmed_play_get_move(sim_results_get_display_simmed_play(
                        config->sim_results, move_idx)));
  } else if (config->move_list && move_list_get_count(config->move_list) > 0) {
    move_copy(move, move_list_get_move(config->move_list, move_idx));
  } else {
    const PVLine *pv_line =
        endgame_results_get_multi_pvline(config->endgame_results, move_idx);
    small_move_to_move(move, &pv_line->moves[0], game_get_board(config->game));
  }
}

// Builds a new heap-allocated string from raw_note with every $N reference
// replaced by the string representation of the N-th move (1-indexed) of the
// current moves (see note_interpolation_get_num_moves). Returns NULL and
// pushes an error if any $N reference is invalid; otherwise returns the
// caller-owned interpolated string.
static char *build_interpolated_note(const Config *config, const char *raw_note,
                                     ErrorStack *error_stack) {
  StringBuilder *sb = string_builder_create();
  const char *p = raw_note;
  while (*p) {
    if (*p == '$' && isdigit((unsigned char)*(p + 1))) {
      p++; // skip '$'
      int move_idx = 0;
      while (isdigit((unsigned char)*p)) {
        move_idx = move_idx * 10 + (*p - '0');
        p++;
      }
      const int num_moves = note_interpolation_get_num_moves(config);
      if (num_moves == 0) {
        error_stack_push(
            error_stack, ERROR_STATUS_NOTE_NO_MOVES_TO_INTERPOLATE,
            string_duplicate("no moves available for $N interpolation"));
        string_builder_destroy(sb);
        return NULL;
      }
      if (move_idx < 1 || move_idx > num_moves) {
        error_stack_push(
            error_stack, ERROR_STATUS_NOTE_MOVE_INDEX_OUT_OF_RANGE,
            get_formatted_string("move index %d is out of range", move_idx));
        string_builder_destroy(sb);
        return NULL;
      }
      Move move;
      note_interpolation_get_move(config, move_idx - 1, &move);
      string_builder_add_move(sb, game_get_board(config->game), &move,
                              config->ld, false);
    } else {
      string_builder_add_char(sb, *p);
      p++;
    }
  }
  char *note = string_builder_dump_and_destroy(sb, NULL);
  return note;
}

char *impl_cnote(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot commit a move without lexicon"));
    return empty_string();
  }

  config_init_game(config);

  const char *raw = config_get_parg_value(config, ARG_TOKEN_CNOTE, 0);
  StringSplitter *split = split_string_by_whitespace(raw, true);
  const int num_items = string_splitter_get_number_of_items(split);

  const char *commit_arg_1 = string_splitter_get_item(split, 0);
  const char *commit_arg_2 = NULL;
  int note_start_idx;
  if (strings_iequal(commit_arg_1, UCGI_PASS_MOVE) ||
      is_all_digits_or_empty(commit_arg_1)) {
    note_start_idx = 1;
  } else {
    if (num_items < 2) {
      error_stack_push(
          error_stack, ERROR_STATUS_COMMIT_MISSING_EXCHANGE_OR_PLAY,
          get_formatted_string("missing exchange or play for commit '%s'",
                               commit_arg_1));
      string_splitter_destroy(split);
      return empty_string();
    }
    commit_arg_2 = string_splitter_get_item(split, 1);
    note_start_idx = 2;
  }

  // Join the remaining tokens into the raw note, then interpolate $N references
  // before committing (commit clears the move list). Keep split alive until
  // after the commit since commit_arg_1 and commit_arg_2 point into it.
  char *raw_note = string_splitter_join(split, note_start_idx, num_items, " ");
  if (is_string_empty_or_whitespace(raw_note)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_MISSING_ARG,
                     string_duplicate("missing note for cnote"));
    free(raw_note);
    string_splitter_destroy(split);
    return empty_string();
  }
  char *note = build_interpolated_note(config, raw_note, error_stack);
  free(raw_note);
  if (!error_stack_is_empty(error_stack)) {
    string_splitter_destroy(split);
    return empty_string();
  }

  // Commit the move (this clears the move list).
  char *result = impl_commit_with_pos_args(config, error_stack, commit_arg_1,
                                           commit_arg_2, NULL, false);
  string_splitter_destroy(split);
  if (!error_stack_is_empty(error_stack)) {
    free(note);
    return result;
  }

  // Set the note on the event that was just committed.
  game_history_set_note_for_most_recent_event(config->game_history, note);
  free(note);
  impl_export_if_autosave(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    config_restore_game_and_history(config);
    return result;
  }
  return result;
}

void execute_cnote(Config *config, ErrorStack *error_stack) {
  char *result = impl_cnote(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    execute_show_game(config, error_stack);
    thread_control_print(config->thread_control, result);
  }
  free(result);
}

char *str_api_cnote(Config *config, ErrorStack *error_stack) {
  return impl_cnote(config, error_stack);
}

// Top commit

char *impl_top_commit(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot generate moves without lexicon"));
    return empty_string();
  }

  config_init_game(config);

  const char *rack_str = config_get_parg_value(config, ARG_TOKEN_TOP_COMMIT, 0);
  if (rack_str) {
    impl_set_rack_internal(config, rack_str, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return empty_string();
    }
    impl_move_gen_override_record_type(config, MOVE_RECORD_BEST);
  } else if (!config->move_list ||
             move_list_get_count(config->move_list) == 0) {
    const Rack *player_rack = player_get_rack(game_get_player(
        config->game, game_get_player_on_turn_index(config->game)));
    if (rack_is_empty(player_rack)) {
      error_stack_push(
          error_stack, ERROR_STATUS_COMMIT_EMPTY_RACK,
          string_duplicate("cannot generate best play with an empty rack"));
      return empty_string();
    }
    impl_move_gen_override_record_type(config, MOVE_RECORD_BEST);
  }
  return impl_commit_with_pos_args(config, error_stack, "1", NULL, NULL, true);
}

void execute_top_commit(Config *config, ErrorStack *error_stack) {
  char *result = impl_top_commit(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    thread_control_print(config->thread_control, result);
    execute_show_game(config, error_stack);
  }
  free(result);
}

char *str_api_top_commit(Config *config, ErrorStack *error_stack) {
  return impl_top_commit(config, error_stack);
}

// Challenge

// Taking a phony off can end the game, with a penalty for each player's rack.
// The offender has the phony's rack back, whatever tiles they were given to
// draw since. The challenger has the full rack that they hold now, if it is
// known, which the rack command sets; otherwise the record may have it.
static void config_set_racks_for_returned_phony(const Config *config,
                                                const int offender_index) {
  GameHistory *game_history = config->game_history;
  memset(game_history_player_get_rack_to_draw_before_pass_out_game_end(
             game_history, offender_index),
         0, sizeof(Rack));
  const int challenger_index = 1 - offender_index;
  const Rack *challenger_rack =
      player_get_rack(game_get_player(config->game, challenger_index));
  if (rack_get_total_letters(challenger_rack) == RACK_SIZE) {
    rack_copy(game_history_player_get_rack_to_draw_before_pass_out_game_end(
                  game_history, challenger_index),
              challenger_rack);
  }
}

char *impl_challenge(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot challenge without lexicon"));
    return empty_string();
  }

  config_init_game(config);

  const int num_events = game_history_get_num_events(config->game_history);
  const int num_played_events =
      game_history_get_num_played_events(config->game_history);
  if (num_events == 0 || num_played_events == 0) {
    error_stack_push(error_stack, ERROR_STATUS_CHALLENGE_NO_PREVIOUS_MOVE,
                     string_duplicate("no moves to challenge"));
    return empty_string();
  }
  if (game_history_is_at_last_offer(config->game_history)) {
    error_stack_push(
        error_stack, ERROR_STATUS_NOT_ALLOWED_AFTER_DOUBLE,
        string_duplicate("cannot challenge the previous play after doubling"));
    return empty_string();
  }
  const GameEvent *prev_played_event =
      game_history_get_event(config->game_history, num_played_events - 1);
  if (game_event_get_type(prev_played_event) == GAME_EVENT_CHALLENGE_BONUS) {
    error_stack_push(
        error_stack, ERROR_STATUS_CHALLENGE_ALREADY_CHALLENGED,
        string_duplicate("the previous play already has a challenge bonus, use "
                         "the 'unchallenge' command to remove the challenge so "
                         "a new one can be applied"));
    return empty_string();
  }
  if (game_event_get_type(prev_played_event) !=
      GAME_EVENT_TILE_PLACEMENT_MOVE) {
    error_stack_push(
        error_stack, ERROR_STATUS_CHALLENGE_NO_PREVIOUS_TILE_PLACEMENT_MOVE,
        string_duplicate(
            "cannot challenge without a previous tile placement move"));
    return empty_string();
  }

  const ValidatedMoves *vms = game_event_get_vms(prev_played_event);
  const int player_on_turn_index = game_get_player_on_turn_index(config->game);
  if (validated_moves_is_phony(vms, 0)) {
    config_backup_game_and_history(config);
    game_history_truncate_to_played_events(config->game_history);
    config_set_racks_for_returned_phony(config, 1 - player_on_turn_index);
    config_add_game_event(config, 1 - player_on_turn_index,
                          GAME_EVENT_PHONY_TILES_RETURNED, NULL, NULL, NULL, 0,
                          error_stack);
    if (!error_stack_is_empty(error_stack)) {
      config_restore_game_and_history(config);
      return empty_string();
    }
  } else {
    int challenge_bonus_int = config->challenge_bonus;
    const char *challenge_bonus_str =
        config_get_parg_value(config, ARG_TOKEN_CHALLENGE, 0);
    if (challenge_bonus_str) {
      string_to_int_or_push_error(
          "challenge bonus", challenge_bonus_str, 0, INT_MAX,
          ERROR_STATUS_CGP_PARSE_MALFORMED_CGP_OPCODE_CHALLENGE_BONUS,
          &challenge_bonus_int, error_stack);
      if (!error_stack_is_empty(error_stack)) {
        return empty_string();
      }
    }

    config_backup_game_and_history(config);

    game_history_insert_challenge_bonus_game_event(
        config->game_history, 1 - player_on_turn_index,
        int_to_equity(challenge_bonus_int), error_stack);

    if (error_stack_is_empty(error_stack)) {
      game_history_next(config->game_history, error_stack);
      if (error_stack_is_empty(error_stack)) {
        if (game_history_get_waiting_for_final_pass_or_challenge(
                config->game_history)) {
          config_add_end_rack_points(config, player_on_turn_index, error_stack);
        }
        config_game_play_events(config, error_stack);
      }
    }

    if (!error_stack_is_empty(error_stack)) {
      config_restore_game_and_history(config);
      return empty_string();
    }
  }

  impl_export_if_autosave(config, error_stack);

  if (!error_stack_is_empty(error_stack)) {
    config_restore_game_and_history(config);
    return empty_string();
  }

  return empty_string();
}

void execute_challenge(Config *config, ErrorStack *error_stack) {
  char *result = impl_challenge(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    execute_show_game(config, error_stack);
    thread_control_print(config->thread_control, result);
  }
  free(result);
}

char *str_api_challenge(Config *config, ErrorStack *error_stack) {
  return impl_challenge(config, error_stack);
}

// Unchallenge (removes challenge bonus)

char *impl_unchallenge(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot remove challenge bonus without "
                                      "letter distribution and lexicon"));
    return empty_string();
  }

  config_init_game(config);

  const int num_events = game_history_get_num_events(config->game_history);
  const int num_played_events =
      game_history_get_num_played_events(config->game_history);

  if (num_events == 0 || num_played_events == 0) {
    error_stack_push(error_stack, ERROR_STATUS_CHALLENGE_NO_PREVIOUS_MOVE,
                     string_duplicate("no moves to challenge"));
    return empty_string();
  }
  const GameEvent *current_event =
      game_history_get_event(config->game_history, num_played_events - 1);
  if (game_event_get_type(current_event) == GAME_EVENT_PHONY_TILES_RETURNED) {
    error_stack_push(
        error_stack,
        ERROR_STATUS_CHALLENGE_CANNOT_UNCHALLENGE_PHONY_TILES_RETURNED,
        string_duplicate("only challenge bonuses can be removed, to remove a "
                         "successful challenge of a phony play, commit another "
                         "move after the phony play"));
    return empty_string();
  }
  if (game_event_get_type(current_event) != GAME_EVENT_CHALLENGE_BONUS) {
    error_stack_push(
        error_stack, ERROR_STATUS_CHALLENGE_NO_PREVIOUS_CHALLENGE_BONUS,
        string_duplicate("the current event is not a challenge bonus"));
    return empty_string();
  }

  config_backup_game_and_history(config);

  game_history_remove_challenge_bonus_game_event(config->game_history);

  game_history_previous(config->game_history, error_stack);

  if (error_stack_is_empty(error_stack)) {
    config_game_play_events(config, error_stack);
  }

  if (!error_stack_is_empty(error_stack)) {
    config_restore_game_and_history(config);
    return empty_string();
  }

  impl_export_if_autosave(config, error_stack);

  if (!error_stack_is_empty(error_stack)) {
    config_restore_game_and_history(config);
    return empty_string();
  }

  return empty_string();
}

void execute_unchallenge(Config *config, ErrorStack *error_stack) {
  char *result = impl_unchallenge(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    execute_show_game(config, error_stack);
    thread_control_print(config->thread_control, result);
  }
  free(result);
}

char *str_api_unchallenge(Config *config, ErrorStack *error_stack) {
  return impl_unchallenge(config, error_stack);
}

// Overtime penalty command

char *impl_overtime(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
        string_duplicate("cannot add overtime penalty without lexicon"));
    return empty_string();
  }

  config_init_game(config);

  if (game_history_get_waiting_for_final_pass_or_challenge(
          config->game_history)) {
    error_stack_push(
        error_stack, ERROR_STATUS_GCG_PARSE_PREMATURE_TIME_PENALTY,
        string_duplicate("cannot apply a time penalty while waiting for "
                         "the final pass or challenge"));
    return empty_string();
  }

  const char *player_nickname =
      config_get_parg_value(config, ARG_TOKEN_OVERTIME, 0);
  int player_index = -1;
  for (int i = 0; i < 2; i++) {
    if (strings_equal(game_history_player_get_nickname(config->game_history, i),
                      player_nickname)) {
      player_index = i;
      break;
    }
  }
  if (player_index == -1) {
    error_stack_push(
        error_stack, ERROR_STATUS_TIME_PENALTY_UNRECOGNIZED_PLAYER_NICKNAME,
        get_formatted_string(
            "player nickname '%s' specified for overtime penalty does not "
            "match either existing player '%s' or '%s'",
            player_nickname,
            game_history_player_get_nickname(config->game_history, 0),
            game_history_player_get_nickname(config->game_history, 1)));
    return empty_string();
  }

  int overtime_penalty_int;
  string_to_int_or_push_error(
      config_get_parg_name(config, ARG_TOKEN_OVERTIME),
      config_get_parg_value(config, ARG_TOKEN_OVERTIME, 1), INT_MIN, -1,
      ERROR_STATUS_TIME_PENALTY_INVALID_VALUE, &overtime_penalty_int,
      error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }

  config_backup_game_and_history(config);

  GameEvent *time_penalty_event =
      game_history_add_game_event(config->game_history, error_stack);

  if (!error_stack_is_empty(error_stack)) {
    config_restore_game_and_history(config);
    return empty_string();
  }

  // Find the previous cumulative score for this player.
  const int last_event_index =
      game_history_get_num_events(config->game_history) - 1;
  Equity cumulative_score = EQUITY_INITIAL_VALUE;
  for (int i = last_event_index; i >= 0; i--) {
    const GameEvent *gei = game_history_get_event(config->game_history, i);
    if (game_event_get_player_index(gei) == player_index) {
      cumulative_score = game_event_get_cumulative_score(gei);
      break;
    }
  }

  if (cumulative_score == EQUITY_INITIAL_VALUE) {
    error_stack_push(
        error_stack, ERROR_STATUS_TIME_PENALTY_NO_PREVIOUS_CUMULATIVE_SCORE,
        get_formatted_string("no prior game event has a cumulative score "
                             "for player '%s' when "
                             "applying time penalty",
                             player_nickname));
    config_restore_game_and_history(config);
    return empty_string();
  }
  const Equity overtime_penalty = int_to_equity(overtime_penalty_int);
  game_event_set_player_index(time_penalty_event, player_index);
  game_event_set_type(time_penalty_event, GAME_EVENT_TIME_PENALTY);
  game_event_set_cgp_move_string(time_penalty_event, NULL);
  game_event_set_score_adjustment(time_penalty_event, overtime_penalty);
  // Add the overtime penalty since the value is already negative
  game_event_set_cumulative_score(time_penalty_event,
                                  cumulative_score + overtime_penalty);
  game_event_set_move_score(time_penalty_event, 0);

  // When adding an overtime event, always advance to the end of the
  // history so that the game play module can play through the entire
  // game and catch any duplicate time penalty errors.
  game_history_goto(config->game_history,
                    game_history_get_num_events(config->game_history),
                    error_stack);

  if (!error_stack_is_empty(error_stack)) {
    config_restore_game_and_history(config);
    return empty_string();
  }

  config_game_play_events(config, error_stack);

  if (!error_stack_is_empty(error_stack)) {
    config_restore_game_and_history(config);
    return empty_string();
  }

  impl_export_if_autosave(config, error_stack);

  if (!error_stack_is_empty(error_stack)) {
    config_restore_game_and_history(config);
    return empty_string();
  }

  return empty_string();
}

void execute_overtime(Config *config, ErrorStack *error_stack) {
  char *result = impl_overtime(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    thread_control_print(config->thread_control, result);
    execute_show_game(config, error_stack);
  }
  free(result);
}

char *str_api_overtime(Config *config, ErrorStack *error_stack) {
  return impl_overtime(config, error_stack);
}

// Double, accept and decline

static void config_check_double_allowed(const Config *config,
                                        ErrorStack *error_stack) {
  const GameHistory *history = config->game_history;
  if (game_history_get_waiting_for_final_pass_or_challenge(history)) {
    error_stack_push(
        error_stack, ERROR_STATUS_DOUBLE_NOT_ALLOWED,
        string_duplicate("cannot double when only a final pass or challenge "
                         "is left"));
    return;
  }
  if (game_over(config->game)) {
    error_stack_push(
        error_stack, ERROR_STATUS_DOUBLE_NOT_ALLOWED,
        string_duplicate("cannot double in a game that has already ended"));
    return;
  }
  Cube cube;
  game_history_get_cube(history, &cube);
  const char *reason = NULL;
  switch (cube_get_double_status(&cube,
                                 game_get_player_on_turn_index(config->game))) {
  case CUBE_DOUBLE_ALLOWED:
    return;
  case CUBE_DOUBLE_NO_CUBE:
    reason = "cannot double in a game without a cube; set the cube option "
             "before starting a new game";
    break;
  case CUBE_DOUBLE_ALREADY_OFFERED:
    reason = "cannot double more than once in a turn";
    break;
  case CUBE_DOUBLE_HELD_BY_OPPONENT:
    reason = "cannot double while the opponent holds the cube";
    break;
  case CUBE_DOUBLE_AT_LIMIT:
    reason = "cannot double past the cube's limit";
    break;
  }
  error_stack_push(error_stack, ERROR_STATUS_DOUBLE_NOT_ALLOWED,
                   string_duplicate(reason));
}

// Records offer as the history's last double, by the player on turn. Like a
// move, a double drops the events after the position it is made in.
static void config_set_last_offer(Config *config, const cube_offer_t offer,
                                  ErrorStack *error_stack) {
  config_backup_game_and_history(config);
  game_history_truncate_to_played_events(config->game_history);
  const int doubler_index = game_get_player_on_turn_index(config->game);
  game_history_set_last_offer(config->game_history, offer, doubler_index);
  const Rack *doubler_rack =
      player_get_rack(game_get_player(config->game, doubler_index));
  if (!rack_is_empty(doubler_rack)) {
    rack_copy(
        game_history_player_get_last_rack(config->game_history, doubler_index),
        doubler_rack);
  }
  impl_export_if_autosave(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    config_restore_game_and_history(config);
  }
}

char *impl_double(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot double without lexicon"));
    return empty_string();
  }
  config_init_game(config);
  config_check_double_allowed(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    config_set_last_offer(config, CUBE_OFFER_PENDING, error_stack);
  }
  return empty_string();
}

// The deciding player's position for the choosecube command: a copy of the
// game, with rack_str as player_index's rack unless it is NULL. Returns NULL
// after an error, as when the player has no rack.
static Game *config_get_cube_game(const Config *config, const int player_index,
                                  const char *rack_str,
                                  ErrorStack *error_stack) {
  Game *game = game_duplicate(config->game);
  const Rack *rack = player_get_rack(game_get_player(game, player_index));
  if (rack_str != NULL) {
    Rack new_rack;
    rack_set_dist_size_and_reset(&new_rack, ld_get_size(config->ld));
    load_rack_or_push_to_error_stack(
        rack_str, config->ld, ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG,
        &new_rack, error_stack);
    if (error_stack_is_empty(error_stack)) {
      return_rack_to_bag(game, player_index);
      if (!draw_rack_from_bag(game, player_index, &new_rack)) {
        error_stack_push(
            error_stack, ERROR_STATUS_CONFIG_LOAD_RACK_NOT_IN_BAG,
            get_formatted_string("rack '%s' is not available in the bag",
                                 rack_str));
      }
    }
  } else if (rack_is_empty(rack) && !cube_player_knows_racks(game)) {
    error_stack_push(
        error_stack, ERROR_STATUS_CUBE_PLAYER_NEEDS_RACK,
        get_formatted_string(
            "%s decides about the cube, but has no rack; give "
            "it to the command",
            game_history_player_get_name(config->game_history, player_index)));
  }
  if (!error_stack_is_empty(error_stack)) {
    game_destroy(game);
    return NULL;
  }
  return game;
}

static char *impl_choose_cube(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
        string_duplicate("cannot decide about the cube without lexicon"));
    return empty_string();
  }
  config_init_game(config);
  const GameHistory *history = config->game_history;
  const bool is_answer =
      game_history_is_at_last_offer(history) &&
      game_history_get_last_offer(history) == CUBE_OFFER_PENDING;
  if (!is_answer) {
    config_check_double_allowed(config, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return empty_string();
    }
  }
  // The chooser wants them for its searches of plays.
  config_load_win_pcts(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }
  const int doubler_index = game_get_player_on_turn_index(config->game);
  const int player_index = is_answer ? 1 - doubler_index : doubler_index;
  Game *game = config_get_cube_game(
      config, player_index,
      config_get_parg_value(config, ARG_TOKEN_CHOOSE_CUBE, 0), error_stack);
  if (game == NULL) {
    return empty_string();
  }
  Cube cube;
  game_history_get_cube(history, &cube);
  PlayChooserStrategy strategy;
  config_fill_choose_strategy(config, player_index, &strategy);
  PlayChooser *play_chooser = play_chooser_create(&strategy);
  CubeDecision decision = {0};
  const char *verdict = NULL;
  if (is_answer) {
    play_chooser_decide_accept(play_chooser, game, &cube, &decision,
                               error_stack);
    verdict = decision.is_yes ? "accept" : "decline";
  } else {
    play_chooser_decide_double(play_chooser, game, &cube, &decision,
                               error_stack);
    verdict = decision.is_yes ? "double" : "play";
  }
  play_chooser_destroy(play_chooser);
  game_destroy(game);
  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }
  return get_formatted_string("%s %.3f %.3f %.3f\n", verdict,
                              decision.probability, decision.public_win_chance,
                              decision.win_chance);
}

static char *config_answer_double(Config *config, const cube_offer_t answer,
                                  ErrorStack *error_stack) {
  if (!game_history_is_at_last_offer(config->game_history) ||
      game_history_get_last_offer(config->game_history) != CUBE_OFFER_PENDING) {
    error_stack_push(error_stack, ERROR_STATUS_NO_DOUBLE_TO_ANSWER,
                     string_duplicate("there is no double to answer"));
    return empty_string();
  }
  config_set_last_offer(config, answer, error_stack);
  return empty_string();
}

char *impl_accept(Config *config, ErrorStack *error_stack) {
  return config_answer_double(config, CUBE_OFFER_ACCEPTED, error_stack);
}

char *impl_decline(Config *config, ErrorStack *error_stack) {
  return config_answer_double(config, CUBE_OFFER_DECLINED, error_stack);
}

void execute_double(Config *config, ErrorStack *error_stack) {
  char *result = impl_double(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    execute_show_game(config, error_stack);
  }
  free(result);
}

void execute_accept(Config *config, ErrorStack *error_stack) {
  char *result = impl_accept(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    execute_show_game(config, error_stack);
  }
  free(result);
}

void execute_decline(Config *config, ErrorStack *error_stack) {
  char *result = impl_decline(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    execute_show_game(config, error_stack);
  }
  free(result);
}

char *str_api_double(Config *config, ErrorStack *error_stack) {
  return impl_double(config, error_stack);
}

char *str_api_accept(Config *config, ErrorStack *error_stack) {
  return impl_accept(config, error_stack);
}

char *str_api_decline(Config *config, ErrorStack *error_stack) {
  return impl_decline(config, error_stack);
}

// Switch names command

char *impl_switch_names(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot switch names without a lexicon"));
    return empty_string();
  }
  game_history_switch_names(config->game_history);
  impl_export_if_autosave(config, error_stack);
  return empty_string();
}

void execute_switch_names(Config *config, ErrorStack *error_stack) {
  char *result = impl_switch_names(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    thread_control_print(config->thread_control, result);
    execute_show_game(config, error_stack);
  }
  free(result);
}

char *str_api_switch_names(Config *config, ErrorStack *error_stack) {
  return impl_switch_names(config, error_stack);
}

// Game navigation helper and command

char *impl_next(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot show next without loaded game"));
    return empty_string();
  }

  config_init_game(config);

  game_history_next(config->game_history, error_stack);

  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }

  config_game_play_events(config, error_stack);

  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }
  return empty_string();
}

void execute_next(Config *config, ErrorStack *error_stack) {
  char *result = impl_next(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    thread_control_print(config->thread_control, result);
    execute_show_game(config, error_stack);
  }
  free(result);
}

char *str_api_next(Config *config, ErrorStack *error_stack) {
  return impl_next(config, error_stack);
}

char *impl_previous(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
        string_duplicate("cannot show previous without loaded game"));
    return empty_string();
  }

  config_init_game(config);

  game_history_previous(config->game_history, error_stack);

  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }

  config_game_play_events(config, error_stack);

  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }
  return empty_string();
}

void execute_previous(Config *config, ErrorStack *error_stack) {
  char *result = impl_previous(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    thread_control_print(config->thread_control, result);
    execute_show_game(config, error_stack);
  }
  free(result);
}

char *str_api_previous(Config *config, ErrorStack *error_stack) {
  return impl_previous(config, error_stack);
}

char *impl_goto(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
        string_duplicate("cannot show specified turn without loaded game"));
    return empty_string();
  }

  const char *num_events_to_play_str =
      config_get_parg_value(config, ARG_TOKEN_GOTO, 0);
  int num_events_to_play;
  if (strings_iequal(num_events_to_play_str, "end")) {
    num_events_to_play = game_history_get_num_events(config->game_history);
  } else if (strings_iequal(num_events_to_play_str, "start")) {
    num_events_to_play = 0;
  } else {
    num_events_to_play = string_to_int(num_events_to_play_str, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return empty_string();
    }
  }

  config_init_game(config);

  const int old_num_played_events =
      game_history_get_num_played_events(config->game_history);
  game_history_goto(config->game_history, num_events_to_play, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }

  if (game_history_get_num_played_events(config->game_history) ==
      old_num_played_events) {
    return empty_string();
  }

  config_game_play_events(config, error_stack);

  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }
  return empty_string();
}

void execute_goto(Config *config, ErrorStack *error_stack) {
  char *result = impl_goto(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    thread_control_print(config->thread_control, result);
    execute_show_game(config, error_stack);
  }
  free(result);
}

char *str_api_goto(Config *config, ErrorStack *error_stack) {
  return impl_goto(config, error_stack);
}

// Note

char *impl_note(Config *config, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot add a note without loaded game"));
    return empty_string();
  }

  if (game_history_get_num_played_events(config->game_history) == 0) {
    error_stack_push(
        error_stack, ERROR_STATUS_NOTE_NO_GAME_EVENTS,
        string_duplicate("cannot add a note to an empty game history"));
    return empty_string();
  }

  config_init_game(config);

  // Build the note, interpolating $N with the string for the N-th move
  // (1-indexed) in the current move list.
  const char *raw_note = config_get_parg_value(config, ARG_TOKEN_NOTE, 0);
  char *note = build_interpolated_note(config, raw_note, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }
  game_history_set_note_for_most_recent_event(config->game_history, note);
  free(note);
  impl_export_if_autosave(config, error_stack);
  return empty_string();
}

void execute_note(Config *config, ErrorStack *error_stack) {
  char *result = impl_note(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    thread_control_print(config->thread_control, result);
    execute_show_game(config, error_stack);
  }
  free(result);
}

char *str_api_note(Config *config, ErrorStack *error_stack) {
  return impl_note(config, error_stack);
}

// Set player names

char *impl_set_player_name(Config *config, ErrorStack *error_stack,
                           arg_token_t arg_token) {
  const char *new_player_name = config_get_parg_value(config, arg_token, 0);
  int player_index = -1;
  switch (arg_token) {
  case ARG_TOKEN_P1_NAME:
    player_index = 0;
    break;
  case ARG_TOKEN_P2_NAME:
    player_index = 1;
    break;
  default:
    log_fatal("encountered unexpected arg token when setting player name");
    break;
  }
  // The name and nickname are made as game_history_player_reset_names makes
  // them; a GCG can't hold two players with the same name or nickname.
  const int other_index = 1 - player_index;
  char *trimmed_name = string_duplicate(new_player_name);
  trim_whitespace(trimmed_name);
  char *nickname = replace_whitespace_with_underscore(trimmed_name);
  const bool duplicate =
      strings_equal(trimmed_name, game_history_player_get_name(
                                      config->game_history, other_index)) ||
      strings_equal(nickname, game_history_player_get_nickname(
                                  config->game_history, other_index));
  free(nickname);
  if (duplicate) {
    error_stack_push(error_stack, ERROR_STATUS_DUPLICATE_PLAYER_NAMES,
                     get_formatted_string("player %d already has the name '%s'",
                                          other_index + 1, trimmed_name));
    free(trimmed_name);
    return empty_string();
  }
  free(trimmed_name);
  game_history_player_reset_names(config->game_history, player_index,
                                  new_player_name, NULL);
  impl_export_if_autosave(config, error_stack);
  return empty_string();
}

void execute_set_player_name(Config *config, ErrorStack *error_stack,
                             arg_token_t arg_token) {
  char *result = impl_set_player_name(config, error_stack, arg_token);
  thread_control_print(config->thread_control, result);
  free(result);
}

void execute_set_player_one_name(Config *config, ErrorStack *error_stack) {
  execute_set_player_name(config, error_stack, ARG_TOKEN_P1_NAME);
}

void execute_set_player_two_name(Config *config, ErrorStack *error_stack) {
  execute_set_player_name(config, error_stack, ARG_TOKEN_P2_NAME);
}

char *str_api_set_player_name(Config *config, ErrorStack *error_stack,
                              arg_token_t arg_token) {
  return impl_set_player_name(config, error_stack, arg_token);
}

char *str_api_set_player_one_name(Config *config, ErrorStack *error_stack) {
  return impl_set_player_name(config, error_stack, ARG_TOKEN_P1_NAME);
}

char *str_api_set_player_two_name(Config *config, ErrorStack *error_stack) {
  return impl_set_player_name(config, error_stack, ARG_TOKEN_P2_NAME);
}

// Load data helper functions used for loading from user input and GCG

bool lex_lex_compat(const char *p1_lexicon_name, const char *p2_lexicon_name,
                    ErrorStack *error_stack) {
  if (!p1_lexicon_name && !p2_lexicon_name) {
    return true;
  }
  if (!p1_lexicon_name || !p2_lexicon_name) {
    return false;
  }
  ld_t p1_ld_type = ld_get_type_from_lex_name(p1_lexicon_name, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return false;
  }
  ld_t p2_ld_type = ld_get_type_from_lex_name(p2_lexicon_name, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return false;
  }
  return ld_types_compat(p1_ld_type, p2_ld_type);
}

bool lex_ld_compat(const char *lexicon_name, const char *ld_name,
                   ErrorStack *error_stack) {
  if (!lexicon_name && !ld_name) {
    return true;
  }
  if (!lexicon_name || !ld_name) {
    return false;
  }
  ld_t lexicon_ld_type = ld_get_type_from_lex_name(lexicon_name, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return false;
  }
  ld_t ld_ld_type = ld_get_type_from_ld_name(ld_name, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return false;
  }
  return ld_types_compat(lexicon_ld_type, ld_ld_type);
}

bool lexicons_and_leaves_compat(const char *updated_p1_lexicon_name,
                                const char *updated_p1_leaves_name,
                                const char *updated_p2_lexicon_name,
                                const char *updated_p2_leaves_name,
                                ErrorStack *error_stack) {
  const char *first_lex_compat_name = updated_p1_leaves_name;
  const char *second_lex_compat_name = updated_p2_leaves_name;
  const bool leaves_are_compatible = lex_lex_compat(
      first_lex_compat_name, second_lex_compat_name, error_stack);
  if (!error_stack_is_empty(error_stack) || !leaves_are_compatible) {
    return false;
  }

  const bool lex1_and_leaves1_are_compatible = lex_lex_compat(
      updated_p1_lexicon_name, updated_p1_leaves_name, error_stack);
  if (!error_stack_is_empty(error_stack) || !lex1_and_leaves1_are_compatible) {
    return false;
  }

  first_lex_compat_name = updated_p2_lexicon_name;
  second_lex_compat_name = updated_p2_leaves_name;
  const bool lex2_and_leaves2_are_compatible = lex_lex_compat(
      first_lex_compat_name, second_lex_compat_name, error_stack);
  if (!error_stack_is_empty(error_stack) || !lex2_and_leaves2_are_compatible) {
    return false;
  }
  return true;
}

char *get_default_klv_name(const char *lexicon_name) {
  return string_duplicate(lexicon_name);
}

// Whether a wordmap can be built for `lexicon`: not for the 21x21 board, not
// for a lexicon made for it (_super), and not for Polish, as
// convert_lexica.sh skips them; and returns why not, or NULL. A big build's can
// be built for any of them.
static const char *config_wordmap_unsupported_reason(const char *lexicon) {
#ifdef MAGPIE_BIG
  (void)lexicon;
#else
  // NOLINTNEXTLINE(misc-redundant-expression)
  if (BOARD_DIM != DEFAULT_BOARD_DIM || strstr(lexicon, "_super") != NULL) {
    return "wordmaps do not support this board size";
  }
  if (has_iprefix("OSPS", lexicon)) {
    return "wordmaps do not support this lexicon";
  }
#endif
  return NULL;
}

bool config_lexicon_supports_wordmap(const char *lexicon) {
  return config_wordmap_unsupported_reason(lexicon) == NULL;
}

static char *contribute_size_text(int64_t bytes);

// The bytes of the data file `name` of `type`, or -1 when there is none.
static int64_t config_table_file_bytes(const Config *config, const char *name,
                                       data_filepath_t type) {
  ErrorStack *errors = error_stack_create();
  char *path = data_filepaths_get_readable_filename(config->data_paths, name,
                                                    type, errors);
  int64_t bytes = -1;
  CFileIdentity identity;
  if (error_stack_is_empty(errors) && cfile_identity(path, &identity)) {
    bytes = identity.size;
  }
  free(path);
  error_stack_destroy(errors);
  return bytes;
}

// The PAT weights a player gets when no pat option has named any: those
// named after its lexicon, when a file of them is on the data paths, and
// otherwise none (NULL). Those are weights for the standard board, so a
// build for another size has no default. The caller owns the name.
static char *config_default_pat_name(const Config *config, int player_index) {
  const char *lexicon_name = players_data_get_data_name(
      config->players_data, PLAYERS_DATA_TYPE_KWG, player_index);
  // NOLINTNEXTLINE(misc-redundant-expression)
  if (BOARD_DIM != DEFAULT_BOARD_DIM || lexicon_name == NULL ||
      config_table_file_bytes(config, lexicon_name, DATA_FILEPATH_TYPE_PAT) <
          0) {
    return NULL;
  }
  return string_duplicate(lexicon_name);
}

// What a table type (the WMP) is on disk, to contribute's chooser, and to
// the player. The pre-endgame adjustments have a file and a name
// only, to be left out by: nothing chooses them, and they speed nothing up.
typedef struct ConfigTableKind {
  data_filepath_t file_type;
  contribute_table_role_t role;
  const char *speedup;
  const char *noun;
} ConfigTableKind;

static ConfigTableKind config_table_kind(players_data_t type) {
  switch (type) {
  case PLAYERS_DATA_TYPE_WMP:
    return (ConfigTableKind){DATA_FILEPATH_TYPE_WORDMAP, CONTRIBUTE_TABLE_WMP,
                             "move generation 3-4 times faster", "wordmap"};
  case PLAYERS_DATA_TYPE_PEG_ADJUST:
    return (ConfigTableKind){DATA_FILEPATH_TYPE_PEG_ADJUST,
                             NUMBER_OF_CONTRIBUTE_TABLE_ROLES, NULL,
                             "pre-endgame adjustments"};
  case PLAYERS_DATA_TYPE_INFERENCE_TEMPERATURES:
    return (ConfigTableKind){DATA_FILEPATH_TYPE_INFERENCE_TEMPERATURES,
                             NUMBER_OF_CONTRIBUTE_TABLE_ROLES, NULL,
                             "inference temperatures"};
  default:
    log_fatal("no table kind for players data type %d", (int)type);
    return (ConfigTableKind){DATA_FILEPATH_TYPE_WORDMAP,
                             NUMBER_OF_CONTRIBUTE_TABLE_ROLES, NULL, NULL};
  }
}

// The player's lexicon and leaves, for the keys below. The caller frees.
static char *config_player_inputs_text(const Config *config, int player_idx) {
  const PlayersData *players_data = config->players_data;
  return get_formatted_string(
      "%s %s",
      players_data_get_data_name(players_data, PLAYERS_DATA_TYPE_KWG,
                                 player_idx),
      players_data_get_data_name(players_data, PLAYERS_DATA_TYPE_KLV,
                                 player_idx));
}

// What a table auto left out is known by: its name, the lexicon and leaves it
// was for, and its file as it stands. A change to any of them is worth another
// try. The caller frees.
static char *config_table_left_out_key(const Config *config,
                                       players_data_t type, int player_idx,
                                       const char *name) {
  ErrorStack *errors = error_stack_create();
  char *path = data_filepaths_get_readable_filename(
      config->data_paths, name, config_table_kind(type).file_type, errors);
  CFileIdentity identity = {0};
  if (error_stack_is_empty(errors)) {
    (void)cfile_identity(path, &identity);
  }
  free(path);
  error_stack_destroy(errors);
  char *inputs = config_player_inputs_text(config, player_idx);
  char *key = get_formatted_string(
      "%s %s %" PRId64 " %" PRId64 " %ld", name, inputs, identity.size,
      identity.mtime_seconds, identity.mtime_nanoseconds);
  free(inputs);
  return key;
}

// Remembers `name` as left out for each auto player, so a build that failed is
// not tried and reported again on every command.
static void config_remember_failed_build(Config *config, players_data_t type,
                                         const char *name) {
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    if (config->table_auto[type][player_idx]) {
      free(config->table_left_out[type][player_idx]);
      config->table_left_out[type][player_idx] =
          config_table_left_out_key(config, type, player_idx, name);
    }
  }
}

// Whether `name` is the table auto last left out for the player, unchanged.
static bool config_table_is_left_out(const Config *config, players_data_t type,
                                     int player_idx, const char *name) {
  const char *left_out = config->table_left_out[type][player_idx];
  if (!left_out) {
    return false;
  }
  char *key = config_table_left_out_key(config, type, player_idx, name);
  const bool same = strings_equal(key, left_out);
  free(key);
  return same;
}

// The words in the DAWG lists starting at `node_index`, memoized by list in
// `memo` (-1 for a list not counted yet).
static int64_t config_kwg_words_from(const KWG *kwg, uint32_t node_index,
                                     int64_t *memo) {
  if (node_index == 0) {
    return 0;
  }
  if (memo[node_index] >= 0) {
    return memo[node_index];
  }
  int64_t words = 0;
  bool list_ended = false;
  for (uint32_t list_idx = node_index; !list_ended; list_idx++) {
    const uint32_t node = kwg_node(kwg, list_idx);
    if (kwg_node_accepts(node)) {
      words++;
    }
    words += config_kwg_words_from(kwg, kwg_node_arc_index(node), memo);
    list_ended = kwg_node_is_end(node);
  }
  memo[node_index] = words;
  return words;
}

// The words in lexicon `lexicon`, or -1 when its .kwg cannot be read.
static int64_t config_lexicon_word_count(const Config *config,
                                         const char *lexicon) {
  ErrorStack *errors = error_stack_create();
  KWG *kwg = kwg_create(config->data_paths, lexicon, errors);
  int64_t words = -1;
  if (error_stack_is_empty(errors)) {
    const int num_nodes = kwg_get_number_of_nodes(kwg);
    int64_t *memo = malloc_or_die(sizeof(int64_t) * (size_t)num_nodes);
    for (int node_idx = 0; node_idx < num_nodes; node_idx++) {
      memo[node_idx] = -1;
    }
    words = config_kwg_words_from(kwg, kwg_get_dawg_root_node_index(kwg), memo);
    free(memo);
  }
  kwg_destroy(kwg);
  error_stack_destroy(errors);
  return words;
}

// The bytes the wordmap named `name`, for `lexicon`, takes on disk: its
// file's, or an estimate when it is not built yet. -1 when it cannot be told.
static int64_t config_table_bytes(const Config *config, const char *name,
                                  const char *lexicon) {
  const int64_t bytes =
      config_table_file_bytes(config, name, DATA_FILEPATH_TYPE_WORDMAP);
  if (bytes >= 0) {
    return bytes;
  }
  const int64_t words = config_lexicon_word_count(config, lexicon);
  return words < 0 ? -1 : words * CONFIG_WORDMAP_BYTES_PER_WORD;
}

// Whether the filesystem `built_path` is written to lacks room for a table of
// about `bytes` (-1 unknown): a third more than the estimate is asked for.
static bool config_table_lacks_disk(const char *built_path, int64_t bytes) {
  if (bytes < 0) {
    return false;
  }
  int64_t free_bytes = 0;
  char *directory = get_dirpath_from_filepath(built_path);
  const bool lacks = cfile_free_bytes(directory, &free_bytes) &&
                     free_bytes < bytes + bytes / 3;
  free(directory);
  return lacks;
}

// The disk an automatic build leaves free: the larger of this and 1% of the
// filesystem. A personal machine's disk is not the program's, as a
// contributor's is.
#define CONFIG_AUTO_TABLE_DISK_RESERVE_BYTES 10000000000LL

// The disk reserve on the filesystem holding `directory`: the larger of
// CONFIG_AUTO_TABLE_DISK_RESERVE_BYTES and 1% of the filesystem. *free_bytes
// gets the free space, or INT64_MAX when the filesystem will not say.
static int64_t config_auto_table_disk_reserve(const char *directory,
                                              int64_t *free_bytes) {
  int64_t reserve = CONFIG_AUTO_TABLE_DISK_RESERVE_BYTES;
  int64_t disk_total = 0;
  *free_bytes = INT64_MAX;
  if (directory && cfile_free_bytes(directory, free_bytes) &&
      cfile_total_bytes(directory, &disk_total) && disk_total / 100 > reserve) {
    reserve = disk_total / 100;
  }
  return reserve;
}

// The disk the tables built on first use may take together. Past it, the
// least recently used go (and are built again if a lexicon needs them).
#define CONFIG_AUTO_TABLE_CAP_BYTES 8000000000LL

// The tables a lexicon load uses, which making room for a build never
// deletes: each player's wordmap.
typedef struct ConfigTablesInUse {
  ContributeTable tables[2];
  int count;
} ConfigTablesInUse;

static void config_tables_in_use_init(ConfigTablesInUse *in_use,
                                      const char *const lexicons[2]) {
  memset(in_use, 0, sizeof(*in_use));
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    if (!lexicons[player_idx]) {
      continue;
    }
    ContributeTable *table = &in_use->tables[in_use->count++];
    table->role = CONTRIBUTE_TABLE_WMP;
    table->name = lexicons[player_idx];
    table->lexicon = lexicons[player_idx];
    table->bytes = -1;
  }
}

// Says which tables built on first use were deleted, one line each.
static void config_report_evicted_tables(const Config *config,
                                         const StringList *evicted,
                                         const char *why) {
  for (int line_idx = 0; line_idx < string_list_get_count(evicted);
       line_idx++) {
    // Each line is "<role> <name>", as the manifest has them.
    const char *line = string_list_get_string(evicted, line_idx);
    const char *space = strchr(line, ' ');
    const char *what = "table";
    for (int role_idx = 0; space && role_idx < NUMBER_OF_CONTRIBUTE_TABLE_ROLES;
         role_idx++) {
      const char *role_name =
          contribute_table_role_name((contribute_table_role_t)role_idx);
      if (strncmp(line, role_name, (size_t)(space - line)) == 0 &&
          role_name[space - line] == '\0') {
        what = contribute_table_role_description(
            (contribute_table_role_t)role_idx);
      }
    }
    thread_control_print_formatted(
        config->thread_control,
        "deleted the %s %s, built on first use and unused the longest, %s\n",
        what, space ? space + 1 : line, why);
  }
}

// Whether there is room to build a table of about `bytes` at `built_path`.
// Tables built on first use that the load does not use are deleted first,
// least recently used first, while the build would cut into the disk reserve
// config_choose_auto_tables keeps, as that choice counted on.
static bool config_make_room_for_build(const Config *config,
                                       const char *built_path, int64_t bytes,
                                       const ConfigTablesInUse *in_use) {
  char *manifest_path = contribute_tables_manifest_path_named(
      config->data_paths, AUTO_TABLE_MANIFEST_FILENAME);
  char *directory = get_dirpath_from_filepath(built_path);
  int64_t free_bytes = 0;
  const int64_t reserve =
      config_auto_table_disk_reserve(directory, &free_bytes);
  StringList *evicted = string_list_create();
  int64_t available = 0;
  (void)contribute_tables_make_room(
      manifest_path, directory, bytes, reserve, in_use->tables, in_use->count,
      contribute_tables_real_free_bytes, NULL, &available, evicted);
  config_report_evicted_tables(config, evicted, "to make room");
  string_list_destroy(evicted);
  free(directory);
  free(manifest_path);
  return !config_table_lacks_disk(built_path, bytes);
}

// Records a table just built on first use at `built_path`, and keeps the
// tables built that way within CONFIG_AUTO_TABLE_CAP_BYTES.
static void config_record_first_use_build(const Config *config,
                                          players_data_t type, const char *name,
                                          const char *built_path,
                                          const ConfigTablesInUse *in_use) {
  char *manifest_path = contribute_tables_manifest_path_named(
      config->data_paths, AUTO_TABLE_MANIFEST_FILENAME);
  contribute_tables_record_built(
      manifest_path, contribute_table_role_name(config_table_kind(type).role),
      name, built_path);
  StringList *evicted = string_list_create();
  (void)contribute_tables_trim_to(manifest_path, config->auto_table_cap_bytes,
                                  in_use->tables, in_use->count, evicted);
  config_report_evicted_tables(config, evicted,
                               "to keep them within their disk cap");
  string_list_destroy(evicted);
  free(manifest_path);
}

// Says a table is about to be built on first use: what it is, for which
// lexicon, and the disk it will take and the memory its build peaks at.
static void config_announce_table_build(const Config *config,
                                        players_data_t type, const char *name,
                                        const char *lexicon) {
  const ConfigTableKind kind = config_table_kind(type);
  const contribute_table_role_t role = kind.role;
  const int64_t bytes = config_table_bytes(config, name, lexicon);
  if (bytes < 0) {
    thread_control_print_formatted(
        config->thread_control,
        "building the %s for %s, which makes %s (once; this can take a few "
        "minutes)\n",
        contribute_table_role_description(role), lexicon, kind.speedup);
    return;
  }
  char *disk = contribute_size_text(bytes);
  char *memory =
      contribute_size_text(contribute_table_build_memory(role, bytes));
  thread_control_print_formatted(
      config->thread_control,
      "building the %s for %s, which makes %s: about %s on disk, and up to %s "
      "of memory while it builds (once; this can take a few minutes)\n",
      contribute_table_role_description(role), lexicon, kind.speedup, disk,
      memory);
  free(disk);
  free(memory);
}

// Makes the wordmap for player `player_index`'s lexicon `lexicon` available
// to load, building it from the lexicon's .kwg if it is not on disk: wordmaps
// are not downloaded (one is about thirty times the size of its lexicon), so
// the first use of a lexicon builds its wordmap, once. Returns `lexicon` when
// the wordmap is there to load, or NULL when the player plays without one --
// the lexicon has no wordmap support, the data directory cannot be written,
// there is not room for it, or the build failed -- having said why in one
// line. A NULL `lexicon` (no wordmap wanted) is returned as is. `ld_name` is
// the letter distribution the lexicon is loaded with.
static const char *
config_wordmap_for_first_use(Config *config, int player_index,
                             const char *lexicon, const char *ld_name,
                             const ConfigTablesInUse *in_use) {
  if (!lexicon) {
    return NULL;
  }
  // Every command comes through here, so the loaded wordmap is checked before
  // anything on disk.
  const char *loaded = players_data_get_data_name(
      config->players_data, PLAYERS_DATA_TYPE_WMP, player_index);
  if (loaded && strings_equal(loaded, lexicon)) {
    return lexicon;
  }
  ErrorStack *errors = error_stack_create();
  char *existing = data_filepaths_get_readable_filename(
      config->data_paths, lexicon, DATA_FILEPATH_TYPE_WORDMAP, errors);
  const bool on_disk = error_stack_is_empty(errors);
  free(existing);
  error_stack_reset(errors);
  if (on_disk) {
    error_stack_destroy(errors);
    return lexicon;
  }
  const char *why_not = config_wordmap_unsupported_reason(lexicon);
  char *built_path = NULL;
  if (!why_not) {
    built_path = data_filepaths_get_writable_filename(
        config->data_paths, lexicon, DATA_FILEPATH_TYPE_WORDMAP, errors);
    if (!error_stack_is_empty(errors)) {
      why_not = "its data directory cannot be written";
    }
    error_stack_reset(errors);
  }
  if (!why_not && !config_make_room_for_build(
                      config, built_path,
                      config_table_bytes(config, lexicon, lexicon), in_use)) {
    why_not = "there is not enough disk space for it";
  }
  if (!why_not) {
    config_announce_table_build(config, PLAYERS_DATA_TYPE_WMP, lexicon,
                                lexicon);
    const ConversionArgs args = {
        .conversion_type_string = "dawg2wordmap",
        .data_paths = config->data_paths,
        .input_and_output_name = lexicon,
        .ld_name = ld_name,
        .num_threads = config_get_num_threads(config),
    };
    convert(&args, config->conversion_results, errors);
    if (!error_stack_is_empty(errors)) {
      why_not = "it could not be built";
      error_stack_print_and_reset(errors);
      config_remember_failed_build(config, PLAYERS_DATA_TYPE_WMP, lexicon);
    } else {
      config_record_first_use_build(config, PLAYERS_DATA_TYPE_WMP, lexicon,
                                    built_path, in_use);
    }
  }
  free(built_path);
  error_stack_destroy(errors);
  if (why_not) {
    thread_control_print_formatted(config->thread_control,
                                   "playing %s without a wordmap: %s\n",
                                   lexicon, why_not);
    return NULL;
  }
  return lexicon;
}

// Loads a table option's value (or -scensus's) into *use and *automatic: true
// or false, or auto, which uses the table when this machine has room for it
// (and sets *use, the setting's "wanted"). Leaves both when the option is
// absent.
static void config_load_table_setting(const Config *config,
                                      arg_token_t arg_token, bool *use,
                                      bool *automatic,
                                      ErrorStack *error_stack) {
  const char *value = config_get_parg_value(config, arg_token, 0);
  if (!value) {
    return;
  }
  if (strings_iequal(value, "auto")) {
    *use = true;
    *automatic = true;
    return;
  }
  config_load_bool(config, arg_token, use, error_stack);
  if (error_stack_is_empty(error_stack)) {
    *automatic = false;
  }
}

// ----- Tables used when this machine has room (-wmp auto) -----

// The memory the tables never take: the system's and other programs' share.
#define CONFIG_AUTO_TABLE_MEMORY_RESERVE_BYTES 1000000000LL

// Which tables set to auto this machine has room for: the disk to store (or
// build) each, and the memory to hold them beside the search table a solve
// allocates. It is contribute's decision (contribute_choose_tables), by value
// per byte with this machine's budget:
// - disk: what is free on the data directory's filesystem, less the larger
//   of 10 GB and 1% of it;
// - memory: what is available, less a 1 GB reserve and the search table
//   (-ttfraction of the physical memory), and never more than a quarter of
//   the physical memory, so the decision does not change with whatever else
//   is open. Where the available memory cannot be read, the quarter alone.
//   A build's peak is weighed the same way but for the search table: the
//   build is over before a solve allocates it, and one allocated already is
//   not in what is available.
// A table that is not on disk is built only where missing wordmaps are (the
// command line program with fetched data). Clears the use flag of each auto
// table left out, and writes a line saying what each player's lexicon got to
// *report and what was decided, without the sizes that move from load to
// load, to *decision (both NULL when no table is auto).
static void config_choose_auto_tables(Config *config,
                                      const char *const lexicons[2],
                                      bool use[NUMBER_OF_DATA][2],
                                      char **report, char **decision) {
  *report = NULL;
  *decision = NULL;
  const players_data_t types[] = {PLAYERS_DATA_TYPE_WMP};
  const contribute_table_role_t roles[] = {CONTRIBUTE_TABLE_WMP};
  const data_filepath_t file_types[] = {DATA_FILEPATH_TYPE_WORDMAP};
  ContributeTable tables[CONFIG_AUTO_TABLE_MAX];
  int table_of[CONFIG_AUTO_TABLE_ROLES][2];
  // Auto and wanted by this load.
  bool wanted[CONFIG_AUTO_TABLE_ROLES][2];
  int count = 0;
  bool any_auto = false;
  for (int role_idx = 0; role_idx < CONFIG_AUTO_TABLE_ROLES; role_idx++) {
    for (int player_idx = 0; player_idx < 2; player_idx++) {
      table_of[role_idx][player_idx] = -1;
      const players_data_t type = types[role_idx];
      // A table left out as unusable has been reported, and takes no room.
      if (config->table_auto[type][player_idx] && use[type][player_idx] &&
          config_table_is_left_out(config, type, player_idx,
                                   lexicons[player_idx])) {
        use[type][player_idx] = false;
      }
      wanted[role_idx][player_idx] =
          config->table_auto[type][player_idx] && use[type][player_idx];
      if (!config->table_auto[type][player_idx] || !use[type][player_idx]) {
        continue;
      }
      any_auto = true;
      const char *name = lexicons[player_idx];
      // Players with the same table share it.
      for (int table_idx = 0; table_idx < count; table_idx++) {
        if (tables[table_idx].role == roles[role_idx] &&
            strings_equal(tables[table_idx].name, name)) {
          table_of[role_idx][player_idx] = table_idx;
        }
      }
      if (table_of[role_idx][player_idx] >= 0) {
        continue;
      }
      const int64_t bytes =
          config_table_file_bytes(config, name, file_types[role_idx]);
      const bool can_build =
          config->build_missing_wordmaps &&
          !config_wordmap_unsupported_reason(lexicons[player_idx]);
      if (bytes < 0 && !can_build) {
        // Not there, and not built here: left out without a budget.
        use[type][player_idx] = false;
        continue;
      }
      ContributeTable *table = &tables[count];
      memset(table, 0, sizeof(*table));
      table->role = roles[role_idx];
      table->name = name;
      table->lexicon = lexicons[player_idx];
      table->present = bytes >= 0;
      table->requested = true;
      table->bytes =
          bytes >= 0 ? bytes
                     : config_table_bytes(config, name, lexicons[player_idx]);
      const char *loaded_name =
          players_data_get_data_name(config->players_data, type, player_idx);
      table->loaded = loaded_name && strings_equal(loaded_name, name);
      table_of[role_idx][player_idx] = count++;
    }
  }
  if (!any_auto) {
    return;
  }
  ErrorStack *errors = error_stack_create();
  char *probe = data_filepaths_get_writable_filename(
      config->data_paths, lexicons[0], DATA_FILEPATH_TYPE_WORDMAP, errors);
  char *directory =
      error_stack_is_empty(errors) ? get_dirpath_from_filepath(probe) : NULL;
  free(probe);
  error_stack_destroy(errors);
  ContributeTableBudget budget = {
      .free_disk_bytes = INT64_MAX,
      .disk_reserve_bytes = CONFIG_AUTO_TABLE_DISK_RESERVE_BYTES,
      .free_memory_bytes = INT64_MAX,
      .build_memory_bytes = INT64_MAX,
      .memory_reserve_bytes = CONFIG_AUTO_TABLE_MEMORY_RESERVE_BYTES,
  };
  budget.disk_reserve_bytes =
      config_auto_table_disk_reserve(directory, &budget.free_disk_bytes);
  free(directory);
  const int64_t physical = (int64_t)get_search_memory_budget_base();
  // The search table as it is made: a power of two, which can be as little
  // as half of -ttfraction of physical memory. Charging the whole fraction
  // left a 16 GB machine about 2 GB short, so a rack info table that fit was
  // skipped with "0.0 kB free" (Windows, where little memory is available).
  const uint64_t search_table_bytes =
      transposition_table_bytes(config->tt_fraction_of_mem);
  const int64_t search_table = search_table_bytes > (uint64_t)INT64_MAX / 4
                                   ? INT64_MAX / 4
                                   : (int64_t)search_table_bytes;
  int64_t available = INT64_MAX;
  if (!get_available_memory_bytes(&available)) {
    available = INT64_MAX;
  }
  const int64_t quarter = physical / 4 + budget.memory_reserve_bytes;
  budget.free_memory_bytes =
      available == INT64_MAX ? quarter : available - search_table;
  if (budget.free_memory_bytes > quarter) {
    budget.free_memory_bytes = quarter;
  }
  budget.build_memory_bytes = available < quarter ? available : quarter;
  // Tables built on first use that this load does not use count as free
  // disk: a build deletes them, least recently used first, to make room.
  char *manifest_path = contribute_tables_manifest_path_named(
      config->data_paths, AUTO_TABLE_MANIFEST_FILENAME);
  ContributeTableManifest *manifest =
      contribute_table_manifest_read(manifest_path);
  int order[CONFIG_AUTO_TABLE_MAX];
  contribute_choose_tables(tables, count, &budget, manifest, order);
  contribute_table_manifest_destroy(manifest);
  contribute_tables_touch_used(manifest_path, tables, count);
  free(manifest_path);

  // Both players, though the report below may speak for them as one.
  StringBuilder *decided = string_builder_create();
  string_builder_add_formatted_string(decided, "%s %s", lexicons[0],
                                      lexicons[1]);
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    for (int role_idx = 0; role_idx < CONFIG_AUTO_TABLE_ROLES; role_idx++) {
      const int table_idx = table_of[role_idx][player_idx];
      if (!wanted[role_idx][player_idx] || table_idx < 0) {
        continue;
      }
      if (!tables[table_idx].chosen) {
        use[types[role_idx]][player_idx] = false;
      }
      string_builder_add_formatted_string(
          decided, " %s %d", tables[table_idx].name,
          tables[table_idx].chosen ? -1 : (int)tables[table_idx].skip);
    }
  }
  *decision = string_builder_dump_and_destroy(decided, NULL);

  StringBuilder *line = string_builder_create();
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    if (player_idx == 1 && strings_equal(lexicons[0], lexicons[1])) {
      break;
    }
    StringBuilder *used = string_builder_create();
    StringBuilder *skipped = string_builder_create();
    for (int role_idx = 0; role_idx < CONFIG_AUTO_TABLE_ROLES; role_idx++) {
      if (!wanted[role_idx][player_idx]) {
        continue;
      }
      const int table_idx = table_of[role_idx][player_idx];
      const char *what = contribute_table_role_description(roles[role_idx]);
      const char *unsupported =
          config_wordmap_unsupported_reason(lexicons[player_idx]);
      if (table_idx < 0 && unsupported) {
        string_builder_add_formatted_string(
            skipped, "%sno %s (%s)",
            string_builder_length(skipped) > 0 ? "; " : "", what, unsupported);
        continue;
      }
      if (table_idx < 0) {
        // Not on disk, and not built by itself here: say what builds it.
        char *command = get_formatted_string("convert dawg2wordmap %s",
                                             lexicons[player_idx]);
        string_builder_add_formatted_string(
            skipped, "%sno %s ('%s' builds one)",
            string_builder_length(skipped) > 0 ? "; " : "", what, command);
        free(command);
        continue;
      }
      const ContributeTable *table = &tables[table_idx];
      if (table->chosen) {
        string_builder_add_formatted_string(
            used, "%susing %s", string_builder_length(used) > 0 ? ", " : "",
            what);
        continue;
      }
      char *needed = contribute_size_text(table->needed_bytes);
      char *room = contribute_size_text(table->available_bytes);
      // Free beyond what is kept back, which the line names, so 0 free
      // isn't read as the machine having no memory at all.
      const bool disk = table->skip == CONTRIBUTE_TABLE_NO_DISK;
      const char *reserve = " beyond a 1 GB reserve";
      if (disk) {
        reserve = " beyond the disk reserve";
      } else if (table->skip == CONTRIBUTE_TABLE_NO_MEMORY_TO_HOLD) {
        reserve = " beyond the endgame search table (-ttfraction) and a 1 GB "
                  "reserve";
      }
      string_builder_add_formatted_string(
          skipped, "%s%s skipped: %s %s needed, %s free%s",
          string_builder_length(skipped) > 0 ? "; " : "", what, needed,
          disk ? "of disk" : "of memory", room, reserve);
      free(needed);
      free(room);
    }
    string_builder_add_formatted_string(
        line, "%s: %s%s%s\n", lexicons[player_idx],
        string_builder_length(used) > 0 ? string_builder_peek(used)
                                        : "no tables",
        string_builder_length(skipped) > 0 ? "; " : "",
        string_builder_peek(skipped));
    string_builder_destroy(used);
    string_builder_destroy(skipped);
  }
  *report = string_builder_dump_and_destroy(line, NULL);
}

// Says why `*names[player_idx]` goes unused, and clears it, and the other
// player's if they share it under auto, remembering each so the next load
// passes it over.
static void config_leave_out_table(Config *config, players_data_t type,
                                   const char **names[2], int player_idx,
                                   const char *why) {
  const char *name = *names[player_idx];
  thread_control_print_formatted(config->thread_control,
                                 "playing without the %s %s: %s\n",
                                 config_table_kind(type).noun, name, why);
  for (int other_idx = 0; other_idx < 2; other_idx++) {
    if (!*names[other_idx] || !strings_equal(*names[other_idx], name) ||
        !config->table_auto[type][other_idx]) {
      continue;
    }
    free(config->table_left_out[type][other_idx]);
    config->table_left_out[type][other_idx] =
        config_table_left_out_key(config, type, other_idx, name);
    if (other_idx != player_idx) {
      *names[other_idx] = NULL;
    }
  }
  *names[player_idx] = NULL;
}

// The player whose auto table cannot be loaded, tried alone, or -1, with why
// in *why, which the caller frees.
static int config_failing_auto_table(Config *config, players_data_t type,
                                     const char **names[2], char **why) {
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    if (!*names[player_idx] || !config->table_auto[type][player_idx]) {
      continue;
    }
    ErrorStack *errors = error_stack_create();
    players_data_set(config->players_data, type, config->data_paths,
                     player_idx == 0 ? *names[0] : NULL,
                     player_idx == 1 ? *names[1] : NULL, errors);
    const bool failed = !error_stack_is_empty(errors);
    if (failed) {
      *why = error_stack_get_string_and_reset(errors);
    }
    error_stack_destroy(errors);
    if (failed) {
      return player_idx;
    }
  }
  return -1;
}

// Loads the tables `names` gives. Auto means use it if it can be used, so one
// that cannot be loaded, such as an old version or a damaged file, is left out
// like one this machine has no room for; any other failure is an error.
static void config_load_tables_or_leave_out(Config *config, players_data_t type,
                                            const char **names[2],
                                            ErrorStack *error_stack) {
  while (true) {
    players_data_set(config->players_data, type, config->data_paths, *names[0],
                     *names[1], error_stack);
    if (error_stack_is_empty(error_stack)) {
      return;
    }
    char *why = NULL;
    const int failing = config_failing_auto_table(config, type, names, &why);
    if (failing < 0) {
      return;
    }
    error_stack_reset(error_stack);
    config_leave_out_table(config, type, names, failing, trim(why));
    free(why);
  }
}

// The letter distribution a lexicon load uses: `new_ld_name` if given, else
// `lexicon`'s default when defaults are asked for or none is loaded, else the
// loaded one's.
static char *config_updated_ld_name(const Config *config,
                                    const char *new_ld_name, bool use_default,
                                    const char *lexicon,
                                    ErrorStack *error_stack) {
  if (new_ld_name) {
    return string_duplicate(new_ld_name);
  }
  if (use_default || !config->ld) {
    return ld_get_default_name_from_lexicon_name(lexicon, error_stack);
  }
  return string_duplicate(ld_get_name(config->ld));
}

// A lexicon missing from data `data fetch` put there may be a newer edition
// than that data holds: says how to get the latest.
static void config_add_lexicon_fetch_hint(const Config *config,
                                          ErrorStack *error_stack) {
  if (error_stack_top(error_stack) != ERROR_STATUS_FILEPATH_FILE_NOT_FOUND) {
    return;
  }
  char *data_dir = cpath_list_first(config->data_paths);
  const bool fetched =
      data_dir && data_fetch_get_state(data_dir) == DATA_FETCH_STATE_FETCHED;
  free(data_dir);
  if (fetched) {
    error_stack_push(
        error_stack, ERROR_STATUS_FILEPATH_FILE_NOT_FOUND,
        string_duplicate("Run `magpie data fetch` to get the latest lexica."));
  }
}

static void config_load_lexicon_dependent_data_internal(
    Config *config, const char *new_lexicon_name,
    const char *new_p1_lexicon_name, const char *new_p2_lexicon_name,
    const char *new_leaves_name, const char *new_p1_leaves_name,
    const char *new_p2_leaves_name, const char *new_ld_name,
    const bool use_wmp_has_value, const bool p1_use_wmp_has_value,
    const bool p2_use_wmp_has_value, const bool is_loading_game_history,
    ErrorStack *error_stack) {
  // Lexical player data

  // For both the kwg and klv, we disallow any non-NULL -> NULL transitions.
  // Once the kwg and klv are set for both players, they can change to new
  // lexica or leave values, but they can never change to NULL. Therefore, if
  // new names are NULL, it means they weren't specified for this command and
  // the existing kwg and klv types should persist.

  // Shared names serve as defaults when per-player names are not specified.
  if (!new_p1_lexicon_name) {
    new_p1_lexicon_name = new_lexicon_name;
  }
  if (!new_p2_lexicon_name) {
    new_p2_lexicon_name = new_lexicon_name;
  }
  if (!new_p1_leaves_name) {
    new_p1_leaves_name = new_leaves_name;
  }
  if (!new_p2_leaves_name) {
    new_p2_leaves_name = new_leaves_name;
  }

  // Load the lexicons
  const char *existing_p1_lexicon_name = players_data_get_data_name(
      config->players_data, PLAYERS_DATA_TYPE_KWG, 0);
  const char *existing_p2_lexicon_name = players_data_get_data_name(
      config->players_data, PLAYERS_DATA_TYPE_KWG, 1);

  const char *updated_p1_lexicon_name = new_p1_lexicon_name;
  if (!updated_p1_lexicon_name) {
    updated_p1_lexicon_name = existing_p1_lexicon_name;
  }

  const char *updated_p2_lexicon_name = new_p2_lexicon_name;
  if (!updated_p2_lexicon_name) {
    updated_p2_lexicon_name = existing_p2_lexicon_name;
  }

  // Both or neither players must have lexical data
  if (!updated_p1_lexicon_name && updated_p2_lexicon_name) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_LEXICON_MISSING,
                     string_duplicate("missing lexicon for player 1"));
    return;
  }
  if (updated_p1_lexicon_name && !updated_p2_lexicon_name) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_LEXICON_MISSING,
                     string_duplicate("missing lexicon for player 2"));
    return;
  }

  // Each player's setting for each table: true, false, or auto -- use it
  // when this machine has room (config->table_auto). wmp / w1 / w2: the
  // per-player arg overrides the shared one. The settings persist; what a
  // load uses is decided below, from them, every time.
  const players_data_t table_types[] = {PLAYERS_DATA_TYPE_WMP};
  const arg_token_t shared_tokens[] = {ARG_TOKEN_USE_WMP};
  const arg_token_t player_tokens[][2] = {
      {ARG_TOKEN_P1_USE_WMP, ARG_TOKEN_P2_USE_WMP}};
  const bool shared_has_value[] = {use_wmp_has_value};
  const bool player_has_value[][2] = {
      {p1_use_wmp_has_value, p2_use_wmp_has_value}};
  bool use[NUMBER_OF_DATA][2] = {{false}};
  for (int table_idx = 0; table_idx < CONFIG_AUTO_TABLE_ROLES; table_idx++) {
    const players_data_t type = table_types[table_idx];
    bool player_use[2];
    bool player_auto[2];
    for (int player_idx = 0; player_idx < 2; player_idx++) {
      player_use[player_idx] = players_data_get_use_when_available(
          config->players_data, type, player_idx);
      player_auto[player_idx] = config->table_auto[type][player_idx];
    }
    if (shared_has_value[table_idx]) {
      config_load_table_setting(config, shared_tokens[table_idx],
                                &player_use[0], &player_auto[0], error_stack);
      if (!error_stack_is_empty(error_stack)) {
        return;
      }
      player_use[1] = player_use[0];
      player_auto[1] = player_auto[0];
    }
    for (int player_idx = 0; player_idx < 2; player_idx++) {
      if (player_has_value[table_idx][player_idx]) {
        config_load_table_setting(config, player_tokens[table_idx][player_idx],
                                  &player_use[player_idx],
                                  &player_auto[player_idx], error_stack);
        if (!error_stack_is_empty(error_stack)) {
          return;
        }
      }
      players_data_set_use_when_available(config->players_data, type,
                                          player_idx, player_use[player_idx]);
      config->table_auto[type][player_idx] = player_auto[player_idx];
      use[type][player_idx] = player_use[player_idx];
    }
  }

  // Both lexicons are not specified, so we don't
  // load any of the lexicon dependent data
  if (!updated_p1_lexicon_name && !updated_p2_lexicon_name) {
    // We can use the new_* variables here since if lexicons
    // are null, it is guaranteed that there are no leaves or ld
    // since they are all set after this if check.
    if (new_p1_leaves_name || new_p2_leaves_name || new_ld_name) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONFIG_LOAD_LEXICON_MISSING,
          string_duplicate(
              "cannot set leaves or letter distribution without a lexicon"));
    }
    return;
  }

  const bool lex_lex_is_compat = lex_lex_compat(
      updated_p1_lexicon_name, updated_p2_lexicon_name, error_stack);

  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  if (!lex_lex_is_compat) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_INCOMPATIBLE_LEXICONS,
        get_formatted_string("lexicons are incompatible: %s, %s",
                             updated_p1_lexicon_name, updated_p2_lexicon_name));
    return;
  }

  // Set the use_default bool here because the 'existing_p1_lexicon_name'
  // variable might be free'd in players_data_set.
  const bool use_default = !lex_lex_compat(
      updated_p1_lexicon_name, existing_p1_lexicon_name, error_stack);

  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // Load lexica
  players_data_set(config->players_data, PLAYERS_DATA_TYPE_KWG,
                   config->data_paths, updated_p1_lexicon_name,
                   updated_p2_lexicon_name, error_stack);

  if (!error_stack_is_empty(error_stack)) {
    config_add_lexicon_fetch_hint(config, error_stack);
    return;
  }

  // Load the leaves

  const char *existing_p1_leaves_name = players_data_get_data_name(
      config->players_data, PLAYERS_DATA_TYPE_KLV, 0);
  char *updated_p1_leaves_name = NULL;
  if (new_p1_leaves_name) {
    updated_p1_leaves_name = string_duplicate(new_p1_leaves_name);
  } else if (use_default || !existing_p1_leaves_name) {
    updated_p1_leaves_name = get_default_klv_name(updated_p1_lexicon_name);
  } else {
    updated_p1_leaves_name = string_duplicate(existing_p1_leaves_name);
  }

  const char *existing_p2_leaves_name = players_data_get_data_name(
      config->players_data, PLAYERS_DATA_TYPE_KLV, 1);
  char *updated_p2_leaves_name = NULL;
  if (new_p2_leaves_name) {
    updated_p2_leaves_name = string_duplicate(new_p2_leaves_name);
  } else if (use_default || !existing_p2_leaves_name) {
    updated_p2_leaves_name = get_default_klv_name(updated_p2_lexicon_name);
  } else {
    updated_p2_leaves_name = string_duplicate(existing_p2_leaves_name);
  }

  const bool leaves_and_lexicons_are_compatible = lexicons_and_leaves_compat(
      updated_p1_lexicon_name, updated_p1_leaves_name, updated_p2_lexicon_name,
      updated_p2_leaves_name, error_stack);

  if (error_stack_is_empty(error_stack)) {
    if (!leaves_and_lexicons_are_compatible) {
      error_stack_push(error_stack,
                       ERROR_STATUS_CONFIG_LOAD_INCOMPATIBLE_LEXICONS,
                       get_formatted_string(
                           "one or more of the leaves are incompatible with "
                           "the current lexicons or each other: %s, %s",
                           updated_p1_leaves_name, updated_p2_leaves_name));
    } else {
      players_data_set(config->players_data, PLAYERS_DATA_TYPE_KLV,
                       config->data_paths, updated_p1_leaves_name,
                       updated_p2_leaves_name, error_stack);
      autoplay_results_set_klv(config->autoplay_results,
                               players_data_get_data(config->players_data,
                                                     PLAYERS_DATA_TYPE_KLV, 0));
    }
  }

  free(updated_p1_leaves_name);
  free(updated_p2_leaves_name);

  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // The tables. Those set to auto are used if this machine has room for
  // them, as config_choose_auto_tables decides, which says so in a line when
  // what it decided changes.
  const char *lexicons[2] = {updated_p1_lexicon_name, updated_p2_lexicon_name};
  // The tables are built for the letter distribution loaded below.
  char *table_ld_name = config_updated_ld_name(
      config, new_ld_name, use_default, updated_p1_lexicon_name, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    free(table_ld_name);
    return;
  }
  char *report = NULL;
  char *decision = NULL;
  config_choose_auto_tables(config, lexicons, use, &report, &decision);
  ConfigTablesInUse in_use;
  config_tables_in_use_init(&in_use, lexicons);
  if (report && !strings_equal(decision, config->auto_table_report)) {
    thread_control_print_formatted(config->thread_control, "%s", report);
    free(config->auto_table_report);
    config->auto_table_report = decision;
    decision = NULL;
  }
  free(report);
  free(decision);

  // The wordmaps. For the wmp, we allow non-NULL -> NULL transitions.
  const char *p1_wmp_name =
      use[PLAYERS_DATA_TYPE_WMP][0] ? updated_p1_lexicon_name : NULL;
  const char *p2_wmp_name =
      use[PLAYERS_DATA_TYPE_WMP][1] ? updated_p2_lexicon_name : NULL;
  if (config->build_missing_wordmaps) {
    // Players with the same lexicon share its wordmap, so it is built, or
    // found missing and reported, once rather than once per player.
    const bool same_wordmap =
        p1_wmp_name && p2_wmp_name && strings_equal(p1_wmp_name, p2_wmp_name);
    p1_wmp_name = config_wordmap_for_first_use(config, 0, p1_wmp_name,
                                               table_ld_name, &in_use);
    p2_wmp_name = same_wordmap
                      ? p1_wmp_name
                      : config_wordmap_for_first_use(config, 1, p2_wmp_name,
                                                     table_ld_name, &in_use);
  }
  const char **wmp_names[2] = {&p1_wmp_name, &p2_wmp_name};
  config_load_tables_or_leave_out(config, PLAYERS_DATA_TYPE_WMP, wmp_names,
                                  error_stack);
  free(table_ld_name);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // Load letter distribution

  const char *existing_ld_name = NULL;
  if (config->ld) {
    existing_ld_name = ld_get_name(config->ld);
  }
  char *updated_ld_name = config_updated_ld_name(
      config, new_ld_name, use_default, updated_p1_lexicon_name, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    free(updated_ld_name);
    return;
  }

  const bool lex_ld_is_compat =
      lex_ld_compat(updated_p1_lexicon_name, updated_ld_name, error_stack);
  if (error_stack_is_empty(error_stack)) {
    if (!lex_ld_is_compat) {
      error_stack_push(
          error_stack,
          ERROR_STATUS_CONFIG_LOAD_INCOMPATIBLE_LETTER_DISTRIBUTION,
          get_formatted_string(
              "lexicon %s is incompatible with letter distribution %s",
              updated_p1_lexicon_name, updated_ld_name));
    } else {
      // If the letter distribution name has changed, update it
      config->ld_changed = false;
      if (!strings_equal(updated_ld_name, existing_ld_name)) {
        ld_destroy(config->ld);
        config->ld =
            ld_create(config->data_paths, updated_ld_name, error_stack);
        if (error_stack_is_empty(error_stack)) {
          config->ld_changed = true;
          config_invalidate_everything(config, is_loading_game_history);
        }
      }
      if (error_stack_is_empty(error_stack)) {
        autoplay_results_set_ld(config->autoplay_results, config->ld);
      }
    }
  }
  free(updated_ld_name);
}

// Prepares the loaded PAT weights for the lexica the players have now. Weights
// that are loaded and not prepared play without an error, but not as the player
// they were fitted for.
static void config_prepare_pat_weights(const Config *config,
                                       ErrorStack *error_stack) {
  // The PAT's lexicon tables (hook flexibility, floater extension sets,
  // through tables) belong to the lexicon, so rebuild them from each
  // player's own KWG whenever data may have changed (cheap: one walk).
  // One weights object cannot serve two lexica: its tables would be
  // whichever player's was prepared last, silently wrong for the other,
  // so that combination is refused rather than approximated.
  if (config->ld) {
    const PATWeights *p1_pat = players_data_get_pat(config->players_data, 0);
    const PATWeights *p2_pat = players_data_get_pat(config->players_data, 1);
    const KWG *p1_kwg = players_data_get_kwg(config->players_data, 0);
    const KWG *p2_kwg = players_data_get_kwg(config->players_data, 1);
    if (p1_pat && p1_pat == p2_pat && p1_kwg != p2_kwg) {
      error_stack_push(
          error_stack, ERROR_STATUS_PAT_INVALID_ROW,
          get_formatted_string(
              "PAT '%s' is shared by both players but the players use "
              "different lexicons; a PAT's lexicon tables belong to one "
              "lexicon, so give each player their own copy (e.g. the same "
              "file under two names) or use one lexicon",
              pat_get_name(p1_pat)));
      return;
    }
    for (int player_index = 0; player_index < 2; player_index++) {
      PATWeights *player_pat =
          players_data_get_pat(config->players_data, player_index);
      // Weights the players share, which are of one lexicon (see above),
      // were prepared for the first player.
      const bool prepared_for_first_player =
          player_index == 1 && player_pat == p1_pat;
      if (player_pat && !prepared_for_first_player) {
        pat_prepare_hook_flex(
            player_pat,
            players_data_get_kwg(config->players_data, player_index),
            config->ld);
        pat_prepare_utility(player_pat, config->data_paths, config->ld,
                            error_stack);
        if (!error_stack_is_empty(error_stack)) {
          return;
        }
      }
    }
  }
}

// ----- Pre-endgame adjustments (-pegadjust) -----

// Applies the pre-endgame adjustment options of the command being loaded. A
// player's setting is a table's name, none, or auto (see
// config_load_auto_named_table), as for the PAT weights (see
// config_load_data). The "pegadjust1" and "pegadjust2" options
// override "pegadjust", and an unset option keeps the player's setting. A
// named table that cannot be loaded is an error, which leaves the settings
// and the tables as they were.
// The inference temperature options (inftemps, inftemps1 and inftemps2) work
// the same way, by this function's general form.
static void config_load_named_table_options(Config *config, players_data_t type,
                                            arg_token_t token,
                                            arg_token_t p1_token,
                                            arg_token_t p2_token,
                                            ErrorStack *error_stack) {
  bool player_auto[2];
  // Copies, since loading may free the table a loaded name belongs to.
  char *names[2];
  bool any_set = false;
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    const char *value = config_get_player_arg_value(config, token, p1_token,
                                                    p2_token, player_idx);
    player_auto[player_idx] = config->table_auto[type][player_idx];
    // A player set to auto keeps its table until its lexicon is loaded.
    const char *name =
        players_data_get_data_name(config->players_data, type, player_idx);
    if (value) {
      any_set = true;
      player_auto[player_idx] = config_arg_value_is_auto(value);
      if (!player_auto[player_idx]) {
        name = strings_iequal(value, "none") ? NULL : value;
      }
    }
    names[player_idx] = string_duplicate_allow_null(name);
  }
  if (any_set) {
    players_data_set(config->players_data, type, config->data_paths, names[0],
                     names[1], error_stack);
    if (error_stack_is_empty(error_stack)) {
      config->table_auto[type][0] = player_auto[0];
      config->table_auto[type][1] = player_auto[1];
    }
  }
  free(names[0]);
  free(names[1]);
}

static void config_load_peg_adjust_options(Config *config,
                                           ErrorStack *error_stack) {
  config_load_named_table_options(config, PLAYERS_DATA_TYPE_PEG_ADJUST,
                                  ARG_TOKEN_PEG_ADJUST, ARG_TOKEN_P1_PEG_ADJUST,
                                  ARG_TOKEN_P2_PEG_ADJUST, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_named_table_options(
      config, PLAYERS_DATA_TYPE_INFERENCE_TEMPERATURES,
      ARG_TOKEN_INFERENCE_TEMPERATURES, ARG_TOKEN_P1_INFERENCE_TEMPERATURES,
      ARG_TOKEN_P2_INFERENCE_TEMPERATURES, error_stack);
}

// ----- Pool shift (-poolshift) -----

// Applies the pool shift options of the command being loaded: each player's
// weight, "poolshift1" and "poolshift2" overriding "poolshift". An unset
// option keeps the player's weight.
static void config_load_pool_shift_options(Config *config,
                                           ErrorStack *error_stack) {
  int weights[2];
  bool is_auto[2];
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    weights[player_idx] = config->pool_shift_weights[player_idx];
    is_auto[player_idx] = config->pool_shift_auto[player_idx];
    const arg_token_t player_token =
        player_idx == 0 ? ARG_TOKEN_P1_POOL_SHIFT : ARG_TOKEN_P2_POOL_SHIFT;
    const arg_token_t token =
        config_get_parg_num_set_values(config, player_token) > 0
            ? player_token
            : ARG_TOKEN_POOL_SHIFT;
    if (!config_get_parg_value(config, token, 0)) {
      continue;
    }
    is_auto[player_idx] =
        config_arg_value_is_auto(config_get_parg_value(config, token, 0));
    if (is_auto[player_idx]) {
      weights[player_idx] = 0;
      continue;
    }
    if (strings_iequal(config_get_parg_value(config, token, 0), "exact")) {
      weights[player_idx] = POOL_SHIFT_EXACT_WEIGHT_MILLI;
      continue;
    }
    double weight = 0;
    config_load_double(config, token, 0,
                       (double)POOL_SHIFT_MAX_WEIGHT_MILLI / 1000.0, &weight,
                       error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    weights[player_idx] = (int)lround(weight * 1000.0);
  }
  config->pool_shift_weights[0] = weights[0];
  config->pool_shift_weights[1] = weights[1];
  config->pool_shift_auto[0] = is_auto[0];
  config->pool_shift_auto[1] = is_auto[1];
}

// Whether the command being executed trains static values: the leaves
// (leavegen, census), PAT weights (patgen), or the pre-endgame adjustments
// themselves (pegfit).
static bool config_exec_trains_static_values(const Config *config) {
  return config->exec_parg_token == ARG_TOKEN_LEAVE_GEN ||
         config->exec_parg_token == ARG_TOKEN_CENSUS ||
         config->exec_parg_token == ARG_TOKEN_PAT_GEN ||
         config->exec_parg_token == ARG_TOKEN_PEG_FIT;
}

static void config_destroy_exact_leave_values(Config *config) {
  if (config->exact_leave_values[1] != config->exact_leave_values[0]) {
    rack_value_table_destroy(config->exact_leave_values[1]);
  }
  rack_value_table_destroy(config->exact_leave_values[0]);
  config->exact_leave_values[0] = NULL;
  config->exact_leave_values[1] = NULL;
}

// The weight the player's plays take for the command being executed. The
// commands that train static values play without the pool shift for their
// load, as they do without the pre-endgame adjustments. So does autoplay for
// a player set to auto, and inftempfit, whose games are autoplay's: exact
// leave values make static autoplay many times slower, so they are for whoever
// asks for them, and what inftempfit fits does not depend on the tables the
// data happens to hold. So does the load of a settings file (see
// config_load_settings). Auto otherwise is the exact leave values, or a weight
// without their table (see config_fall_back_from_exact_pool_shift).
static int config_pool_shift_weight_for_command(const Config *config,
                                                int player_idx) {
  if (config_exec_trains_static_values(config)) {
    return 0;
  }
  if (!config->pool_shift_auto[player_idx]) {
    return config->pool_shift_weights[player_idx];
  }
  const bool plays_autoplay =
      config->exec_parg_token == ARG_TOKEN_AUTOPLAY ||
      config->exec_parg_token == ARG_TOKEN_INFERENCE_TEMPERATURE_FIT;
  return plays_autoplay || config->pool_shift_auto_waits
             ? 0
             : POOL_SHIFT_EXACT_WEIGHT_MILLI;
}

// Has a player set to auto, whose leaves have no rack value table that can be
// used, take the pool shift at the weight that scored best in static play.
// Leaves without a table are played so unsaid, as a lexicon without its own
// adjustments is; a table that is there and cannot be used is said once.
static void config_fall_back_from_exact_pool_shift(Config *config,
                                                   int player_idx,
                                                   const char *leaves_name,
                                                   const char *why) {
  players_data_set_pool_shift_weight(config->players_data, player_idx,
                                     POOL_SHIFT_EXACT_ROLLOUT_WEIGHT_MILLI);
  if (config_table_file_bytes(config, leaves_name,
                              DATA_FILEPATH_TYPE_RACK_VALUE_TABLE) < 0) {
    return;
  }
  char *report = get_formatted_string(
      "playing without the rack value table %s: %s\n", leaves_name, why);
  // The other player's report counts too: both have it when they share leaves.
  if (!strings_equal(report, config->pool_shift_reports[0]) &&
      !strings_equal(report, config->pool_shift_reports[1])) {
    thread_control_print_formatted(config->thread_control, "%s", report);
  }
  free(config->pool_shift_reports[player_idx]);
  config->pool_shift_reports[player_idx] = report;
}

// Loads the full racks' values of each player whose leave values are exact
// (-poolshift exact, or auto), keeping those already loaded under the same
// name, and gives them to the players' pool shift tables. Values that cannot
// be used are an error for a player set to exact, and leave one set to auto
// with a weight instead.
static void config_update_exact_leave_values(Config *config,
                                             ErrorStack *error_stack) {
  RackValueTable *old_values[2] = {config->exact_leave_values[0],
                                   config->exact_leave_values[1]};
  RackValueTable *new_values[2] = {NULL, NULL};
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    const int weight_milli =
        players_data_get_pool_shift_weight(config->players_data, player_idx);
    if (weight_milli != POOL_SHIFT_EXACT_WEIGHT_MILLI) {
      continue;
    }
    const char *leaves_name = players_data_get_data_name(
        config->players_data, PLAYERS_DATA_TYPE_KLV, player_idx);
    if (leaves_name == NULL) {
      continue;
    }
    for (int other_idx = 0; other_idx < 2 && new_values[player_idx] == NULL;
         other_idx++) {
      RackValueTable *loaded =
          other_idx < player_idx ? new_values[other_idx] : NULL;
      if (loaded == NULL) {
        loaded = old_values[other_idx];
      }
      if (loaded != NULL &&
          strings_equal(rack_value_table_get_name(loaded), leaves_name)) {
        new_values[player_idx] = loaded;
      }
    }
    if (new_values[player_idx] == NULL) {
      ErrorStack *load_errors = error_stack_create();
      new_values[player_idx] = rack_value_table_create(
          config_get_data_paths(config), leaves_name, false,
          config->pool_shift_auto[player_idx] ? load_errors : error_stack);
      if (!error_stack_is_empty(load_errors)) {
        char *why = error_stack_get_string_and_reset(load_errors);
        config_fall_back_from_exact_pool_shift(config, player_idx, leaves_name,
                                               why);
        free(why);
      }
      error_stack_destroy(load_errors);
    }
  }
  const RackValueTable *const given_values[2] = {new_values[0], new_values[1]};
  (void)players_data_set_pool_shift_exact_values(config->players_data,
                                                 given_values, config->ld);
  bool all_set = true;
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    const PoolShiftTable *table =
        players_data_get_pool_shift_table(config->players_data, player_idx);
    if (players_data_get_pool_shift_weight(config->players_data, player_idx) !=
            POOL_SHIFT_EXACT_WEIGHT_MILLI ||
        (table != NULL && table->exact_values != NULL)) {
      continue;
    }
    const char *leaves_name = players_data_get_data_name(
        config->players_data, PLAYERS_DATA_TYPE_KLV, player_idx);
    if (!config->pool_shift_auto[player_idx]) {
      all_set = false;
    } else if (leaves_name != NULL) {
      config_fall_back_from_exact_pool_shift(
          config, player_idx, leaves_name,
          "it was made with other leaves or another letter distribution");
    }
  }
  for (int old_idx = 0; old_idx < 2; old_idx++) {
    const bool already_freed = old_idx == 1 && old_values[1] == old_values[0];
    if (old_values[old_idx] != NULL && !already_freed &&
        old_values[old_idx] != new_values[0] &&
        old_values[old_idx] != new_values[1]) {
      rack_value_table_destroy(old_values[old_idx]);
    }
  }
  config->exact_leave_values[0] = new_values[0];
  config->exact_leave_values[1] = new_values[1];
  if (error_stack_is_empty(error_stack) && !all_set) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_INCOMPATIBLE_RACK_VALUE_TABLE,
        string_duplicate("the exact leave values need a rack value table "
                         "made with the player's leaves and letter "
                         "distribution"));
  }
}

// Gives the players' data the pool shift weights and has it build or free
// the pool shift tables to match them and the leaves now loaded. The live
// game's players are given the result here, since a table they read may just
// have been freed.
static void config_update_pool_shift(Config *config, ErrorStack *error_stack) {
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    players_data_set_pool_shift_weight(
        config->players_data, player_idx,
        config_pool_shift_weight_for_command(config, player_idx));
  }
  players_data_update_pool_shift(config->players_data, config->ld);
  config_update_exact_leave_values(config, error_stack);
  if (config->game) {
    for (int player_idx = 0; player_idx < 2; player_idx++) {
      player_set_pool_shift(
          game_get_player(config->game, player_idx),
          players_data_get_pool_shift_table(config->players_data, player_idx),
          players_data_get_pool_shift_weight(config->players_data, player_idx));
    }
  }
}

// Loads the pre-endgame adjustments of each player set to auto: its lexicon's
// own, <lexicon>_pegadjust, where the data has them, so that the table
// follows the lexicon; a lexicon without a table is played without one. As
// with the other tables under auto, a table that cannot be loaded is said
// once and left out rather than an error. The commands that train static
// values play without the table for their load, so that what they train
// does not depend on the tables the data happens to hold, and pegfit does
// not refit on top of the table it is about to replace; the settings stand.
//
// The inference temperatures work the same way, by this function's general
// form, but follow the player's leaves (named by owner_type) rather than its
// lexicon, and no command plays without them.
static void config_load_auto_named_table(Config *config, players_data_t type,
                                         players_data_t owner_type,
                                         const char *suffix, bool plays_without,
                                         ErrorStack *error_stack) {
  const data_filepath_t file_type = config_table_kind(type).file_type;
  // Copies, since loading may free the table a loaded name belongs to.
  char *names[2];
  bool any_changed = false;
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    const char *loaded_name =
        players_data_get_data_name(config->players_data, type, player_idx);
    if (!config->table_auto[type][player_idx]) {
      names[player_idx] = string_duplicate_allow_null(loaded_name);
      continue;
    }
    names[player_idx] = NULL;
    const char *owner = players_data_get_data_name(config->players_data,
                                                   owner_type, player_idx);
    if (owner && !plays_without) {
      char *name = get_formatted_string("%s%s", owner, suffix);
      if (config_table_file_bytes(config, name, file_type) >= 0 &&
          !config_table_is_left_out(config, type, player_idx, name)) {
        names[player_idx] = name;
      } else {
        free(name);
      }
    }
    if (!strings_equal(names[player_idx], loaded_name)) {
      any_changed = true;
    }
  }
  if (any_changed) {
    const char *p1_name = names[0];
    const char *p2_name = names[1];
    const char **names_to_load[2] = {&p1_name, &p2_name};
    config_load_tables_or_leave_out(config, type, names_to_load, error_stack);
  }
  free(names[0]);
  free(names[1]);
}

// The lexical data each player borrows. Data reloaded under a new name can
// land at the freed data's address, so the name is kept as well as the
// pointer.
typedef struct LexicalDataIdentity {
  const void *data[NUMBER_OF_DATA][2];
  char *names[NUMBER_OF_DATA][2];
} LexicalDataIdentity;

static void lexical_data_identity_capture(const PlayersData *players_data,
                                          LexicalDataIdentity *identity) {
  for (int data_idx = 0; data_idx < NUMBER_OF_DATA; data_idx++) {
    for (int player_idx = 0; player_idx < 2; player_idx++) {
      identity->data[data_idx][player_idx] = players_data_get_data(
          players_data, (players_data_t)data_idx, player_idx);
      identity->names[data_idx][player_idx] =
          string_duplicate_allow_null(players_data_get_data_name(
              players_data, (players_data_t)data_idx, player_idx));
    }
  }
}

static bool
lexical_data_identity_matches_type(const PlayersData *players_data,
                                   const LexicalDataIdentity *identity,
                                   const players_data_t data_type) {
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    if (identity->data[data_type][player_idx] !=
            players_data_get_data(players_data, data_type, player_idx) ||
        !strings_equal(
            identity->names[data_type][player_idx],
            players_data_get_data_name(players_data, data_type, player_idx))) {
      return false;
    }
  }
  return true;
}

static bool lexical_data_identity_matches(const PlayersData *players_data,
                                          const LexicalDataIdentity *identity) {
  for (int data_idx = 0; data_idx < NUMBER_OF_DATA; data_idx++) {
    if (!lexical_data_identity_matches_type(players_data, identity,
                                            (players_data_t)data_idx)) {
      return false;
    }
  }
  return true;
}

static void lexical_data_identity_destroy(LexicalDataIdentity *identity) {
  for (int data_idx = 0; data_idx < NUMBER_OF_DATA; data_idx++) {
    for (int player_idx = 0; player_idx < 2; player_idx++) {
      free(identity->names[data_idx][player_idx]);
    }
  }
}

// Rebuilds every game that borrows the players' lexical data against the data
// now loaded: the live game, and the start game each endgame result keeps to
// replay its lines, whether live or saved on a turn of the game history.
static void config_rebuild_lexical_games(Config *config) {
  GameArgs game_args;
  config_fill_game_args(config, &game_args);
  if (config->game) {
    game_update(config->game, &game_args);
  }
  endgame_results_update_start_game(config->endgame_results, &game_args);
  const int num_events = game_history_get_num_events(config->game_history);
  for (int event_idx = 0; event_idx < num_events; event_idx++) {
    EndgameResults *saved_endgame_results = game_event_get_endgame_results(
        game_history_get_event(config->game_history, event_idx));
    if (saved_endgame_results) {
      endgame_results_update_start_game(saved_endgame_results, &game_args);
    }
  }
}

// Loading new lexical data frees the data it replaces, which the live game and
// the endgame results still borrow until they are rebuilt. A new letter
// distribution instead drops the game and the results (see
// config_invalidate_everything), since their racks and bag no longer fit.
// The pre-endgame adjustments of the players set to auto are part of the
// load, whoever loads the lexicon: a command, a game file, or the way back
// from one that failed to load.
void config_load_lexicon_dependent_data(
    Config *config, const char *new_lexicon_name,
    const char *new_p1_lexicon_name, const char *new_p2_lexicon_name,
    const char *new_leaves_name, const char *new_p1_leaves_name,
    const char *new_p2_leaves_name, const char *new_ld_name,
    const bool use_wmp_has_value, const bool p1_use_wmp_has_value,
    const bool p2_use_wmp_has_value, const bool is_loading_game_history,
    ErrorStack *error_stack) {
  LexicalDataIdentity identity_before;
  lexical_data_identity_capture(config->players_data, &identity_before);
  config->ld_changed = false;
  config_load_lexicon_dependent_data_internal(
      config, new_lexicon_name, new_p1_lexicon_name, new_p2_lexicon_name,
      new_leaves_name, new_p1_leaves_name, new_p2_leaves_name, new_ld_name,
      use_wmp_has_value, p1_use_wmp_has_value, p2_use_wmp_has_value,
      is_loading_game_history, error_stack);
  if (error_stack_is_empty(error_stack)) {
    config_load_auto_named_table(
        config, PLAYERS_DATA_TYPE_PEG_ADJUST, PLAYERS_DATA_TYPE_KWG,
        LEXICON_PEG_ADJUST_SUFFIX, config_exec_trains_static_values(config),
        error_stack);
  }
  if (error_stack_is_empty(error_stack)) {
    config_load_auto_named_table(
        config, PLAYERS_DATA_TYPE_INFERENCE_TEMPERATURES, PLAYERS_DATA_TYPE_KLV,
        LEAVES_INFERENCE_TEMPERATURES_SUFFIX,
        /*plays_without=*/false, error_stack);
  }
  if (error_stack_is_empty(error_stack)) {
    config_update_pool_shift(config, error_stack);
  }
  if (!config->ld_changed && config->ld &&
      !lexical_data_identity_matches(config->players_data, &identity_before)) {
    config_rebuild_lexical_games(config);
  }
  if (config->ld_changed ||
      !lexical_data_identity_matches_type(
          config->players_data, &identity_before, PLAYERS_DATA_TYPE_KWG)) {
    config_clear_endgame_tt(config);
  }
  lexical_data_identity_destroy(&identity_before);
}

// Loads a new board layout by name. If the layout name changes and the load
// succeeds, invalidates all derived results (sim, inference, endgame) and
// resets the game history, since board geometry affects move generation and
// scoring. A game history being loaded, which named the layout, is kept.
void config_load_board_layout(Config *config, const char *new_board_layout_name,
                              const bool is_loading_game_history,
                              ErrorStack *error_stack) {
  if (new_board_layout_name &&
      !strings_equal(board_layout_get_name(config->board_layout),
                     new_board_layout_name)) {
    board_layout_load(config->board_layout, config->data_paths,
                      new_board_layout_name, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONFIG_LOAD_BOARD_LAYOUT_ERROR,
          string_duplicate("encountered an error loading the board layout"));
      return;
    }
    config_invalidate_everything(config, is_loading_game_history);
    config_clear_endgame_tt(config);
  }
}

// Puts the default board layout in place of the one loaded, unless it is that
// one, so that the next game to name the other reads its file again: a layout
// is otherwise loaded again only when its name changes.
void config_forget_board_layout(Config *config, ErrorStack *error_stack) {
  char *default_name = board_layout_get_default_name();
  config_load_board_layout(config, default_name, false, error_stack);
  free(default_name);
}

// Sets a new game variant. If the variant changes successfully, invalidates all
// derived results (sim, inference, endgame) and resets the game history, since
// game variant affects move generation and scoring rules.
void config_load_game_variant(Config *config, const char *new_game_variant_str,
                              ErrorStack *error_stack) {
  if (new_game_variant_str) {
    game_variant_t new_game_variant =
        get_game_variant_type_from_name(new_game_variant_str);
    if (new_game_variant == GAME_VARIANT_UNKNOWN) {
      error_stack_push(error_stack,
                       ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_GAME_VARIANT,
                       get_formatted_string("unrecognized game variant: %s",
                                            new_game_variant_str));
      return;
    }
    if (config->game_variant != new_game_variant) {
      config->game_variant = new_game_variant;
      config_invalidate_everything(config, false);
      config_clear_endgame_tt(config);
    }
  }
}

// Load GCG

void config_load_game_history(Config *config, const GameHistory *game_history,
                              ErrorStack *error_stack) {
  const char *lexicon = game_history_get_lexicon_name(game_history);
  const char *ld_name = game_history_get_ld_name(game_history);
  const char *board_layout_name =
      game_history_get_board_layout_name(game_history);
  const game_variant_t game_variant =
      game_history_get_game_variant(game_history);
  config_load_lexicon_dependent_data(config, lexicon, NULL, NULL, NULL, NULL,
                                     NULL, ld_name, false, false, false, true,
                                     error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_board_layout(config, board_layout_name, true, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config->game_variant = game_variant;

  // char *cfg_load_cmd = string_builder_dump(cfg_load_cmd_builder, NULL);
  // string_builder_destroy(cfg_load_cmd_builder);
  // config_load_command(config, cfg_load_cmd, error_stack);
  // free(cfg_load_cmd);
}

void config_parse_gcg_string_with_parser(Config *config, GCGParser *gcg_parser,
                                         const GameHistory *game_history,
                                         ErrorStack *error_stack) {
  parse_gcg_settings(gcg_parser, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_game_history(config, game_history, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  // A game made with the distribution the GCG just replaced points at that
  // distribution, and its bag and racks are sized for it.
  if (config->ld_changed && config->game) {
    game_destroy(config->game);
    config->game = NULL;
  }
  config_init_game(config);
  parse_gcg_events(gcg_parser, config->game, config->gcg_scores, error_stack);
}

void config_parse_gcg_string(Config *config, const char *gcg_string,
                             GameHistory *game_history,
                             ErrorStack *error_stack) {
  if (is_string_empty_or_whitespace(gcg_string)) {
    error_stack_push(error_stack, ERROR_STATUS_GCG_PARSE_GCG_EMPTY,
                     string_duplicate("GCG is empty"));
    return;
  }
  // Nothing analysed for the previous game applies to this one. Dropped before
  // parsing, since a lexicon the GCG names frees the one the previous endgame
  // results still point at, even when the parse then fails.
  config_invalidate_everything(config, true);
  game_history_reset(game_history);
  GCGParser *gcg_parser =
      gcg_parser_create(gcg_string, game_history,
                        players_data_get_data_name(config->players_data,
                                                   PLAYERS_DATA_TYPE_KWG, 0),
                        error_stack);
  if (error_stack_is_empty(error_stack)) {
    config_parse_gcg_string_with_parser(config, gcg_parser, game_history,
                                        error_stack);
    if (error_stack_is_empty(error_stack)) {
      config_reset_move_list_and_invalidate_sim_results(config);
    }
  }
  gcg_parser_destroy(gcg_parser);
}

void config_parse_gcg(Config *config, const char *gcg_filename,
                      GameHistory *game_history, ErrorStack *error_stack) {
  char *gcg_string = get_string_from_file(gcg_filename, error_stack);
  if (error_stack_is_empty(error_stack)) {
    config_parse_gcg_string(config, gcg_string, game_history, error_stack);
  }
  free(gcg_string);
}

// For downloaded GCGs (non-local), builds a filename from the basename and
// player names, sets it on the game history, and writes the GCG string to
// disk. Local files are skipped because they are already saved.
static void config_set_gcg_filename_and_save(Config *config,
                                             const GetGCGResult *gcg_result,
                                             const char *source_identifier,
                                             ErrorStack *error_stack) {
  if (gcg_result->source == GCG_SOURCE_NONE) {
    // In this case we are analyzing the currently loaded game and there is no
    // GCG source, so give the game history a filename if it does not have
    // one. Passing NULL preserves a user-specified filename (if any) and
    // generates an auto-filename otherwise, without marking an auto-generated
    // name as user-specified.
    game_history_set_gcg_filename(config->game_history, NULL);
    return;
  }
  if (gcg_result->source == GCG_SOURCE_LOCAL) {
    // When the source is a local file, the source identifier is the file path.
    game_history_set_gcg_filename(config->game_history, source_identifier);
    return;
  }
  // Build the filename as "<basename>-<nick1>-vs-<nick2>.gcg" using the same
  // nickname-based convention as the no-source case. The basename (e.g. a
  // tournament ID) is prepended so that the file is distinguishable from a
  // game saved locally without a source.
  StringBuilder *sb = string_builder_create();
  string_builder_add_formatted_string(sb, "%s-",
                                      gcg_result->basename_or_filepath);
  string_builder_add_gcg_filename(sb, config->game_history, 0);
  char *gcg_filename = string_builder_dump_and_destroy(sb, NULL);
  game_history_set_gcg_filename(config->game_history, gcg_filename);
  write_string_to_file(gcg_filename, "wb", gcg_result->gcg_string, error_stack);
  free(gcg_filename);
}

// The lexical settings a GCG may replace as it loads (see
// config_load_game_history), kept so that a failed load can put them back.
typedef struct LoadReplacedSettings {
  char *lexicon_names[2];
  char *leaves_names[2];
  char *ld_name;
  char *board_layout_name;
  game_variant_t game_variant;
  // Whether there was a game, which is then backed up.
  bool has_game;
} LoadReplacedSettings;

static void load_replaced_settings_capture(const Config *config,
                                           LoadReplacedSettings *settings) {
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    settings->lexicon_names[player_idx] =
        string_duplicate_allow_null(players_data_get_data_name(
            config->players_data, PLAYERS_DATA_TYPE_KWG, player_idx));
    settings->leaves_names[player_idx] =
        string_duplicate_allow_null(players_data_get_data_name(
            config->players_data, PLAYERS_DATA_TYPE_KLV, player_idx));
  }
  settings->ld_name =
      string_duplicate_allow_null(config->ld ? ld_get_name(config->ld) : NULL);
  settings->board_layout_name =
      string_duplicate_allow_null(board_layout_get_name(config->board_layout));
  settings->game_variant = config->game_variant;
}

static void load_replaced_settings_destroy(LoadReplacedSettings *settings) {
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    free(settings->lexicon_names[player_idx]);
    free(settings->leaves_names[player_idx]);
  }
  free(settings->ld_name);
  free(settings->board_layout_name);
}

// Restores the game and history a failed load backed up. The load may already
// have replaced, and freed, the lexical data they borrow, so that data is
// reloaded first and the restored game and its endgame start games are rebuilt
// against it. If it cannot be reloaded, the backup is dropped rather than kept
// pointing at freed data.
static void
config_restore_after_failed_load(Config *config,
                                 const LoadReplacedSettings *settings) {
  ErrorStack *restore_error_stack = error_stack_create();
  config_load_lexicon_dependent_data(
      config, NULL, settings->lexicon_names[0], settings->lexicon_names[1],
      NULL, settings->leaves_names[0], settings->leaves_names[1],
      settings->ld_name, false, false, false, false, restore_error_stack);
  if (error_stack_is_empty(restore_error_stack)) {
    config_load_board_layout(config, settings->board_layout_name, false,
                             restore_error_stack);
  }
  config->game_variant = settings->game_variant;
  config_restore_game_and_history(config);
  if (error_stack_is_empty(restore_error_stack)) {
    config_rebuild_lexical_games(config);
  } else {
    game_destroy(config->game);
    config->game = NULL;
    config_invalidate_everything(config, false);
  }
  error_stack_destroy(restore_error_stack);
}

// Forgets what a failed load read when there was no game before it. A history
// read in part can have plays that were not validated, which other commands
// take for granted.
static void
config_reset_after_failed_load(Config *config,
                               const LoadReplacedSettings *settings) {
  ErrorStack *reset_error_stack = error_stack_create();
  config_load_board_layout(config, settings->board_layout_name, false,
                           reset_error_stack);
  error_stack_destroy(reset_error_stack);
  config->game_variant = settings->game_variant;
  game_destroy(config->game);
  config->game = NULL;
  config_invalidate_everything(config, false);
}

// Backs up the game, if there is one, and the settings that loading another
// can replace. Needs config_end_load.
static LoadReplacedSettings config_begin_load(Config *config) {
  LoadReplacedSettings replaced_settings = {.has_game = config->game != NULL};
  load_replaced_settings_capture(config, &replaced_settings);
  if (replaced_settings.has_game) {
    config_backup_game_and_history(config);
  }
  return replaced_settings;
}

// Undoes the load if it failed.
static void config_end_load(Config *config,
                            LoadReplacedSettings *replaced_settings,
                            const ErrorStack *error_stack) {
  if (!error_stack_is_empty(error_stack)) {
    if (replaced_settings->has_game) {
      config_restore_after_failed_load(config, replaced_settings);
    } else {
      config_reset_after_failed_load(config, replaced_settings);
    }
  }
  load_replaced_settings_destroy(replaced_settings);
}

char *impl_load_gcg(Config *config, ErrorStack *error_stack) {
  const char *source_identifier =
      config_get_parg_value(config, ARG_TOKEN_LOAD, 0);
  GetGCGArgs download_args = {.source_identifier = source_identifier};
  get_gcg(&download_args, &config->gcg_result, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }

  LoadReplacedSettings replaced_settings = config_begin_load(config);
  config_parse_gcg_string(config, config->gcg_result.gcg_string,
                          config->game_history, error_stack);
  if (error_stack_is_empty(error_stack)) {
    config_set_gcg_filename_and_save(config, &config->gcg_result,
                                     source_identifier, error_stack);
    if (error_stack_is_empty(error_stack)) {
      game_history_goto(config->game_history, 0, error_stack);
      if (error_stack_is_empty(error_stack)) {
        config_game_play_events(config, error_stack);
      }
    }
  }

  config_end_load(config, &replaced_settings, error_stack);
  return empty_string();
}

void execute_load_gcg(Config *config, ErrorStack *error_stack) {
  char *result = impl_load_gcg(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    thread_control_print(config->thread_control, result);
    execute_show_game(config, error_stack);
  }
  free(result);
}

char *str_api_load_gcg(Config *config, ErrorStack *error_stack) {
  return impl_load_gcg(config, error_stack);
}

// The pargs takes ownership of the value
void add_value_to_parg(ParsedArg *current_parg, int *current_value_index,
                       const char *value) {
  free(current_parg->values[*current_value_index]);
  if (!value) {
    current_parg->values[*current_value_index] = empty_string();
  } else {
    current_parg->values[*current_value_index] = string_duplicate(value);
  }
  *current_value_index = *current_value_index + 1;
  current_parg->num_set_values = *current_value_index;
}

// Config load helpers

void config_load_parsed_args(Config *config,
                             const StringSplitter *cmd_split_string,
                             const char *cmd, ErrorStack *error_stack) {
  int number_of_input_strs =
      string_splitter_get_number_of_items(cmd_split_string);
  config->exec_parg_token = NUMBER_OF_ARG_TOKENS;

  for (int k = 0; k < NUMBER_OF_ARG_TOKENS; k++) {
    config->pargs[k]->num_set_values = 0;
  }

  ParsedArg *current_parg = NULL;
  int current_value_index = 0;

  for (int i = 0; i < number_of_input_strs; i++) {
    const char *input_str = string_splitter_get_item(cmd_split_string, i);
    bool is_cmd = i == 0;
    // 'help -numplays' asks about the option rather than setting it.
    const bool is_help_subject =
        i == 1 && config->exec_parg_token == ARG_TOKEN_HELP;
    bool is_arg = !is_help_subject && string_length(input_str) > 1 &&
                  input_str[0] == '-' && !isdigit(input_str[1]);

    if (is_arg || is_cmd) {
      if (current_parg) {
        if (current_value_index < current_parg->num_req_values) {
          error_stack_push(
              error_stack,
              ERROR_STATUS_CONFIG_LOAD_INSUFFICIENT_NUMBER_OF_VALUES,
              get_formatted_string("insufficient number of values for argument "
                                   "'%s', expected %d but got %d",
                                   current_parg->name,
                                   current_parg->num_req_values,
                                   current_value_index));
          return;
        }
        current_parg = NULL;
      }

      // Commands do not have a leading dash, only
      // remove them from arguments
      const char *arg_name = input_str + 1;
      if (is_cmd) {
        arg_name = input_str;
      }

      arg_token_t current_arg_token =
          get_token_from_string(config, arg_name, is_cmd, error_stack);

      if (!error_stack_is_empty(error_stack)) {
        return;
      }

      current_parg = config->pargs[current_arg_token];

      if (current_parg->num_set_values > 0) {
        error_stack_push(
            error_stack, ERROR_STATUS_CONFIG_LOAD_DUPLICATE_ARG,
            get_formatted_string("command '%s' was provided more than once",
                                 arg_name));
        return;
      }

      if (current_parg->is_command) {
        if (i > 0) {
          error_stack_push(
              error_stack, ERROR_STATUS_CONFIG_LOAD_MISPLACED_COMMAND,
              get_formatted_string("encountered unexpected command '%s'",
                                   arg_name));
          return;
        }
        config->exec_parg_token = current_arg_token;
      }
      current_value_index = 0;
      if (current_arg_token == ARG_TOKEN_NOTE ||
          current_arg_token == ARG_TOKEN_CNOTE ||
          current_arg_token == ARG_TOKEN_P1_NAME ||
          current_arg_token == ARG_TOKEN_P2_NAME ||
          current_arg_token == ARG_TOKEN_MOVES ||
          current_arg_token == ARG_TOKEN_SNOPRUNE) {
        // Add the rest of the remaining string to the next parg value,
        // which basically treats the rest of the string after the command
        // as a single argument.
        const char *cmd_content = strchr(cmd, ' ');
        if (cmd_content) {
          cmd_content = cmd_content + 1;
        }
        add_value_to_parg(current_parg, &current_value_index, cmd_content);
        return;
      }
    } else {
      if (!current_parg || current_value_index >= current_parg->num_values) {
        error_stack_push(
            error_stack, ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG,
            get_formatted_string("unrecognized command or argument '%s'",
                                 input_str));
        return;
      }
      add_value_to_parg(current_parg, &current_value_index, input_str);
    }
  }
  if (current_parg && current_value_index < current_parg->num_req_values) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_INSUFFICIENT_NUMBER_OF_VALUES,
        get_formatted_string(
            "insufficient number of values provided for the '%s' command",
            current_parg->name));
    return;
  }
}

void config_load_sort_type(Config *config, const char *sort_type_str,
                           int player_index, ErrorStack *error_stack) {
  if (has_iprefix(sort_type_str, MOVE_SORT_EQUITY_STRING)) {
    players_data_set_move_sort_type(config->players_data, player_index,
                                    MOVE_SORT_EQUITY);
  } else if (has_iprefix(sort_type_str, MOVE_SORT_SCORE_STRING)) {
    players_data_set_move_sort_type(config->players_data, player_index,
                                    MOVE_SORT_SCORE);
  } else {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_MALFORMED_MOVE_SORT_TYPE,
        get_formatted_string("unrecognized move sort type: %s", sort_type_str));
  }
}

void string_builder_add_move_sort_type(StringBuilder *sb,
                                       const move_sort_t sort_type) {
  switch (sort_type) {
  case MOVE_SORT_EQUITY:
    string_builder_add_string(sb, MOVE_SORT_EQUITY_STRING);
    break;
  case MOVE_SORT_SCORE:
    string_builder_add_string(sb, MOVE_SORT_SCORE_STRING);
    break;
  }
}

void config_load_record_type(Config *config, const char *record_type_str,
                             int player_index, ErrorStack *error_stack) {
  if (has_iprefix(record_type_str, MOVE_RECORD_BEST_STRING)) {
    players_data_set_move_record_type(config->players_data, player_index,
                                      MOVE_RECORD_BEST);
  } else if (has_iprefix(record_type_str,
                         MOVE_RECORD_WITHIN_X_EQUITY_OF_BEST_STRING)) {
    players_data_set_move_record_type(config->players_data, player_index,
                                      MOVE_RECORD_WITHIN_X_EQUITY_OF_BEST);
  } else if (has_iprefix(record_type_str, MOVE_RECORD_ALL_STRING)) {
    players_data_set_move_record_type(config->players_data, player_index,
                                      MOVE_RECORD_ALL);
  } else {
    error_stack_push(error_stack,
                     ERROR_STATUS_CONFIG_LOAD_MALFORMED_MOVE_RECORD_TYPE,
                     get_formatted_string("unrecognized move record type: %s",
                                          record_type_str));
  }
}

void string_builder_add_move_record_type(StringBuilder *sb,
                                         const move_record_t record_type) {
  switch (record_type) {
  case MOVE_RECORD_BEST:
    string_builder_add_string(sb, MOVE_RECORD_BEST_STRING);
    break;
  case MOVE_RECORD_WITHIN_X_EQUITY_OF_BEST:
    string_builder_add_string(sb, MOVE_RECORD_WITHIN_X_EQUITY_OF_BEST_STRING);
    break;
  case MOVE_RECORD_ALL:
    string_builder_add_string(sb, MOVE_RECORD_ALL_STRING);
    break;
  case MOVE_RECORD_ALL_SMALL:
  case MOVE_RECORD_TILES_PLAYED:
  case MOVE_RECORD_BEST_SMALL:
  case MOVE_RECORD_BEST_SMALL_FACE:
    log_fatal("cannot serialize internal move record type: %d", record_type);
  }
}

// Per-player defaults, shared by config_create and the contribute path. The
// contribute path resets every per-player setting a task request can leave
// null back to these before applying the request, so they have to be exactly
// the values a fresh Config starts with; one copy is what keeps the two from
// drifting apart.
enum {
  CONFIG_DEFAULT_NUM_PLAYS = 300,
  CONFIG_DEFAULT_SHPLIES = 2,
  // The error bars allow for results a play has not shown yet, so one rollout
  // is enough to start from (docs/similar-play-pruning-plan.md).
  CONFIG_DEFAULT_MIN_PLAY_ITERATIONS = 1,
  CONFIG_DEFAULT_STOP_COND_PCT = 99,
  CONFIG_DEFAULT_TIME_LIMIT_SECONDS = 60,
  CONFIG_DEFAULT_EQ_MARGIN = 5,
  CONFIG_DEFAULT_INFERENCE_MARGIN = 5,
  CONFIG_DEFAULT_INFERENCE_TEMPERATURE = 0,
};
#define CONFIG_DEFAULT_MAX_ITERATIONS 1000000000000ULL
#define CONFIG_DEFAULT_UTILITY_W_WINPCT 1.0
#define CONFIG_DEFAULT_UTILITY_W_SPREAD 0.5
#define CONFIG_DEFAULT_UTILITY_SPREAD_SCALE 100.0
#define CONFIG_DEFAULT_USER_CUTOFF 0.005
#define CONFIG_DEFAULT_INFERENCE_CUBE_TRUST 0.0

// Contribute
//
// contribute.c owns only the birdtest HTTP/JSON protocol (claiming,
// heartbeating, submitting); it knows nothing of Config. Between a claim and
// its matching submit, impl_contribute is what a task actually becomes:
// reading the claimed job's JSON fields, driving MAGPIE with the same direct
// methods every other command uses (config_autoplay, game_load_cgp, ...) --
// never a command string -- and reading the result back out of Config's own
// result structs, the same way impl_load_gcg does for a downloaded GCG.

// Every field of a task request is untrusted: it becomes file paths and
// allocation sizes. Lexicon and variant reach data_filepaths, so they must not
// be able to escape the data directory.
static bool contribute_is_safe_data_name(const char *name) {
  if (!name || *name == '\0') {
    return false;
  }
  for (const char *c = name; *c; c++) {
    const bool allowed = (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') ||
                         (*c >= '0' && *c <= '9') || *c == '_' || *c == '-';
    if (!allowed) {
      return false;
    }
  }
  return true;
}

// A lexicon belongs to a *player*, not to a job: MAGPIE takes -l1 and -l2
// independently, and a job may deliberately pit two lexicons against each
// other. So only leave_generation -- whose one player plays both seats, and
// whose fetched KLV is named after and loaded with that player's lexicon --
// sends a top-level "lexicon" as well. For every other job type this is NULL
// here and each player's own field supplies it.
//
// The variant is genuinely job-wide (two players cannot play different rules)
// and stays required.
//
// The letter distribution and board layout are job-wide as well, and both are
// pinned by digest in expected_data. They are read here so every executor
// applies them, and both are required, like every other setting that changes
// what a task computes (see contribute_required_player_keys).
//
// They used to be optional, with absent meaning this build's defaults: the
// distribution inferred from the lexicon's name and the layout named for the
// compile-time BOARD_DIM. That was the last setting on this path a request
// could leave to the build that ran it. birdtest states both on every request
// of every job type -- the job pins the two files by digest and the worker has
// just verified them -- so a request without one comes from a server this
// build does not understand, and is refused rather than filled in, so both
// are non-NULL whenever this returns true.
bool config_contribute_validate_common(const JsonValue *request,
                                       const char **lexicon,
                                       const char **variant,
                                       const char **letter_distribution,
                                       const char **board_layout,
                                       ErrorStack *error_stack) {
  *lexicon = json_get_string_or_null(request, CONTRIBUTE_KEY_LEXICON);
  *variant = json_get_string(request, CONTRIBUTE_KEY_VARIANT, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return false;
  }
  *letter_distribution =
      json_get_string(request, CONTRIBUTE_KEY_LETTER_DISTRIBUTION, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return false;
  }
  *board_layout =
      json_get_string(request, CONTRIBUTE_KEY_BOARD_LAYOUT, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return false;
  }
  // Every other name a request carries becomes a path too: each player's
  // lexicon, leaves and win percentage model.
  static const char *const player_keys[] = {
      CONTRIBUTE_KEY_PLAYER, CONTRIBUTE_KEY_PLAYER1, CONTRIBUTE_KEY_PLAYER2};
  static const char *const name_keys[] = {CONTRIBUTE_KEY_PLAYER_LEXICON,
                                          CONTRIBUTE_KEY_LEAVES,
                                          CONTRIBUTE_KEY_WIN_PCT_MODEL};
  for (size_t p = 0; p < sizeof(player_keys) / sizeof(player_keys[0]); p++) {
    const JsonValue *player = json_object_get(request, player_keys[p]);
    for (size_t k = 0; player && k < sizeof(name_keys) / sizeof(name_keys[0]);
         k++) {
      const char *name = json_get_string_or_null(player, name_keys[k]);
      if (name && !data_filepaths_is_safe_name(name)) {
        error_stack_push(
            error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
            get_formatted_string("server sent an unusable %s.%s: '%s'",
                                 player_keys[p], name_keys[k], name));
        return false;
      }
    }
  }
  if ((*lexicon && !contribute_is_safe_data_name(*lexicon)) ||
      !contribute_is_safe_data_name(*variant) ||
      !contribute_is_safe_data_name(*letter_distribution) ||
      !contribute_is_safe_data_name(*board_layout)) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
        get_formatted_string(
            "server sent an unusable data name: lexicon '%s', variant '%s', "
            "letter distribution '%s', board layout '%s'",
            *lexicon ? *lexicon : "(absent)", *variant, *letter_distribution,
            *board_layout));
    return false;
  }
  return true;
}

// The lexicon to fall back on where one is needed but not stated per player.
// With a top-level lexicon absent, player 1's stands in: for a games task both
// players state their own and this is never consulted, and for an opening-rack
// task there is only one player anyway.
static const char *contribute_shared_lexicon(const char *lexicon,
                                             const char *p1_lexicon) {
  return lexicon ? lexicon : p1_lexicon;
}

// True if the settings the server sent ask for a wordmap. Wordmaps are not
// assumed: a job that does not ask for one runs without it, so a worker
// neither builds nor loads one. `settings` is the "player1"/"player2"/
// "player" object carrying the use_wordmap flag; a NULL object or an absent
// flag both mean "no wordmap". Asking is not requiring: the wordmap is used
// if this machine has room for it (config_contribute_prepare_tables), as is
// each of the tables below.
static bool contribute_wants_wordmap(const JsonValue *settings) {
  return json_get_bool_or(settings, CONTRIBUTE_KEY_USE_WORDMAP, false);
}

// The SHA-256 of the derived file `name` of type `type`, or NULL if it is not
// on disk. Never an error: absent is the ordinary first-run case.
static char *contribute_derived_digest(const Config *config,
                                       ContributeState *state, const char *name,
                                       data_filepath_t type) {
  ErrorStack *errors = error_stack_create();
  char *path = data_filepaths_get_readable_filename(config->data_paths, name,
                                                    type, errors);
  char *digest = NULL;
  if (error_stack_is_empty(errors)) {
    digest = contribute_hash_file(state, path, errors);
  }
  error_stack_reset(errors);
  error_stack_destroy(errors);
  free(path);
  return digest;
}

// Runs one `convert` conversion with this task's settings.
static void contribute_convert(Config *config, const char *conversion_type,
                               const char *name, const char *ld_name,
                               const char *klv_name, const char *wmp_name,
                               ErrorStack *error_stack) {
  const ConversionArgs args = {
      .conversion_type_string = conversion_type,
      .data_paths = config_get_data_paths(config),
      .input_and_output_name = name,
      .ld_name = ld_name,
      .klv_name = klv_name,
      .wmp_name = wmp_name,
      .num_threads = config_get_num_threads(config),
  };
  convert(&args, config->conversion_results, error_stack);
}

// Whether the derived file `name` of `type` on disk has the SHA-256 `sha256`.
static bool config_contribute_derived_matches(const Config *config,
                                              ContributeState *state,
                                              const char *name,
                                              data_filepath_t type,
                                              const char *sha256) {
  char *actual = contribute_derived_digest(config, state, name, type);
  const bool matches = actual && strings_equal(actual, sha256);
  free(actual);
  return matches;
}

// Takes the build lock (contribute_lock_build) for the derived file `name` of
// `type`, at the path its build writes. -1 holds nothing, as there.
static int config_contribute_lock_build(Config *config, const char *name,
                                        data_filepath_t type, const char *what,
                                        ErrorStack *error_stack) {
  ErrorStack *errors = error_stack_create();
  char *path = data_filepaths_get_writable_filename(config->data_paths, name,
                                                    type, errors);
  const bool have_path = error_stack_is_empty(errors);
  error_stack_destroy(errors);
  int lock_fd = -1;
  if (have_path) {
    lock_fd =
        contribute_lock_build(path, what, config->thread_control, error_stack);
  }
  free(path);
  return lock_fd;
}

// The derived tables a task's players use: the most two players can name, a
// wordmap each.
enum {
  CONTRIBUTE_MAX_TASK_TABLES = 2,
};

typedef struct ContributeTaskTables {
  ContributeTable tables[CONTRIBUTE_MAX_TASK_TABLES];
  int count;
} ContributeTaskTables;

static data_filepath_t
contribute_table_filepath_type(contribute_table_role_t role) {
  (void)role;
  return DATA_FILEPATH_TYPE_WORDMAP;
}

// "the wordmap for CSW24": how the build lines have always named each. The
// caller frees.
static char *contribute_table_label(contribute_table_role_t role,
                                    const char *name) {
  return get_formatted_string("the %s for %s",
                              contribute_table_role_description(role), name);
}

// "1.89 GB", "710 MB", "4.6 kB": a size as a skip line says it. The caller
// frees.
static char *contribute_size_text(int64_t bytes) {
  if (bytes < 0) {
    bytes = 0;
  }
  if (bytes >= CONTRIBUTE_BYTES_PER_GB) {
    return get_formatted_string("%.2f GB", (double)bytes /
                                               (double)CONTRIBUTE_BYTES_PER_GB);
  }
  if (bytes >= 1000000) {
    return get_formatted_string("%.0f MB", (double)bytes / 1e6);
  }
  return get_formatted_string("%.1f kB", (double)bytes / 1e3);
}

// Says a table is being skipped, once a run for each table and reason: a
// contributor short of space would otherwise read the same line every task.
static void config_contribute_say_skipped(Config *config,
                                          ContributeState *state,
                                          contribute_table_role_t role,
                                          const char *name,
                                          const char *reason) {
  char *key = get_formatted_string(
      "skip|%s|%s|%s", contribute_table_role_name(role), name, reason);
  if (contribute_first_mention(state, key)) {
    char *label = contribute_table_label(role, name);
    thread_control_print_formatted(
        config->thread_control, "skipping %s: %s; the task runs without it\n",
        label, reason);
    free(label);
  }
  free(key);
}

// The reason a table did not fit on disk: what it needed against what there
// was.
static char *contribute_space_reason(const ContributeState *state,
                                     int64_t needed, int64_t available) {
  char *needed_text = contribute_size_text(needed);
  char *available_text = contribute_size_text(available);
  char *reserve_text =
      contribute_size_text(contribute_get_disk_reserve_bytes(state));
  char *reason =
      get_formatted_string("%s needed, %s free beyond the %s diskreserve",
                           needed_text, available_text, reserve_text);
  free(needed_text);
  free(available_text);
  free(reserve_text);
  return reason;
}

// The reason a table did not fit in memory, to build it or to hold it.
static char *contribute_memory_reason(const ContributeState *state,
                                      const char *to, int64_t needed,
                                      int64_t available) {
  char *needed_text = contribute_size_text(needed);
  char *available_text = contribute_size_text(available);
  char *reserve_text =
      contribute_size_text(contribute_get_memory_reserve_bytes(state));
  char *reason = get_formatted_string(
      "%s of memory needed to %s, %s available beyond the %s memreserve",
      needed_text, to, available_text, reserve_text);
  free(needed_text);
  free(available_text);
  free(reserve_text);
  return reason;
}

// Whether a build's error is the disk refusing the file -- full, or a
// directory this worker cannot write -- rather than anything about the
// table. The table is then skipped, not the task failed.
static bool contribute_build_hit_storage(ErrorStack *error_stack) {
  const error_code_t top = error_stack_top(error_stack);
  return top == ERROR_STATUS_CONVERT_OUTPUT_FILE_NOT_WRITABLE ||
         top == ERROR_STATUS_FILEPATH_FILE_NOT_WRITABLE ||
         top == ERROR_STATUS_RW_WRITE_ERROR ||
         top == ERROR_STATUS_RW_FAILED_TO_OPEN_STREAM;
}

// Clears a build's storage error, saying the table is skipped for it.
static void config_contribute_skip_for_storage(Config *config,
                                               ContributeState *state,
                                               contribute_table_role_t role,
                                               const char *name,
                                               ErrorStack *error_stack) {
  char *why = error_stack_get_string_and_reset(error_stack);
  // The last line is the innermost cause -- the system's reason -- which is
  // the useful one, without its "(error N) ".
  char *end = why + strlen(why);
  while (end > why && end[-1] == '\n') {
    *--end = '\0';
  }
  const char *innermost = strrchr(why, '\n');
  innermost = innermost ? innermost + 1 : why;
  const char *code_end = strstr(innermost, ") ");
  if (innermost[0] == '(' && code_end) {
    innermost = code_end + 2;
  }
  char *reason =
      get_formatted_string("it could not be written (%s)", innermost);
  config_contribute_say_skipped(config, state, role, name, reason);
  free(reason);
  free(why);
}

// Makes room on the data directory's filesystem for the table (role, name)
// about to be built, deleting tables built here for other jobs if it has to
// (contribute_tables_make_room). Returns whether it fits; if not, says so.
static bool config_contribute_room_for(Config *config, ContributeState *state,
                                       const ContributeTaskTables *task_tables,
                                       contribute_table_role_t role,
                                       const char *name, int64_t bytes) {
  ErrorStack *errors = error_stack_create();
  char *path = data_filepaths_get_writable_filename(
      config->data_paths, name, contribute_table_filepath_type(role), errors);
  const bool have_path = error_stack_is_empty(errors);
  error_stack_destroy(errors);
  if (!have_path) {
    // The build says why, and is skipped for it.
    free(path);
    return true;
  }
  char *directory = get_dirpath_from_filepath(path);
  free(path);
  const int64_t reserve = contribute_get_disk_reserve_bytes(state);
  char *manifest_path = contribute_tables_manifest_path(config->data_paths);
  StringList *evicted = string_list_create();
  int64_t available = 0;
  const bool fits = contribute_tables_make_room(
      manifest_path, directory, bytes, reserve, task_tables->tables,
      task_tables->count, contribute_tables_real_free_bytes, NULL, &available,
      evicted);
  for (int evicted_idx = 0; evicted_idx < string_list_get_count(evicted);
       evicted_idx++) {
    thread_control_print_formatted(
        config->thread_control,
        "deleted the %s, built here for another job, to make room\n",
        string_list_get_string(evicted, evicted_idx));
  }
  if (!fits) {
    char *reason = contribute_space_reason(state, bytes, available);
    config_contribute_say_skipped(config, state, role, name, reason);
    free(reason);
  }
  string_list_destroy(evicted);
  free(manifest_path);
  free(directory);
  return fits;
}

// Records a table just built and checked in the manifest, so a later task
// may delete it for space.
static void config_contribute_record_built(const Config *config,
                                           contribute_table_role_t role,
                                           const char *name) {
  ErrorStack *errors = error_stack_create();
  char *path = data_filepaths_get_writable_filename(
      config->data_paths, name, contribute_table_filepath_type(role), errors);
  if (error_stack_is_empty(errors)) {
    char *manifest_path = contribute_tables_manifest_path(config->data_paths);
    contribute_tables_record_built(
        manifest_path, contribute_table_role_name(role), name, path);
    free(manifest_path);
  }
  error_stack_destroy(errors);
  free(path);
}

// Builds the wordmap for `lexicon` and checks it against the hash the claim
// pins. Returns false, with nothing on error_stack, when the disk would not
// take it.
static bool
config_contribute_build_pinned_wordmap(Config *config, ContributeState *state,
                                       const char *lexicon, const char *ld_name,
                                       const ContributeDerived *pinned,
                                       ErrorStack *error_stack) {
  // Build from the .kwg this task's expected_data has already verified, and
  // check the result.
  //
  // `dawg2wordmap` rather than the `dawg2text` + `text2wordmap` pair this used
  // to run: the two produce identical bytes, this is the one the server builds
  // its reference copy with, and it writes no intermediate .txt.
  thread_control_print_formatted(config->thread_control,
                                 "building the wordmap for %s\n", lexicon);
  contribute_convert(config, "dawg2wordmap", lexicon, ld_name,
                     /*klv_name=*/NULL, /*wmp_name=*/NULL, error_stack);
  if (contribute_build_hit_storage(error_stack)) {
    config_contribute_skip_for_storage(config, state, CONTRIBUTE_TABLE_WMP,
                                       lexicon, error_stack);
    return false;
  }
  if (!error_stack_is_empty(error_stack)) {
    return false;
  }
  char *built = contribute_derived_digest(config, state, lexicon,
                                          DATA_FILEPATH_TYPE_WORDMAP);
  if (built && strings_equal(built, pinned->sha256)) {
    thread_control_print_formatted(config->thread_control,
                                   "built the wordmap for %s\n", lexicon);
    free(built);
    config_contribute_record_built(config, CONTRIBUTE_TABLE_WMP, lexicon);
    return true;
  }

  contribute_record_derived_mismatch(state, "wmp", lexicon, pinned->sha256,
                                     built);
  free(built);
  error_stack_push(
      error_stack, ERROR_STATUS_CONTRIBUTE_DERIVED_MISMATCH,
      get_formatted_string(
          "the wordmap built here for %s is not the one this job pins "
          "(builder %s, target %s)",
          lexicon, pinned->builder ? pinned->builder : "unstated",
          pinned->build_target ? pinned->build_target : "unstated"));
  return false;
}

// Makes a wordmap for `lexicon` available, building it if what is on disk is
// absent or does not match. Returns whether it is there to use: false with
// nothing on error_stack is a wordmap skipped for lack of space, which the
// task runs without.
//
// Wordmaps are never transmitted -- roughly ten times the size of everything
// else MAGPIE ships -- so the client derives them from the .kwg it already
// has, which costs about a second per lexicon, once. Only a lexicon some
// player's settings actually asked to use a wordmap for reaches this.
//
// The claim pins the wordmap's SHA-256, and that is the check: build if the
// file on disk does not have that hash, and if the rebuilt file still does
// not, record the mismatch and give up rather than playing with bytes the
// server did not mean. A wordmap the claim pins no hash for is refused:
// birdtest pins one for every player that asks for a wordmap, so a claim
// without it is a server bug, and a wordmap nothing checked could describe a
// lexicon that is no longer on this disk -- download_data.sh replaces a .kwg
// in place and leaves the old .wmp beside it.
//
// `ld_name` is the letter distribution the job pins. It is passed rather than
// inferred from the lexicon's name because a wordmap is built against a letter
// distribution, and inferring one is how a worker builds a different file from
// the server's for the same lexicon.
//
// A build holds the file's build lock, and the check is made again once it is
// held: another worker sharing this data directory may have built the file
// while this one waited. Room is made for it under the lock too.
static bool
config_contribute_ensure_wordmap(Config *config, ContributeState *state,
                                 const ContributeTaskTables *task_tables,
                                 const char *lexicon, const char *ld_name,
                                 ErrorStack *error_stack) {
  ContributeDerived pinned;
  if (!contribute_find_derived(state, "wmp", lexicon, &pinned)) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_DERIVED_MISMATCH,
        get_formatted_string(
            "this job asks for the wordmap for %s but pins no hash for it; a "
            "wordmap that cannot be checked could describe a different lexicon",
            lexicon));
    return false;
  }
  if (config_contribute_derived_matches(
          config, state, lexicon, DATA_FILEPATH_TYPE_WORDMAP, pinned.sha256)) {
    return true;
  }
  char *what = get_formatted_string("the wordmap for %s", lexicon);
  const int lock_fd = config_contribute_lock_build(
      config, lexicon, DATA_FILEPATH_TYPE_WORDMAP, what, error_stack);
  free(what);
  if (!error_stack_is_empty(error_stack)) {
    return false;
  }
  bool available = config_contribute_derived_matches(
      config, state, lexicon, DATA_FILEPATH_TYPE_WORDMAP, pinned.sha256);
  if (!available &&
      config_contribute_room_for(config, state, task_tables,
                                 CONTRIBUTE_TABLE_WMP, lexicon, pinned.bytes)) {
    available = config_contribute_build_pinned_wordmap(
        config, state, lexicon, ld_name, &pinned, error_stack);
  }
  contribute_unlock_build(lock_fd);
  return available;
}

// What one player of a task asks of the derived tables, and, once
// config_contribute_prepare_tables has run, what it gets: the flags it loads
// with, each off for a table skipped for lack of space.
typedef struct ContributeTablePlayer {
  const char *lexicon;
  bool use_wordmap;
} ContributeTablePlayer;

// The player's use_wordmap, from its settings object. Its use_rit and
// rit_name, which older servers send, are not read: the rack info table was
// retired.
static ContributeTablePlayer contribute_table_player(const JsonValue *settings,
                                                     const char *lexicon) {
  ContributeTablePlayer player = {
      .lexicon = lexicon,
      .use_wordmap = contribute_wants_wordmap(settings),
  };
  return player;
}

// Adds the table (role, name) to the task's list unless it is there, and
// returns its index; `requested` marks it as one a player loads.
static int contribute_task_tables_add(ContributeTaskTables *task_tables,
                                      contribute_table_role_t role,
                                      const char *name, const char *lexicon,
                                      bool requested) {
  for (int table_idx = 0; table_idx < task_tables->count; table_idx++) {
    ContributeTable *table = &task_tables->tables[table_idx];
    if (table->role == role && strings_equal(table->name, name)) {
      table->requested = table->requested || requested;
      return table_idx;
    }
  }
  const int index = task_tables->count++;
  ContributeTable *table = &task_tables->tables[index];
  memset(table, 0, sizeof(*table));
  table->role = role;
  table->name = name;
  table->lexicon = lexicon;
  table->bytes = -1;
  table->requested = requested;
  return index;
}

// The index of the table (role, name) in the task's list, or -1.
static int contribute_task_table_find(const ContributeTaskTables *task_tables,
                                      contribute_table_role_t role,
                                      const char *name) {
  for (int table_idx = 0; table_idx < task_tables->count; table_idx++) {
    const ContributeTable *table = &task_tables->tables[table_idx];
    if (table->role == role && strings_equal(table->name, name)) {
      return table_idx;
    }
  }
  return -1;
}

static bool
contribute_task_table_chosen(const ContributeTaskTables *task_tables,
                             contribute_table_role_t role, const char *name) {
  const int found = contribute_task_table_find(task_tables, role, name);
  return found >= 0 && task_tables->tables[found].chosen;
}

// Builds, or finds, the one table of the task's list at `table_idx`.
static bool config_contribute_ensure_table(Config *config,
                                           ContributeState *state,
                                           const ContributeTaskTables *tables,
                                           int table_idx, const char *ld_name,
                                           ErrorStack *error_stack) {
  const ContributeTable *table = &tables->tables[table_idx];
  switch (table->role) {
  case CONTRIBUTE_TABLE_WMP:
    return config_contribute_ensure_wordmap(config, state, tables, table->name,
                                            ld_name, error_stack);
  case NUMBER_OF_CONTRIBUTE_TABLE_ROLES:
    break;
  }
  return false;
}

static players_data_t
contribute_table_players_data_type(contribute_table_role_t role) {
  (void)role;
  return PLAYERS_DATA_TYPE_WMP;
}

// Whether this process has the table loaded (or mapped) already, for either
// player: holding it again costs nothing.
static bool config_contribute_table_loaded(const Config *config,
                                           const ContributeTable *table) {
  const players_data_t type = contribute_table_players_data_type(table->role);
  for (int player_index = 0; player_index < 2; player_index++) {
    if (players_data_get_data(config->players_data, type, player_index) &&
        strings_equal(players_data_get_data_name(config->players_data, type,
                                                 player_index),
                      table->name)) {
      return true;
    }
  }
  return false;
}

// Says why contribute_choose_tables left out a table a player asked for.
static void config_contribute_say_not_chosen(Config *config,
                                             ContributeState *state,
                                             const ContributeTable *table) {
  char *reason = NULL;
  if (table->skip == CONTRIBUTE_TABLE_NO_DISK) {
    reason = contribute_space_reason(state, table->needed_bytes,
                                     table->available_bytes);
  } else if (table->skip == CONTRIBUTE_TABLE_NO_MEMORY_TO_BUILD) {
    reason = contribute_memory_reason(state, "build it", table->needed_bytes,
                                      table->available_bytes);
  } else if (table->skip == CONTRIBUTE_TABLE_NO_MEMORY_TO_HOLD) {
    reason =
        contribute_memory_reason(state, "hold it while playing",
                                 table->needed_bytes, table->available_bytes);
  } else {
    reason = get_formatted_string(
        "it does nothing without the wordmap for %s, which was skipped",
        table->lexicon);
  }
  config_contribute_say_skipped(config, state, table->role, table->name,
                                reason);
  free(reason);
}

// Decides, builds and finds the derived tables the task's players use, as
// this machine's disk allows, and turns off each player's flag for a table
// skipped. A table is never required: one that does not fit beyond the
// diskreserve, or that the disk refuses part-way through its build, is
// skipped, the task runs without it, and its result says so
// (contribute_record_derived_skipped). What a skip never covers is a table
// built and found not to match its pinned hash, or one the claim pins no hash
// for: those still push ERROR_STATUS_CONTRIBUTE_DERIVED_MISMATCH and decline
// the task. Runs before the lexicon loads, which reads the flags.
static void config_contribute_prepare_tables(
    Config *config, ContributeState *state, ContributeTablePlayer *players,
    int num_players, const char *ld_name, ErrorStack *error_stack) {
  ContributeTaskTables task_tables;
  task_tables.count = 0;
  for (int player_idx = 0; player_idx < num_players; player_idx++) {
    const ContributeTablePlayer *player = &players[player_idx];
    if (player->use_wordmap) {
      contribute_task_tables_add(&task_tables, CONTRIBUTE_TABLE_WMP,
                                 player->lexicon, player->lexicon, true);
    }
  }
  if (task_tables.count == 0) {
    return;
  }

  for (int table_idx = 0; table_idx < task_tables.count; table_idx++) {
    ContributeTable *table = &task_tables.tables[table_idx];
    ContributeDerived pinned;
    if (!contribute_find_derived(state, contribute_table_role_name(table->role),
                                 table->name, &pinned)) {
      table->unpinned = true;
      continue;
    }
    table->bytes = pinned.bytes;
    table->present = config_contribute_derived_matches(
        config, state, table->name, contribute_table_filepath_type(table->role),
        pinned.sha256);
    table->loaded = config_contribute_table_loaded(config, table);
  }

  // The space is the filesystem's that builds are written to; one that will
  // not say is taken to have room, and each build finds out. Memory that
  // cannot be found is taken as unconstrained.
  ContributeTableBudget budget = {
      .free_disk_bytes = INT64_MAX,
      .disk_reserve_bytes = contribute_get_disk_reserve_bytes(state),
      .free_memory_bytes = INT64_MAX,
      .build_memory_bytes = INT64_MAX,
      .memory_reserve_bytes = contribute_get_memory_reserve_bytes(state),
  };
  if (!get_available_memory_bytes(&budget.free_memory_bytes)) {
    budget.free_memory_bytes = INT64_MAX;
  }
  budget.build_memory_bytes = budget.free_memory_bytes;
  int64_t free_bytes = INT64_MAX;
  ErrorStack *errors = error_stack_create();
  char *first_path = data_filepaths_get_writable_filename(
      config->data_paths, task_tables.tables[0].name,
      contribute_table_filepath_type(task_tables.tables[0].role), errors);
  if (first_path) {
    char *directory = get_dirpath_from_filepath(first_path);
    if (!cfile_free_bytes(directory, &free_bytes)) {
      free_bytes = INT64_MAX;
    }
    free(directory);
  }
  free(first_path);
  error_stack_destroy(errors);
  budget.free_disk_bytes = free_bytes;

  char *manifest_path = contribute_tables_manifest_path(config->data_paths);
  ContributeTableManifest *manifest =
      contribute_table_manifest_read(manifest_path);
  int order[CONTRIBUTE_MAX_TASK_TABLES];
  const int num_chosen = contribute_choose_tables(
      task_tables.tables, task_tables.count, &budget, manifest, order);
  contribute_table_manifest_destroy(manifest);
  for (int table_idx = 0; table_idx < task_tables.count; table_idx++) {
    const ContributeTable *table = &task_tables.tables[table_idx];
    if (table->requested && !table->chosen) {
      config_contribute_say_not_chosen(config, state, table);
    }
  }

  for (int rank = 0; rank < num_chosen; rank++) {
    const int table_idx = order[rank];
    ContributeTable *table = &task_tables.tables[table_idx];
    table->chosen = config_contribute_ensure_table(
        config, state, &task_tables, table_idx, ld_name, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      free(manifest_path);
      return;
    }
  }

  for (int table_idx = 0; table_idx < task_tables.count; table_idx++) {
    const ContributeTable *table = &task_tables.tables[table_idx];
    if (table->requested && !table->chosen) {
      contribute_record_derived_skipped(state, table->role);
    }
  }
  contribute_tables_touch_used(manifest_path, task_tables.tables,
                               task_tables.count);
  free(manifest_path);

  for (int player_idx = 0; player_idx < num_players; player_idx++) {
    ContributeTablePlayer *player = &players[player_idx];
    player->use_wordmap =
        player->use_wordmap &&
        contribute_task_table_chosen(&task_tables, CONTRIBUTE_TABLE_WMP,
                                     player->lexicon);
  }
}

// The lexical data a contribute load can find already in memory, and the
// file each is read from.
static const players_data_t contribute_cached_types[] = {
    PLAYERS_DATA_TYPE_KWG, PLAYERS_DATA_TYPE_KLV, PLAYERS_DATA_TYPE_WMP};

static data_filepath_t
contribute_cached_filepath_type(players_data_t players_data_type) {
  switch (players_data_type) {
  case PLAYERS_DATA_TYPE_KLV:
    return DATA_FILEPATH_TYPE_KLV;
  case PLAYERS_DATA_TYPE_WMP:
    return DATA_FILEPATH_TYPE_WORDMAP;
  default:
    return DATA_FILEPATH_TYPE_KWG;
  }
}

// The identity of the file `player_index`'s loaded data of this type would be
// read from now, or NULL if nothing is loaded or the file cannot be found.
static char *contribute_current_identity(const Config *config,
                                         players_data_t players_data_type,
                                         int player_index) {
  const char *name = players_data_get_data_name(
      config->players_data, players_data_type, player_index);
  if (!name) {
    return NULL;
  }
  ErrorStack *path_errors = error_stack_create();
  char *path = data_filepaths_get_readable_filename(
      config->data_paths, name,
      contribute_cached_filepath_type(players_data_type), path_errors);
  char *identity = NULL;
  if (error_stack_is_empty(path_errors)) {
    identity = get_file_identity(path);
  }
  error_stack_destroy(path_errors);
  free(path);
  return identity;
}

// The identity of the file `name` of `type` resolves to now, or NULL.
static char *contribute_file_identity(const Config *config, const char *name,
                                      data_filepath_t type) {
  if (!name) {
    return NULL;
  }
  ErrorStack *path_errors = error_stack_create();
  char *path = data_filepaths_get_readable_filename(config->data_paths, name,
                                                    type, path_errors);
  char *identity = NULL;
  if (error_stack_is_empty(path_errors)) {
    identity = get_file_identity(path);
  }
  error_stack_destroy(path_errors);
  free(path);
  return identity;
}

// The letter distribution and the board layout are loaded again only when
// their *name* changes, like the players' data below -- so a distribution or
// layout file replaced on disk mid-run (download_data.sh, a new tarball) was
// verified by digest against the job's pin and then never read: the one in
// memory was played. Each is small; one whose file is not the file this path
// last read is read again. Called after the load, which has read any whose
// name changed.
static void
config_contribute_reload_changed_ld_and_layout(Config *config,
                                               ErrorStack *error_stack) {
  // A game made with the distribution the load just replaced (by name) holds
  // a pointer to it; the CLI's load drops such a game, and so does this.
  if (config->ld_changed && config->game) {
    game_destroy(config->game);
    config->game = NULL;
  }
  const char *layout_name = board_layout_get_name(config->board_layout);
  char *layout_identity =
      contribute_file_identity(config, layout_name, DATA_FILEPATH_TYPE_LAYOUT);
  if (!layout_identity || !config->contribute_layout_identity ||
      !strings_equal(layout_identity, config->contribute_layout_identity)) {
    char *name = string_duplicate(layout_name);
    board_layout_load(config->board_layout, config->data_paths, name,
                      error_stack);
    free(name);
    config_invalidate_everything(config, false);
  }
  // Recorded only once read: a failed read must be tried again next task.
  free(config->contribute_layout_identity);
  config->contribute_layout_identity =
      error_stack_is_empty(error_stack) ? layout_identity : NULL;
  if (!error_stack_is_empty(error_stack)) {
    free(layout_identity);
    return;
  }
  if (!config->ld) {
    return;
  }

  char *ld_name = to_lower_case(ld_get_name(config->ld));
  char *ld_identity =
      contribute_file_identity(config, ld_name, DATA_FILEPATH_TYPE_LD);
  if (!ld_identity || !config->contribute_ld_identity ||
      !strings_equal(ld_identity, config->contribute_ld_identity)) {
    LetterDistribution *fresh =
        ld_create(config->data_paths, ld_get_name(config->ld), error_stack);
    if (error_stack_is_empty(error_stack)) {
      if (config->game) {
        game_destroy(config->game);
        config->game = NULL;
      }
      ld_destroy(config->ld);
      config->ld = fresh;
      config->ld_changed = true;
      autoplay_results_set_ld(config->autoplay_results, config->ld);
      config_invalidate_everything(config, false);
    }
  }
  free(ld_name);
  free(config->contribute_ld_identity);
  config->contribute_ld_identity =
      error_stack_is_empty(error_stack) ? ld_identity : NULL;
  if (!error_stack_is_empty(error_stack)) {
    free(ld_identity);
  }
}

// Forgets every left-out table, for when the data they were made against
// changes under the same name.
static void config_forget_table_verdicts(Config *config) {
  for (int type = 0; type < NUMBER_OF_DATA; type++) {
    for (int player_idx = 0; player_idx < 2; player_idx++) {
      free(config->table_left_out[type][player_idx]);
      config->table_left_out[type][player_idx] = NULL;
    }
  }
}

// Players' lexical data is cached in memory by *name*: a load that finds a
// KWG, KLV, wordmap or rack info table of the requested name already loaded
// keeps it and never opens the file. What a task has verified, though, is the
// file on disk -- its digest against the job's pin, or (for a leave task's
// KLV) the artifact just fetched and written under a fixed name. Every leave
// task after a process's first wrote the new generation's KLV over the old
// one and then played the old one, still in memory under the same name; a
// wordmap or table this run rebuilt after its pin moved, or a lexicon a
// contributor updated mid-run, went the same way. So before each load, data
// whose file has changed since it was read -- or that this path did not read
// itself (settings.txt, an earlier command) -- is dropped and read again.
static void config_contribute_evict_changed_data(Config *config) {
  for (size_t i = 0;
       i < sizeof(contribute_cached_types) / sizeof(contribute_cached_types[0]);
       i++) {
    const players_data_t type = contribute_cached_types[i];
    bool changed = false;
    for (int player_index = 0; player_index < 2; player_index++) {
      if (!players_data_get_data(config->players_data, type, player_index)) {
        continue;
      }
      char *identity = contribute_current_identity(config, type, player_index);
      const char *recorded =
          config->contribute_loaded_identities[type][player_index];
      if (!identity || !recorded || !strings_equal(identity, recorded)) {
        changed = true;
      }
      free(identity);
    }
    if (changed) {
      players_data_evict(config->players_data, type);
      // What was checked or left out was against the old file, and a reload
      // can keep the name and even the address.
      config_forget_table_verdicts(config);
    }
  }
}

static void config_contribute_record_loaded_data(Config *config) {
  for (size_t i = 0;
       i < sizeof(contribute_cached_types) / sizeof(contribute_cached_types[0]);
       i++) {
    const players_data_t type = contribute_cached_types[i];
    for (int player_index = 0; player_index < 2; player_index++) {
      free(config->contribute_loaded_identities[type][player_index]);
      config->contribute_loaded_identities[type][player_index] =
          contribute_current_identity(config, type, player_index);
    }
  }
}

// Sets the variant, board layout, lexicon, letter distribution and (for each
// player) leaves that config_autoplay or game_load_cgp then need already
// loaded -- the direct-value equivalent of "-var/-bdn/-lex/-ld/-k1/-k2", never
// a command string. p1_lexicon/p2_lexicon (from each player's own "lexicon"
// field, -l1/-l2) override the job's shared lexicon for that player only, e.g.
// to compare bots on different lexicons; NULL means "use the shared lexicon".
//
// letter_distribution and board_layout are the files the job pins and the
// worker has just verified by digest, and are never NULL: a task request must
// state them (config_contribute_validate_common). Loaded by name every task,
// never left to whatever an earlier task or the contributor's settings.txt
// last loaded: a worker whose settings left standard21 loaded would otherwise
// verify standard15.txt and play every game on the other board.
//
// Every one of these flags is stated here, *before* the lexical data loads:
// config_load_lexicon_dependent_data decides whether to load a wordmap from
// them as it loads, and players pick up whatever it leaves behind. Setting
// them after the load, as the executors used to, applied each task's settings
// to the next task's load. A task that asked for no wordmap then got one if
// the task before it had asked -- for its own lexicon, whose wordmap nothing
// had checked against the .kwg on disk.
void config_contribute_load_lexicon_and_variant(
    Config *config, const char *lexicon, const char *variant,
    const char *letter_distribution, const char *board_layout,
    const char *p1_lexicon, const char *p2_lexicon, const char *p1_leaves,
    const char *p2_leaves, bool p1_use_wordmap, bool p2_use_wordmap,
    ErrorStack *error_stack) {
  config_contribute_evict_changed_data(config);
  for (int player_index = 0; player_index < 2; player_index++) {
    players_data_set_use_when_available(
        config->players_data, PLAYERS_DATA_TYPE_WMP, player_index,
        player_index == 0 ? p1_use_wordmap : p2_use_wordmap);
  }
  config_load_game_variant(config, variant, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_board_layout(config, board_layout, false, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_lexicon_dependent_data(
      config, lexicon, p1_lexicon, p2_lexicon, NULL, p1_leaves, p2_leaves,
      letter_distribution, /*use_wmp_has_value=*/false,
      /*p1_use_wmp_has_value=*/false,
      /*p2_use_wmp_has_value=*/false, /*is_loading_game_history=*/false,
      error_stack);
  if (error_stack_is_empty(error_stack)) {
    config_contribute_reload_changed_ld_and_layout(config, error_stack);
  }
  config_contribute_record_loaded_data(config);
}

// The small tables a player plays with: the key it names one by, the role the
// claim pins it under, and the data it is loaded as.
typedef struct ContributePlayerTable {
  const char *key;
  const char *role;
  players_data_t type;
} ContributePlayerTable;
static const ContributePlayerTable contribute_player_tables[] = {
    {CONTRIBUTE_KEY_PAT, "pat", PLAYERS_DATA_TYPE_PAT},
    {CONTRIBUTE_KEY_INFERENCE_TEMPERATURES, "inftemp",
     PLAYERS_DATA_TYPE_INFERENCE_TEMPERATURES},
    {CONTRIBUTE_KEY_PEG_ADJUST, "pegadjust", PLAYERS_DATA_TYPE_PEG_ADJUST},
};

// Reads the table each player names under `table->key` into names, NULL for
// none. A name becomes a path, and a table the claim does not pin is one
// nothing checked: it would come from this contributor's own data. Returns
// false, with an error pushed, for either.
static bool contribute_read_player_table(const ContributePlayerTable *table,
                                         const JsonValue *const players[2],
                                         const ContributeState *state,
                                         const char *names[2],
                                         ErrorStack *error_stack) {
  for (int player_index = 0; player_index < 2; player_index++) {
    names[player_index] = NULL;
    const JsonValue *value = json_object_get(players[player_index], table->key);
    if (value == NULL || json_is_null(value)) {
      continue;
    }
    const char *name =
        json_get_string_or_null(players[player_index], table->key);
    if (!name || !data_filepaths_is_safe_name(name)) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
          get_formatted_string("server sent an invalid %s", table->key));
      return false;
    }
    if (!contribute_expects_file(state, table->role, name)) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
          get_formatted_string("server sent the %s %.40s without pinning its "
                               "bytes in expected_data",
                               table->key, name));
      return false;
    }
    names[player_index] = name;
  }
  return true;
}

// Gives each player the tables it names, and no other: a table an earlier task
// loaded is dropped, and so is the choice this build otherwise makes for a
// player (PAT weights are on auto even here, and would come from whatever this
// contributor has). The tables are a few kilobytes, so they are read again for
// every task, which also takes up a file replaced under its name and prepares
// the PAT weights with the win% table as it is now.
//
// After the lexicon's load, which the PAT weights are prepared for. `state` may
// be NULL only when no player names a table.
void config_contribute_load_player_tables(Config *config,
                                          const JsonValue *player1,
                                          const JsonValue *player2,
                                          const ContributeState *state,
                                          ErrorStack *error_stack) {
  const JsonValue *const players[2] = {player1, player2};
  bool any_changed = false;
  bool any_pat = false;
  for (size_t table_idx = 0;
       table_idx <
       sizeof(contribute_player_tables) / sizeof(contribute_player_tables[0]);
       table_idx++) {
    const ContributePlayerTable *table = &contribute_player_tables[table_idx];
    config->table_auto[table->type][0] = false;
    config->table_auto[table->type][1] = false;
    const char *names[2];
    if (!contribute_read_player_table(table, players, state, names,
                                      error_stack)) {
      break;
    }
    const bool any_named = names[0] != NULL || names[1] != NULL;
    if (!any_named &&
        !players_data_get_data(config->players_data, table->type, 0) &&
        !players_data_get_data(config->players_data, table->type, 1)) {
      continue;
    }
    any_changed = true;
    any_pat = any_pat || (any_named && table->type == PLAYERS_DATA_TYPE_PAT);
    players_data_evict(config->players_data, table->type);
    if (any_named) {
      players_data_set(config->players_data, table->type, config->data_paths,
                       names[0], names[1], error_stack);
    }
    if (!error_stack_is_empty(error_stack)) {
      break;
    }
  }
  if (any_pat && error_stack_is_empty(error_stack)) {
    // Their utility correction is built from the distribution's own win% table,
    // whichever the player simulates with.
    char *win_pct_name = win_pct_get_default_name(ld_get_name(config->ld));
    if (contribute_expects_file(state, "winpct", win_pct_name)) {
      config_prepare_pat_weights(config, error_stack);
    } else {
      error_stack_push(
          error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
          get_formatted_string("server sent PAT weights without pinning %s, "
                               "which they need, in expected_data",
                               win_pct_name));
    }
    free(win_pct_name);
  }
  if (any_changed) {
    // They still borrow the tables just dropped.
    config_rebuild_lexical_games(config);
  }
}

// Parses a threshold/sampling-rule name the same way the CLI's th1/th2/
// sa1/sa2 args do (see the ARG_TOKEN_P1_THRESHOLD/ARG_TOKEN_P1_SAMPLING_RULE
// handling below), without going through a parsed CLI arg.
static void config_contribute_parse_threshold(const char *value,
                                              bai_threshold_t *out,
                                              ErrorStack *error_stack) {
  if (has_iprefix(value, BAI_THRESHOLD_NONE_STRING)) {
    *out = BAI_THRESHOLD_NONE;
  } else if (has_iprefix(value, BAI_THRESHOLD_GK16_STRING)) {
    *out = BAI_THRESHOLD_GK16;
  } else {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_MALFORMED_THRESHOLD,
                     get_formatted_string(
                         "server sent an unrecognized threshold: %s", value));
  }
}

//
// birdtest names the rules "round_robin" and "top_two_ids" -- its validation
// and schema accept nothing else -- which the CLI's "rr"/"tt" matching below
// refuses. That went unnoticed while a request could leave the rule null, and
// would have failed every simulating task once requests state every setting,
// so birdtest's names are matched exactly first.
static void config_contribute_parse_sampling_rule(const char *value,
                                                  bai_sampling_rule_t *out,
                                                  ErrorStack *error_stack) {
  // Neither exact name is a prefix of the other rule's CLI spelling, so
  // testing each rule's two forms together matches what testing the exact
  // names first did.
  if (strings_equal(value, "round_robin") ||
      has_iprefix(value, BAI_SAMPLING_RULE_ROUND_ROBIN_STRING)) {
    *out = BAI_SAMPLING_RULE_ROUND_ROBIN;
  } else if (strings_equal(value, "top_two_ids") ||
             has_iprefix(value, BAI_SAMPLING_RULE_TOP_TWO_IDS_STRING)) {
    *out = BAI_SAMPLING_RULE_TOP_TWO_IDS;
  } else {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_MALFORMED_SAMPLING_RULE,
        get_formatted_string("server sent an unrecognized sampling rule: %s",
                             value));
  }
}

// Resets every per-player setting a task request can leave null to MAGPIE's
// own defaults: static play (no plies), the default play count, stopping
// condition, iteration limits, BAI settings and utility weights, "best"
// recording and "equity" sorting, and PlayChooser off.
//
// A null in a request has to mean the same thing on every contributor's
// machine. Without this it meant "whatever this process last had": the
// contributor's settings.txt, a command run before contribute -- or, the case
// that actually bites, the previous task in the same run. A job pitting two
// static players, claimed right after one with a simming player, would have
// simulated every move, because a null num_plies left the previous job's
// plies in place.
//
// PlayChooser is reset for the same reason, and stays off for a player that
// does not state play_chooser: one left on from an earlier task would
// otherwise govern how this player plays.
static void config_contribute_reset_player_settings(Config *config,
                                                    int player_index,
                                                    ErrorStack *error_stack) {
  const bool p1 = player_index == 0;
  *(p1 ? &config->p1_max_iterations : &config->p2_max_iterations) =
      CONFIG_DEFAULT_MAX_ITERATIONS;
  *(p1 ? &config->p1_sim_plies : &config->p2_sim_plies) = 0;
  *(p1 ? &config->p1_num_plays : &config->p2_num_plays) =
      CONFIG_DEFAULT_NUM_PLAYS;
  *(p1 ? &config->p1_stop_cond_pct : &config->p2_stop_cond_pct) =
      CONFIG_DEFAULT_STOP_COND_PCT;
  *(p1 ? &config->p1_sim_with_inference : &config->p2_sim_with_inference) =
      true;
  *(p1 ? &config->p1_time_limit_seconds : &config->p2_time_limit_seconds) =
      CONFIG_DEFAULT_TIME_LIMIT_SECONDS;
  *(p1 ? &config->p1_movegen_budget : &config->p2_movegen_budget) = 0;
  *(p1 ? &config->p1_use_book : &config->p2_use_book) = false;
  // Not a player's setting, but a loaded opening book would answer an
  // opening-rack task's sims instead of simulating them.
  config_unload_opening_book(config);
  *(p1 ? &config->p1_min_play_iterations : &config->p2_min_play_iterations) =
      CONFIG_DEFAULT_MIN_PLAY_ITERATIONS;
  *(p1 ? &config->p1_threshold : &config->p2_threshold) = BAI_THRESHOLD_GK16;
  // birdtest has no field for these.
  config->player_prune_options[player_index] = bai_prune_options_default();
  *(p1 ? &config->p1_sampling_rule : &config->p2_sampling_rule) =
      BAI_SAMPLING_RULE_TOP_TWO_IDS;
  *(p1 ? &config->p1_eq_margin_inference : &config->p2_eq_margin_inference) =
      int_to_equity(CONFIG_DEFAULT_INFERENCE_MARGIN);
  *(p1 ? &config->p1_inference_temperature
       : &config->p2_inference_temperature) =
      int_to_equity(CONFIG_DEFAULT_INFERENCE_TEMPERATURE);
  // The cube says nothing: birdtest has no field for it (-icube1/-icube2).
  config->player_inference_cube_trust[player_index] =
      CONFIG_DEFAULT_INFERENCE_CUBE_TRUST;
  *(p1 ? &config->p1_utility_w_winpct : &config->p2_utility_w_winpct) =
      CONFIG_DEFAULT_UTILITY_W_WINPCT;
  *(p1 ? &config->p1_utility_w_spread : &config->p2_utility_w_spread) =
      CONFIG_DEFAULT_UTILITY_W_SPREAD;
  *(p1 ? &config->p1_utility_spread_scale : &config->p2_utility_spread_scale) =
      CONFIG_DEFAULT_UTILITY_SPREAD_SCALE;
  *(p1 ? &config->p1_play_chooser_time_ms : &config->p2_play_chooser_time_ms) =
      -1.0;
  config->play_chooser_settings[player_index] = (PlayChooserSettings){0};
  // Steering off until a simulating player's inference_steer turns it on: this
  // build steers by default wherever an inference has temperatures.
  config->player_inference_steer[player_index] = (ConfigInferenceSteer){0};
  // Margin forecast off: birdtest has no field for it (-sm1/-sm2), and it
  // changes a simmed play's equity and utility, so it is reset rather than
  // left to the build's default or a contributor's -smargin.
  *(p1 ? &config->p1_sim_margin_forecast : &config->p2_sim_margin_forecast) =
      false;
  // Bag cycling on, the build's default: birdtest has no field for it
  // (-sbc1/-sbc2), and it changes how a simulation samples, so a
  // contributor's -sbagcycle false must not govern how this player plays.
  *(p1 ? &config->p1_sim_bag_cycle : &config->p2_sim_bag_cycle) = true;
  // LAMC, RLAMC and the rollout finish off until a simulating player's
  // sim_finish, lamc and rlamc turn them on
  // (config_contribute_apply_rollout_search): each changes what a simming
  // player plays, so neither this build's -sfinish default nor a
  // contributor's -lamc or -rlamc may govern it, and a static player's are
  // off.
  *(p1 ? &config->p1_sim_finish : &config->p2_sim_finish) = false;
  *(p1 ? &config->p1_sim_lamc : &config->p2_sim_lamc) = false;
  config_lamc_args_set_defaults(p1 ? &config->p1_lamc_args
                                   : &config->p2_lamc_args);
  rlamc_args_set_defaults(p1 ? &config->p1_sim_rlamc : &config->p2_sim_rlamc);
  // A simulating player states its per-play minimum and time limit, and LAMC
  // its max_evaluated, max_rounds and num_finalists, so RLAMC's own defaults
  // for the ones
  // the user has not set (config_set_sim_args_rlamc) never replace them.
  *(p1 ? &config->p1_min_play_iterations_set
       : &config->p2_min_play_iterations_set) = true;
  *(p1 ? &config->p1_time_limit_set : &config->p2_time_limit_set) = true;
  config->lamc_max_evaluated_set = true;
  config->lamc_max_rounds_set = true;
  config->lamc_num_finalists_set = true;
  // Solving off: a request turns it on per player, and a contributor's
  // -eplies1 must not.
  autoplay_solver_settings_set_defaults(&config->solver_settings[p1 ? 0 : 1]);
  config_load_record_type(config, MOVE_RECORD_BEST_STRING, player_index,
                          error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_sort_type(config, MOVE_SORT_EQUITY_STRING, player_index,
                        error_stack);
}

// The keys every player object must state, whether or not the player
// simulates. A request used to leave most settings null, meaning "this
// worker's compile-time default", which made a result a function of the task
// *and* of the MAGPIE release that ran it: two workers on releases with
// different defaults played the same task differently, and a version floor --
// a minimum, not a pin -- could not exclude either. The server now writes
// every one of these into the player config when the config is created, so a
// request without one comes from a server this build does not understand, and
// is refused rather than filled in.
//
// num_plays is here, not with the simulation keys: an opening-rack analysis
// sizes its move list from it, simulating or not.
static const char *const contribute_required_player_keys[] = {
    // The lexicon and leaves too: absent, the load kept whatever leaves were
    // loaded already -- another job's, or a leave task's fetched KLV.
    CONTRIBUTE_KEY_PLAYER_LEXICON,
    CONTRIBUTE_KEY_LEAVES,
    CONTRIBUTE_KEY_RECORDER_TYPE,
    CONTRIBUTE_KEY_SORT_STRATEGY,
    CONTRIBUTE_KEY_NUM_PLIES,
    CONTRIBUTE_KEY_NUM_PLAYS,
    CONTRIBUTE_KEY_NUM_PLIES_RECORDED,
    CONTRIBUTE_KEY_NUM_PLAYS_RECORDED,
    CONTRIBUTE_KEY_MOVEGEN_MARGIN,
    // Whether the player solves endgames and pre-endgames, if only as 0:
    // absent, a request would play whatever this build defaults to.
    CONTRIBUTE_KEY_ENDGAME_PLIES,
    CONTRIBUTE_KEY_PEG_MAX_BAG,
};

// The keys a player that runs PEG (peg_max_bag > 0) must state, and the ones
// it must state as well when its nested lookahead is on. Stated exactly then:
// a player that states one it does not use was built by a server that thinks
// it runs, which is refused rather than guessed at.
static const char *const contribute_peg_keys[] = {
    CONTRIBUTE_KEY_PEG_STAGE_TOP_K,
    CONTRIBUTE_KEY_PEG_SCENARIO_STRIDE,
    CONTRIBUTE_KEY_PEG_OPP_MODEL,
    CONTRIBUTE_KEY_PEG_NESTED,
};
static const char *const contribute_peg_nested_keys[] = {
    CONTRIBUTE_KEY_PEG_NESTED_CAND_CAPS,
    CONTRIBUTE_KEY_PEG_NESTED_MAX_DEPTH,
    CONTRIBUTE_KEY_PEG_NESTED_STRIDES,
};

// The keys a simulating player must state as well. A static player never
// reads them, and the server sends them null for one.
static const char *const contribute_required_simmer_keys[] = {
    CONTRIBUTE_KEY_MAX_ITERATIONS,
    CONTRIBUTE_KEY_STOPPING_PCT,
    CONTRIBUTE_KEY_USE_INFERENCE,
    CONTRIBUTE_KEY_TIME_LIMIT_SECS,
    CONTRIBUTE_KEY_MIN_PLAY_ITERATIONS,
    CONTRIBUTE_KEY_THRESHOLD,
    CONTRIBUTE_KEY_SAMPLING_RULE,
    CONTRIBUTE_KEY_INFERENCE_MARGIN,
    CONTRIBUTE_KEY_UTILITY_W_WINPCT,
    CONTRIBUTE_KEY_UTILITY_W_SPREAD,
    CONTRIBUTE_KEY_UTILITY_SPREAD_SCALE,
    CONTRIBUTE_KEY_WIN_PCT_MODEL,
    CONTRIBUTE_KEY_SIM_FINISH,
    CONTRIBUTE_KEY_LAMC,
    CONTRIBUTE_KEY_RLAMC,
};

// The keys only a games or game_pairs player may state. The tables would change
// what the leaves and books made by the other job types are measured with.
static const char *const contribute_games_only_keys[] = {
    CONTRIBUTE_KEY_OPENING_BOOK, CONTRIBUTE_KEY_PLAY_CHOOSER,
    CONTRIBUTE_KEY_PAT,          CONTRIBUTE_KEY_INFERENCE_TEMPERATURES,
    CONTRIBUTE_KEY_PEG_ADJUST,   CONTRIBUTE_KEY_INFERENCE_STEER,
};
enum {
  CONTRIBUTE_NUM_GAMES_ONLY_KEYS =
      sizeof(contribute_games_only_keys) / sizeof(contribute_games_only_keys[0])
};

// The keys a player whose plays PlayChooser chooses must state: its budget,
// what it values, and the margin it infers with where it has no temperatures.
static const char *const contribute_required_chooser_keys[] = {
    CONTRIBUTE_KEY_MOVEGENS_PER_MOVE,    CONTRIBUTE_KEY_WIN_PCT_MODEL,
    CONTRIBUTE_KEY_UTILITY_W_WINPCT,     CONTRIBUTE_KEY_UTILITY_W_SPREAD,
    CONTRIBUTE_KEY_UTILITY_SPREAD_SCALE, CONTRIBUTE_KEY_INFERENCE_MARGIN,
};

// The keys it must not, since PlayChooser decides each of them itself: a server
// that states one thinks it does something.
static const char *const contribute_refused_chooser_keys[] = {
    CONTRIBUTE_KEY_MAX_ITERATIONS,  CONTRIBUTE_KEY_STOPPING_PCT,
    CONTRIBUTE_KEY_USE_INFERENCE,   CONTRIBUTE_KEY_TIME_LIMIT_SECS,
    CONTRIBUTE_KEY_THRESHOLD,       CONTRIBUTE_KEY_SAMPLING_RULE,
    CONTRIBUTE_KEY_SIM_FINISH,      CONTRIBUTE_KEY_LAMC,
    CONTRIBUTE_KEY_RLAMC,           CONTRIBUTE_KEY_MIN_PLAY_ITERATIONS,
    CONTRIBUTE_KEY_INFERENCE_STEER, CONTRIBUTE_KEY_OPENING_BOOK,
};

// Pushes an error naming the first of `keys` that `object` leaves absent or
// null, and returns false. `what` names the object in the message.
static bool contribute_require_keys(const JsonValue *object,
                                    const char *const *keys, int num_keys,
                                    const char *what, ErrorStack *error_stack) {
  for (int i = 0; i < num_keys; i++) {
    const JsonValue *value = json_object_get(object, keys[i]);
    if (!value || json_is_null(value)) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
          get_formatted_string("server sent a %s with no %s, and contribute "
                               "takes no setting from this build's defaults",
                               what, keys[i]));
      return false;
    }
  }
  return true;
}

// Pushes an error naming the first of `keys` that `object` states (non-null)
// although `what` says it must not, and returns false.
static bool contribute_refuse_keys(const JsonValue *object,
                                   const char *const *keys, int num_keys,
                                   const char *what, ErrorStack *error_stack) {
  for (int i = 0; i < num_keys; i++) {
    const JsonValue *value = json_object_get(object, keys[i]);
    if (value && !json_is_null(value)) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
          get_formatted_string("server sent a %s with a %s", what, keys[i]));
      return false;
    }
  }
  return true;
}

// Reads an array of integers, each at least `min`, of 1 to `max_count`
// elements (exactly `max_count` when `exact`), into `out`. Returns the count,
// or pushes an error and returns 0.
static int contribute_get_int_array(const JsonValue *object, const char *key,
                                    int min, int max_count, bool exact,
                                    int *out, ErrorStack *error_stack) {
  const JsonValue *array = json_object_get(object, key);
  const int n = json_is_array(array) ? json_array_length(array) : -1;
  if (n < 1 || n > max_count || (exact && n != max_count)) {
    error_stack_push(error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
                     get_formatted_string("server sent an invalid %s", key));
    return 0;
  }
  for (int i = 0; i < n; i++) {
    const int64_t value = json_array_get_int_or(array, i, INT64_MIN);
    if (value < min || value > INT_MAX) {
      error_stack_push(error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
                       get_formatted_string("server sent an invalid %s", key));
      return 0;
    }
    out[i] = (int)value;
  }
  return n;
}

// Pushes "server sent an invalid <what><key>" for a setting of a lamc or
// rlamc object (`what` names the object, as "lamc." or "rlamc.levels[1].").
static void contribute_push_invalid(const char *what, const char *key,
                                    ErrorStack *error_stack) {
  error_stack_push(
      error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
      get_formatted_string("server sent an invalid %s%s", what, key));
}

// Reads `key` of `object`, a JSON bool, into *value; false, with an error
// pushed, if it is absent or anything but a bool.
static bool contribute_read_bool(const JsonValue *object, const char *key,
                                 const char *what, bool *value,
                                 ErrorStack *error_stack) {
  const bool as_true = json_get_bool_or(object, key, true);
  if (as_true != json_get_bool_or(object, key, false)) {
    contribute_push_invalid(what, key, error_stack);
    return false;
  }
  *value = as_true;
  return true;
}

// Reads `key` of `object`, a whole number from min to max, into *value, as
// the CLI's config_load_int reads the option it stands for; false, with an
// error pushed, otherwise.
static bool contribute_read_int(const JsonValue *object, const char *key,
                                const char *what, int min, int max, int *value,
                                ErrorStack *error_stack) {
  double number = 0;
  if (!json_number(json_object_get(object, key), &number) ||
      number != floor(number) || number < min || number > max) {
    contribute_push_invalid(what, key, error_stack);
    return false;
  }
  *value = (int)number;
  return true;
}

// Reads `key` of `object`, a finite number from min to max, into *value, as
// the CLI's config_load_double reads the option it stands for; false, with an
// error pushed, otherwise.
static bool contribute_read_double(const JsonValue *object, const char *key,
                                   const char *what, double min, double max,
                                   double *value, ErrorStack *error_stack) {
  double number = 0;
  if (!json_number(json_object_get(object, key), &number) ||
      !isfinite(number) || number < min || number > max) {
    contribute_push_invalid(what, key, error_stack);
    return false;
  }
  *value = number;
  return true;
}

// Whether `object` is a JSON object with no key but `keys`, all of them
// stated (non-null); if not, pushes an error naming the first stray or
// missing key and returns false. A lamc or rlamc object a server sends with
// a setting this build does not know asks for a search this build would not
// run, so it is refused rather than run without it.
static bool contribute_exact_keys(const JsonValue *object,
                                  const char *const *keys, int num_keys,
                                  const char *what, ErrorStack *error_stack) {
  if (!json_is_object(object)) {
    error_stack_push(error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
                     get_formatted_string("server sent a %s that is not an "
                                          "object",
                                          what));
    return false;
  }
  const int size = json_object_size(object);
  for (int member_idx = 0; member_idx < size; member_idx++) {
    const char *key = json_object_key_at(object, member_idx);
    bool known = false;
    for (int key_idx = 0; !known && key_idx < num_keys; key_idx++) {
      known = strings_equal(key, keys[key_idx]);
    }
    if (!known) {
      error_stack_push(error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
                       get_formatted_string(
                           "server sent a %s with an unknown %s", what, key));
      return false;
    }
  }
  return contribute_require_keys(object, keys, num_keys, what, error_stack);
}

// Reads a lamc or rlamc object's enabled; when it is false, the object must
// state nothing else: a setting stated for a search that is off comes from a
// server that thinks it runs. Returns false, with an error pushed, on a
// malformed object.
static bool contribute_read_enabled(const JsonValue *object, const char *what,
                                    bool *enabled, ErrorStack *error_stack) {
  if (!json_is_object(object)) {
    error_stack_push(error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
                     get_formatted_string("server sent a %s that is not an "
                                          "object",
                                          what));
    return false;
  }
  char *prefix = get_formatted_string("%s.", what);
  const bool ok = contribute_read_bool(object, CONTRIBUTE_KEY_ENABLED, prefix,
                                       enabled, error_stack);
  free(prefix);
  if (!ok) {
    return false;
  }
  if (!*enabled && json_object_size(object) != 1) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
        get_formatted_string("server sent a %s with settings while it is off",
                             what));
    return false;
  }
  return true;
}

// Reads a simulating player's lamc object into *enabled and *lamc_args, with
// exactly the ranges config_load_lamc gives the -lamc* options. Returns false,
// with an error pushed, on any setting the CLI would refuse.
static bool contribute_read_lamc(const JsonValue *lamc, bool *enabled,
                                 LamcArgs *lamc_args, ErrorStack *error_stack) {
  if (!contribute_read_enabled(lamc, CONTRIBUTE_KEY_LAMC, enabled,
                               error_stack)) {
    return false;
  }
  if (!*enabled) {
    return true;
  }
  static const char *const lamc_keys[] = {
      CONTRIBUTE_KEY_ENABLED,
      CONTRIBUTE_KEY_LAMC_POOL_SIZE,
      CONTRIBUTE_KEY_LAMC_KEEP,
      CONTRIBUTE_KEY_LAMC_SEED_PLAYS,
      CONTRIBUTE_KEY_LAMC_SHALLOW_SAMPLES,
      CONTRIBUTE_KEY_LAMC_MAX_ROUNDS,
      CONTRIBUTE_KEY_LAMC_STABLE_ROUNDS,
      CONTRIBUTE_KEY_LAMC_EXPLORE_SHARE,
      CONTRIBUTE_KEY_LAMC_MAX_UNIVERSE,
      CONTRIBUTE_KEY_LAMC_MAX_EVALUATED,
      CONTRIBUTE_KEY_LAMC_MAX_BAG,
      CONTRIBUTE_KEY_LAMC_NUM_FINALISTS,
      CONTRIBUTE_KEY_LAMC_STATIC_FINALISTS,
      CONTRIBUTE_KEY_LAMC_REFINE,
      CONTRIBUTE_KEY_LAMC_SKIP_TWINS,
      CONTRIBUTE_KEY_LAMC_LENGTH_SCALE,
      CONTRIBUTE_KEY_LAMC_UCB_BETA,
      CONTRIBUTE_KEY_LAMC_FEATURES,
  };
  if (!contribute_exact_keys(lamc, lamc_keys,
                             sizeof(lamc_keys) / sizeof(lamc_keys[0]),
                             CONTRIBUTE_KEY_LAMC, error_stack)) {
    return false;
  }
  const char *what = CONTRIBUTE_KEY_LAMC ".";
  LamcArgs args = *lamc_args;
  // The ranges config_load_lamc gives the -lamc* options.
  const struct {
    const char *key;
    int min;
    int max;
    int *value;
  } int_settings[] = {
      {CONTRIBUTE_KEY_LAMC_POOL_SIZE, 2, LAMC_MAX_POOL_SIZE, &args.pool_size},
      {CONTRIBUTE_KEY_LAMC_KEEP, 1, LAMC_MAX_KEEP, &args.keep},
      {CONTRIBUTE_KEY_LAMC_SEED_PLAYS, 1, LAMC_MAX_POOL_SIZE, &args.seed_plays},
      {CONTRIBUTE_KEY_LAMC_SHALLOW_SAMPLES, 1, LAMC_MAX_SHALLOW_SAMPLES,
       &args.shallow_samples},
      {CONTRIBUTE_KEY_LAMC_MAX_ROUNDS, 1, LAMC_MAX_ROUNDS, &args.max_rounds},
      {CONTRIBUTE_KEY_LAMC_STABLE_ROUNDS, 1, LAMC_MAX_ROUNDS,
       &args.stable_rounds},
      {CONTRIBUTE_KEY_LAMC_MAX_UNIVERSE, 2, LAMC_MAX_UNIVERSE,
       &args.max_universe},
      {CONTRIBUTE_KEY_LAMC_MAX_EVALUATED, 2, LAMC_MAX_EVALUATED,
       &args.max_evaluated},
      {CONTRIBUTE_KEY_LAMC_NUM_FINALISTS, 0, LAMC_MAX_POOL_SIZE,
       &args.num_finalists},
      {CONTRIBUTE_KEY_LAMC_MAX_BAG, 0, LAMC_MAX_BAG, &args.max_bag},
      {CONTRIBUTE_KEY_LAMC_STATIC_FINALISTS, 0, LAMC_MAX_POOL_SIZE,
       &args.static_finalists},
  };
  for (size_t setting_idx = 0;
       setting_idx < sizeof(int_settings) / sizeof(int_settings[0]);
       setting_idx++) {
    if (!contribute_read_int(lamc, int_settings[setting_idx].key, what,
                             int_settings[setting_idx].min,
                             int_settings[setting_idx].max,
                             int_settings[setting_idx].value, error_stack)) {
      return false;
    }
  }
  const struct {
    const char *key;
    double min;
    double max;
    double *value;
  } double_settings[] = {
      {CONTRIBUTE_KEY_LAMC_EXPLORE_SHARE, 0.01, 0.95, &args.explore_share},
      {CONTRIBUTE_KEY_LAMC_LENGTH_SCALE, 0.01, 100.0, &args.length_scale},
      {CONTRIBUTE_KEY_LAMC_UCB_BETA, 0.0, 100.0, &args.ucb_beta},
  };
  for (size_t setting_idx = 0;
       setting_idx < sizeof(double_settings) / sizeof(double_settings[0]);
       setting_idx++) {
    if (!contribute_read_double(
            lamc, double_settings[setting_idx].key, what,
            double_settings[setting_idx].min, double_settings[setting_idx].max,
            double_settings[setting_idx].value, error_stack)) {
      return false;
    }
  }
  if (!contribute_read_bool(lamc, CONTRIBUTE_KEY_LAMC_REFINE, what,
                            &args.refine, error_stack) ||
      !contribute_read_bool(lamc, CONTRIBUTE_KEY_LAMC_SKIP_TWINS, what,
                            &args.skip_twins, error_stack)) {
    return false;
  }
  // As play_feature_parse_set reads -lamcfeatures: at least one, each a
  // feature's name, none twice.
  const JsonValue *features =
      json_object_get(lamc, CONTRIBUTE_KEY_LAMC_FEATURES);
  const int num_features =
      json_is_array(features) ? json_array_length(features) : 0;
  if (num_features < 1) {
    contribute_push_invalid(what, CONTRIBUTE_KEY_LAMC_FEATURES, error_stack);
    return false;
  }
  for (int feature_idx = 0; feature_idx < NUMBER_OF_PLAY_FEATURES;
       feature_idx++) {
    args.features[feature_idx] = false;
  }
  for (int item_idx = 0; item_idx < num_features; item_idx++) {
    const char *name = json_array_get_string(features, item_idx);
    const play_feature_t feature =
        name ? play_feature_from_name(name) : NUMBER_OF_PLAY_FEATURES;
    if (feature == NUMBER_OF_PLAY_FEATURES || args.features[feature]) {
      contribute_push_invalid(what, CONTRIBUTE_KEY_LAMC_FEATURES, error_stack);
      return false;
    }
    args.features[feature] = true;
  }
  args.enabled = false;
  *lamc_args = args;
  return true;
}

// Reads one level of a simulating player's rlamc object into *settings, with
// exactly the ranges config_load_rlamc gives the -rlamc* options. Returns
// false, with an error pushed, on any setting the CLI would refuse.
static bool contribute_read_rlamc_level(const JsonValue *level, int level_idx,
                                        RlamcSettings *settings,
                                        ErrorStack *error_stack) {
  static const char *const level_keys[] = {
      CONTRIBUTE_KEY_RLAMC_LAST_PLY,    CONTRIBUTE_KEY_RLAMC_NUM_CANDIDATES,
      CONTRIBUTE_KEY_RLAMC_NUM_SAMPLES, CONTRIBUTE_KEY_RLAMC_HORIZON_PLIES,
      CONTRIBUTE_KEY_RLAMC_MARGIN,      CONTRIBUTE_KEY_RLAMC_DECISION_CACHE,
      CONTRIBUTE_KEY_RLAMC_SEARCH,      CONTRIBUTE_KEY_RLAMC_POOL_SIZE,
      CONTRIBUTE_KEY_RLAMC_ROUNDS,      CONTRIBUTE_KEY_RLAMC_FINISH,
  };
  char *what = get_formatted_string(
      CONTRIBUTE_KEY_RLAMC "." CONTRIBUTE_KEY_RLAMC_LEVELS "[%d].", level_idx);
  char *level_what = get_formatted_string(
      CONTRIBUTE_KEY_RLAMC "." CONTRIBUTE_KEY_RLAMC_LEVELS "[%d]", level_idx);
  const bool keys_ok = contribute_exact_keys(
      level, level_keys, sizeof(level_keys) / sizeof(level_keys[0]), level_what,
      error_stack);
  free(level_what);
  if (!keys_ok) {
    free(what);
    return false;
  }
  RlamcSettings read = *settings;
  // The ranges config_load_rlamc gives the -rlamc* options.
  const struct {
    const char *key;
    int min;
    int max;
    int *value;
  } int_settings[] = {
      {CONTRIBUTE_KEY_RLAMC_LAST_PLY, 0, RLAMC_MAX_PLY_INDEX, &read.last_ply},
      {CONTRIBUTE_KEY_RLAMC_NUM_SAMPLES, 1, RLAMC_MAX_SAMPLES,
       &read.num_samples},
      {CONTRIBUTE_KEY_RLAMC_HORIZON_PLIES, 0, RLAMC_MAX_PLIES,
       &read.horizon_plies},
      {CONTRIBUTE_KEY_RLAMC_POOL_SIZE, 2, RLAMC_MAX_POOL_SIZE, &read.pool_size},
      {CONTRIBUTE_KEY_RLAMC_ROUNDS, 1, RLAMC_MAX_ROUNDS, &read.rounds},
      {CONTRIBUTE_KEY_RLAMC_NUM_CANDIDATES, 1, RLAMC_MAX_CANDIDATES,
       &read.num_candidates},
      {CONTRIBUTE_KEY_RLAMC_MARGIN, 0, RLAMC_MAX_MARGIN, &read.margin},
  };
  bool ok = true;
  for (size_t setting_idx = 0;
       ok && setting_idx < sizeof(int_settings) / sizeof(int_settings[0]);
       setting_idx++) {
    ok = contribute_read_int(level, int_settings[setting_idx].key, what,
                             int_settings[setting_idx].min,
                             int_settings[setting_idx].max,
                             int_settings[setting_idx].value, error_stack);
  }
  bool finish = true;
  ok = ok &&
       contribute_read_bool(level, CONTRIBUTE_KEY_RLAMC_DECISION_CACHE, what,
                            &read.decision_cache, error_stack) &&
       contribute_read_bool(level, CONTRIBUTE_KEY_RLAMC_FINISH, what, &finish,
                            error_stack);
  if (ok) {
    // As rlamc_read_value reads -rlamcsearch.
    const char *search =
        json_get_string_or_null(level, CONTRIBUTE_KEY_RLAMC_SEARCH);
    if (search && strings_iequal(search, CONTRIBUTE_RLAMC_SEARCH_LAMC)) {
      read.lamc_search = true;
    } else if (search && strings_iequal(search, CONTRIBUTE_RLAMC_SEARCH_TOPK)) {
      read.lamc_search = false;
    } else {
      contribute_push_invalid(what, CONTRIBUTE_KEY_RLAMC_SEARCH, error_stack);
      ok = false;
    }
  }
  free(what);
  if (!ok) {
    return false;
  }
  read.skip_finish = !finish;
  *settings = read;
  return true;
}

// Reads a simulating player's rlamc object into *rlamc_args, with exactly the
// ranges config_load_rlamc gives the -rlamc* options. Returns false, with an
// error pushed, on any setting the CLI would refuse.
static bool contribute_read_rlamc(const JsonValue *rlamc, RlamcArgs *rlamc_args,
                                  ErrorStack *error_stack) {
  RlamcArgs args;
  rlamc_args_set_defaults(&args);
  if (!contribute_read_enabled(rlamc, CONTRIBUTE_KEY_RLAMC, &args.enabled,
                               error_stack)) {
    return false;
  }
  if (!args.enabled) {
    *rlamc_args = args;
    return true;
  }
  static const char *const rlamc_keys[] = {
      CONTRIBUTE_KEY_ENABLED,
      CONTRIBUTE_KEY_RLAMC_DEPTH,
      CONTRIBUTE_KEY_RLAMC_PRE_ENDGAME,
      CONTRIBUTE_KEY_RLAMC_LEVELS,
  };
  const char *what = CONTRIBUTE_KEY_RLAMC ".";
  bool pre_endgame = true;
  if (!contribute_exact_keys(rlamc, rlamc_keys,
                             sizeof(rlamc_keys) / sizeof(rlamc_keys[0]),
                             CONTRIBUTE_KEY_RLAMC, error_stack) ||
      !contribute_read_int(rlamc, CONTRIBUTE_KEY_RLAMC_DEPTH, what, 1,
                           RLAMC_MAX_DEPTH, &args.depth, error_stack) ||
      !contribute_read_bool(rlamc, CONTRIBUTE_KEY_RLAMC_PRE_ENDGAME, what,
                            &pre_endgame, error_stack)) {
    return false;
  }
  // One level object per level of search, as the CLI takes at most one value
  // per level; stated in full here, so exactly depth of them.
  const JsonValue *levels = json_object_get(rlamc, CONTRIBUTE_KEY_RLAMC_LEVELS);
  if (!json_is_array(levels) || json_array_length(levels) != args.depth) {
    contribute_push_invalid(what, CONTRIBUTE_KEY_RLAMC_LEVELS, error_stack);
    return false;
  }
  for (int level_idx = 0; level_idx < args.depth; level_idx++) {
    if (!contribute_read_rlamc_level(json_array_get(levels, level_idx),
                                     level_idx, &args.levels[level_idx],
                                     error_stack)) {
      return false;
    }
  }
  // As config_load_rlamc_option fills them: each level past the last stated
  // takes the last's settings (no search reads them), and -rlamcpeg's one
  // value is every level's, though only the first level reads it.
  for (int level_idx = args.depth; level_idx < RLAMC_MAX_DEPTH; level_idx++) {
    args.levels[level_idx] = args.levels[args.depth - 1];
  }
  for (int level_idx = 0; level_idx < RLAMC_MAX_DEPTH; level_idx++) {
    args.levels[level_idx].pre_endgame = pre_endgame;
  }
  *rlamc_args = args;
  return true;
}

// Applies a simulating player's sim_finish, lamc and rlamc, on top of the
// reset's "off": all three required (contribute_required_simmer_keys), each
// value in the range the CLI's option for it accepts. Nothing is applied
// unless all of them are valid.
static void config_contribute_apply_rollout_search(Config *config,
                                                   const JsonValue *player,
                                                   int player_index,
                                                   ErrorStack *error_stack) {
  const bool p1 = player_index == 0;
  bool sim_finish = false;
  bool lamc_enabled = false;
  LamcArgs lamc_args = p1 ? config->p1_lamc_args : config->p2_lamc_args;
  RlamcArgs rlamc_args;
  if (!contribute_read_bool(player, CONTRIBUTE_KEY_SIM_FINISH, "", &sim_finish,
                            error_stack) ||
      !contribute_read_lamc(json_object_get(player, CONTRIBUTE_KEY_LAMC),
                            &lamc_enabled, &lamc_args, error_stack) ||
      !contribute_read_rlamc(json_object_get(player, CONTRIBUTE_KEY_RLAMC),
                             &rlamc_args, error_stack)) {
    return;
  }
  *(p1 ? &config->p1_sim_finish : &config->p2_sim_finish) = sim_finish;
  *(p1 ? &config->p1_sim_lamc : &config->p2_sim_lamc) = lamc_enabled;
  *(p1 ? &config->p1_lamc_args : &config->p2_lamc_args) = lamc_args;
  *(p1 ? &config->p1_sim_rlamc : &config->p2_sim_rlamc) = rlamc_args;
}

// Applies a player's endgame and pre-endgame settings, on top of the reset's
// "off". See AutoplaySolverSettings.
static void config_contribute_apply_solver_settings(Config *config,
                                                    const JsonValue *player,
                                                    int player_index,
                                                    ErrorStack *error_stack) {
  AutoplaySolverSettings *settings = &config->solver_settings[player_index];
  const int64_t plies =
      json_get_int(player, CONTRIBUTE_KEY_ENDGAME_PLIES, error_stack);
  const int64_t max_bag =
      json_get_int(player, CONTRIBUTE_KEY_PEG_MAX_BAG, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  if (plies < 0 || plies > MAX_VARIANT_LENGTH) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
        get_formatted_string("server sent an invalid endgame_plies: %lld",
                             (long long)plies));
    return;
  }
  if (max_bag < 0 || max_bag > PEG_MAX_BAG) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
        get_formatted_string("server sent an invalid peg_max_bag: %lld",
                             (long long)max_bag));
    return;
  }
  // PEG scores its emptier scenarios with endgame solves, so a player that
  // does not solve endgames cannot run it.
  if (max_bag > 0 && plies == 0) {
    error_stack_push(error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
                     string_duplicate("server sent a player that runs the "
                                      "pre-endgame without solving endgames"));
    return;
  }
  settings->endgame_plies = (int)plies;
  settings->peg_max_bag = (int)max_bag;
  const int num_peg_keys =
      sizeof(contribute_peg_keys) / sizeof(contribute_peg_keys[0]);
  const int num_nested_keys = sizeof(contribute_peg_nested_keys) /
                              sizeof(contribute_peg_nested_keys[0]);
  if (max_bag == 0) {
    contribute_refuse_keys(player, contribute_peg_keys, num_peg_keys,
                           "player that does not run the pre-endgame",
                           error_stack);
    if (error_stack_is_empty(error_stack)) {
      contribute_refuse_keys(
          player, contribute_peg_nested_keys, num_nested_keys,
          "player that does not run the pre-endgame", error_stack);
    }
    return;
  }
  if (!contribute_require_keys(player, contribute_peg_keys, num_peg_keys,
                               "pre-endgame player", error_stack)) {
    return;
  }
  settings->peg_num_stages = contribute_get_int_array(
      player, CONTRIBUTE_KEY_PEG_STAGE_TOP_K, 2, AUTOPLAY_SOLVER_MAX_PEG_STAGES,
      false, settings->peg_stage_top_k, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  const int64_t stride =
      json_get_int(player, CONTRIBUTE_KEY_PEG_SCENARIO_STRIDE, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  if (stride < 1 || stride > INT_MAX) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
        get_formatted_string("server sent an invalid peg_scenario_stride: %lld",
                             (long long)stride));
    return;
  }
  settings->peg_scenario_stride = (int)stride;
  const char *opp_model =
      json_get_string_or_null(player, CONTRIBUTE_KEY_PEG_OPP_MODEL);
  if (strings_equal(opp_model, CONTRIBUTE_PEG_OPP_MODEL_RATIONAL)) {
    settings->peg_pessimistic = false;
  } else if (strings_equal(opp_model, CONTRIBUTE_PEG_OPP_MODEL_PESSIMISTIC)) {
    settings->peg_pessimistic = true;
  } else {
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
        get_formatted_string("server sent an invalid peg_opp_model: %s",
                             opp_model ? opp_model : "(not a string)"));
    return;
  }
  settings->peg_nested =
      json_get_bool_or(player, CONTRIBUTE_KEY_PEG_NESTED, false);
  if (!settings->peg_nested) {
    contribute_refuse_keys(player, contribute_peg_nested_keys, num_nested_keys,
                           "player without nested lookahead", error_stack);
    return;
  }
  if (!contribute_require_keys(player, contribute_peg_nested_keys,
                               num_nested_keys, "nested pre-endgame player",
                               error_stack)) {
    return;
  }
  settings->peg_nested_num_cand_caps =
      contribute_get_int_array(player, CONTRIBUTE_KEY_PEG_NESTED_CAND_CAPS, 1,
                               AUTOPLAY_SOLVER_MAX_NESTED_CAND_CAPS, false,
                               settings->peg_nested_cand_caps, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  const int64_t depth =
      json_get_int(player, CONTRIBUTE_KEY_PEG_NESTED_MAX_DEPTH, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  if (depth < 1 || depth > PEG_MAX_BAG) {
    error_stack_push(error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
                     get_formatted_string(
                         "server sent an invalid peg_nested_max_depth: %lld",
                         (long long)depth));
    return;
  }
  settings->peg_nested_max_depth = (int)depth;
  int strides[PEG_MAX_BAG];
  contribute_get_int_array(player, CONTRIBUTE_KEY_PEG_NESTED_STRIDES, 1,
                           PEG_MAX_BAG, true, strides, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  for (int bag = 1; bag <= PEG_MAX_BAG; bag++) {
    settings->peg_nested_strides[bag] = strides[bag - 1];
  }
}

static bool contribute_states(const JsonValue *object, const char *key) {
  const JsonValue *value = json_object_get(object, key);
  return value != NULL && !json_is_null(value);
}

// Applies a player's inference_steer, on top of the reset's "off", which is
// also what absent means. Each setting has the range of its -isteer option. A
// player that turns steering on has something to steer: it simulates, infers,
// and has inference temperatures.
static void config_contribute_apply_inference_steer(Config *config,
                                                    const JsonValue *player,
                                                    int player_index,
                                                    ErrorStack *error_stack) {
  if (!contribute_states(player, CONTRIBUTE_KEY_INFERENCE_STEER)) {
    return;
  }
  const JsonValue *steer =
      json_object_get(player, CONTRIBUTE_KEY_INFERENCE_STEER);
  static const char *const keys[] = {
      CONTRIBUTE_KEY_ENABLED,
      CONTRIBUTE_KEY_STEER_RACKS,
      CONTRIBUTE_KEY_STEER_ROLLOUTS,
      CONTRIBUTE_KEY_STEER_MAX_BAG,
  };
  static const char *const prefix = CONTRIBUTE_KEY_INFERENCE_STEER ".";
  ConfigInferenceSteer settings = {0};
  if (!contribute_read_enabled(steer, CONTRIBUTE_KEY_INFERENCE_STEER,
                               &settings.enabled, error_stack) ||
      !settings.enabled) {
    return;
  }
  if (!contribute_exact_keys(steer, keys, sizeof(keys) / sizeof(keys[0]),
                             CONTRIBUTE_KEY_INFERENCE_STEER, error_stack) ||
      !contribute_read_int(steer, CONTRIBUTE_KEY_STEER_RACKS, prefix,
                           INFERENCE_STEER_MIN_RACKS, INFERENCE_STEER_MAX_RACKS,
                           &settings.racks, error_stack) ||
      !contribute_read_int(steer, CONTRIBUTE_KEY_STEER_ROLLOUTS, prefix, 1,
                           INFERENCE_STEER_MAX_ROLLOUTS, &settings.rollouts,
                           error_stack) ||
      !contribute_read_int(steer, CONTRIBUTE_KEY_STEER_MAX_BAG, prefix, 1,
                           INFERENCE_STEER_MAX_MAX_BAG, &settings.max_bag,
                           error_stack)) {
    return;
  }
  const bool p1 = player_index == 0;
  if ((p1 ? config->p1_sim_plies : config->p2_sim_plies) == 0 ||
      !(p1 ? config->p1_sim_with_inference : config->p2_sim_with_inference) ||
      !contribute_states(player, CONTRIBUTE_KEY_INFERENCE_TEMPERATURES)) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
        string_duplicate("server sent a player that steers its inferences but "
                         "has none with temperatures to steer"));
    return;
  }
  config->player_inference_steer[player_index] = settings;
}

// Reads whether a player states play_chooser into *uses_play_chooser, and
// checks that it states what such a player must and nothing PlayChooser would
// ignore: a server that sends more thinks it does something. Returns false,
// with an error pushed, if not.
static bool contribute_read_play_chooser(const JsonValue *player,
                                         bool *uses_play_chooser,
                                         ErrorStack *error_stack) {
  static const char *const what = "PlayChooser player";
  *uses_play_chooser = contribute_states(player, CONTRIBUTE_KEY_PLAY_CHOOSER);
  const bool simulates =
      json_get_int_or(player, CONTRIBUTE_KEY_NUM_PLIES, 0) > 0;
  if (!*uses_play_chooser) {
    // What a server that does not know play_chooser sends for a player that has
    // it. Played as it reads, it would be a static player.
    if (!simulates && contribute_states(player, CONTRIBUTE_KEY_WIN_PCT_MODEL)) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
          string_duplicate("server sent a player with a win% model that "
                           "neither simulates nor uses PlayChooser"));
      return false;
    }
    return true;
  }
  const JsonValue *play_chooser =
      json_object_get(player, CONTRIBUTE_KEY_PLAY_CHOOSER);
  if (!json_is_object(play_chooser)) {
    contribute_push_invalid("", CONTRIBUTE_KEY_PLAY_CHOOSER, error_stack);
    return false;
  }
  const int size = json_object_size(play_chooser);
  for (int member_idx = 0; member_idx < size; member_idx++) {
    const char *key = json_object_key_at(play_chooser, member_idx);
    if (!strings_equal(key, CONTRIBUTE_KEY_BOOK)) {
      error_stack_push(error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
                       get_formatted_string(
                           "server sent a %s with an unknown %s", what, key));
      return false;
    }
  }
  if (json_object_get(play_chooser, CONTRIBUTE_KEY_BOOK) == NULL) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
        get_formatted_string("server sent a %s that does not say which book",
                             what));
    return false;
  }
  if (simulates ||
      json_get_int_or(player, CONTRIBUTE_KEY_ENDGAME_PLIES, 0) != 0 ||
      json_get_int_or(player, CONTRIBUTE_KEY_PEG_MAX_BAG, 0) != 0) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
        get_formatted_string("server sent a %s with plies or solving of its "
                             "own",
                             what));
    return false;
  }
  return contribute_require_keys(
             player, contribute_required_chooser_keys,
             sizeof(contribute_required_chooser_keys) /
                 sizeof(contribute_required_chooser_keys[0]),
             what, error_stack) &&
         contribute_refuse_keys(player, contribute_refused_chooser_keys,
                                sizeof(contribute_refused_chooser_keys) /
                                    sizeof(contribute_refused_chooser_keys[0]),
                                what, error_stack);
}

// Applies one player's settings from a task request's "player1"/"player2"/
// "player" object, on top of config_contribute_reset_player_settings. Every
// setting that can change a result must be stated (see
// contribute_required_player_keys); the reset still runs first, so a setting a
// request leaves out is never inherited.
void config_contribute_apply_player_settings(Config *config,
                                             const JsonValue *player,
                                             int player_index,
                                             ErrorStack *error_stack) {
  uint64_t *max_iterations = player_index == 0 ? &config->p1_max_iterations
                                               : &config->p2_max_iterations;
  int *sim_plies =
      player_index == 0 ? &config->p1_sim_plies : &config->p2_sim_plies;
  int *num_plays =
      player_index == 0 ? &config->p1_num_plays : &config->p2_num_plays;
  double *stop_cond_pct =
      player_index == 0 ? &config->p1_stop_cond_pct : &config->p2_stop_cond_pct;
  bool *sim_with_inference = player_index == 0 ? &config->p1_sim_with_inference
                                               : &config->p2_sim_with_inference;
  double *time_limit_seconds = player_index == 0
                                   ? &config->p1_time_limit_seconds
                                   : &config->p2_time_limit_seconds;
  uint64_t *movegen_budget = player_index == 0 ? &config->p1_movegen_budget
                                               : &config->p2_movegen_budget;
  uint64_t *min_play_iterations = player_index == 0
                                      ? &config->p1_min_play_iterations
                                      : &config->p2_min_play_iterations;
  bai_threshold_t *threshold =
      player_index == 0 ? &config->p1_threshold : &config->p2_threshold;
  bai_sampling_rule_t *sampling_rule =
      player_index == 0 ? &config->p1_sampling_rule : &config->p2_sampling_rule;
  Equity *eq_margin_inference = player_index == 0
                                    ? &config->p1_eq_margin_inference
                                    : &config->p2_eq_margin_inference;
  double *utility_w_winpct = player_index == 0 ? &config->p1_utility_w_winpct
                                               : &config->p2_utility_w_winpct;
  double *utility_w_spread = player_index == 0 ? &config->p1_utility_w_spread
                                               : &config->p2_utility_w_spread;
  double *utility_spread_scale = player_index == 0
                                     ? &config->p1_utility_spread_scale
                                     : &config->p2_utility_spread_scale;

  config_contribute_reset_player_settings(config, player_index, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  if (!contribute_require_keys(player, contribute_required_player_keys,
                               sizeof(contribute_required_player_keys) /
                                   sizeof(contribute_required_player_keys[0]),
                               "player", error_stack)) {
    return;
  }
  if (json_get_int_or(player, CONTRIBUTE_KEY_NUM_PLIES, 0) > 0 &&
      !contribute_require_keys(player, contribute_required_simmer_keys,
                               sizeof(contribute_required_simmer_keys) /
                                   sizeof(contribute_required_simmer_keys[0]),
                               "simulating player", error_stack)) {
    return;
  }
  bool uses_play_chooser = false;
  if (!contribute_read_play_chooser(player, &uses_play_chooser, error_stack)) {
    return;
  }
  if (uses_play_chooser) {
    // No clock: the movegen budget alone limits each move.
    *(player_index == 0 ? &config->p1_play_chooser_time_ms
                        : &config->p2_play_chooser_time_ms) = 0.0;
  }

  const char *recorder =
      json_get_string_or_null(player, CONTRIBUTE_KEY_RECORDER_TYPE);
  if (recorder) {
    config_load_record_type(config, recorder, player_index, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }
  const char *sort =
      json_get_string_or_null(player, CONTRIBUTE_KEY_SORT_STRATEGY);
  if (sort) {
    config_load_sort_type(config, sort, player_index, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }

  const JsonValue *iterations =
      json_object_get(player, CONTRIBUTE_KEY_MAX_ITERATIONS);
  if (iterations && !json_is_null(iterations)) {
    const int64_t value =
        json_get_int64_or(player, CONTRIBUTE_KEY_MAX_ITERATIONS, 0);
    if (value < 1) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
          get_formatted_string("server sent an invalid max_iterations: %lld",
                               (long long)value));
      return;
    }
    *max_iterations = (uint64_t)value;
  }
  // A player simulates exactly when this is above zero: autoplay decides
  // per player on sim_args->num_plies, so a null here is a static player.
  const JsonValue *plies = json_object_get(player, CONTRIBUTE_KEY_NUM_PLIES);
  if (plies && !json_is_null(plies)) {
    const int64_t value =
        json_get_int64_or(player, CONTRIBUTE_KEY_NUM_PLIES, -1);
    if (value < 0 || value > MAX_PLIES) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
          get_formatted_string("server sent an invalid num_plies: %lld",
                               (long long)value));
      return;
    }
    *sim_plies = (int)value;
  }
  const JsonValue *plays = json_object_get(player, CONTRIBUTE_KEY_NUM_PLAYS);
  if (plays && !json_is_null(plays)) {
    const int64_t value =
        json_get_int64_or(player, CONTRIBUTE_KEY_NUM_PLAYS, 0);
    if (value < 1) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
          get_formatted_string("server sent an invalid num_plays: %lld",
                               (long long)value));
      return;
    }
    *num_plays = (int)value;
  }
  const JsonValue *stopping =
      json_object_get(player, CONTRIBUTE_KEY_STOPPING_PCT);
  if (stopping && !json_is_null(stopping)) {
    const double value =
        json_get_double_or(player, CONTRIBUTE_KEY_STOPPING_PCT, 0.0);
    if (!isfinite(value) || value <= 0 || value >= 100) {
      error_stack_push(error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
                       get_formatted_string(
                           "server sent an invalid stopping_pct: %f", value));
      return;
    }
    *stop_cond_pct = value;
  }
  const JsonValue *inference =
      json_object_get(player, CONTRIBUTE_KEY_USE_INFERENCE);
  if (inference && !json_is_null(inference)) {
    *sim_with_inference =
        json_get_bool_or(player, CONTRIBUTE_KEY_USE_INFERENCE, false);
  }
  const JsonValue *time_limit =
      json_object_get(player, CONTRIBUTE_KEY_TIME_LIMIT_SECS);
  if (time_limit && !json_is_null(time_limit)) {
    const double value =
        json_get_double_or(player, CONTRIBUTE_KEY_TIME_LIMIT_SECS, 0.0);
    if (!isfinite(value) || value < 0 || value > 1e9) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
          get_formatted_string("server sent an invalid time_limit_secs: %f",
                               value));
      return;
    }
    *time_limit_seconds = value;
  }
  // The movegen budget is stated by every player, null for none: absent, the
  // server and this build disagree about what a player is, and a budget the
  // job asked for would silently not apply.
  const JsonValue *budget =
      json_object_get(player, CONTRIBUTE_KEY_MOVEGENS_PER_MOVE);
  if (!budget) {
    error_stack_push(error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
                     get_formatted_string("server sent a player without %s",
                                          CONTRIBUTE_KEY_MOVEGENS_PER_MOVE));
    return;
  }
  if (!json_is_null(budget)) {
    const int64_t value =
        json_get_int(player, CONTRIBUTE_KEY_MOVEGENS_PER_MOVE, error_stack);
    if (!error_stack_is_empty(error_stack) || value < 1) {
      error_stack_reset(error_stack);
      error_stack_push(error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
                       get_formatted_string("server sent an invalid %s",
                                            CONTRIBUTE_KEY_MOVEGENS_PER_MOVE));
      return;
    }
    *movegen_budget = (uint64_t)value;
  }

  const JsonValue *min_iterations =
      json_object_get(player, CONTRIBUTE_KEY_MIN_PLAY_ITERATIONS);
  if (min_iterations && !json_is_null(min_iterations)) {
    const int64_t value =
        json_get_int64_or(player, CONTRIBUTE_KEY_MIN_PLAY_ITERATIONS, 0);
    if (value < 0) {
      error_stack_push(error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
                       get_formatted_string(
                           "server sent an invalid min_play_iterations: %lld",
                           (long long)value));
      return;
    }
    *min_play_iterations = (uint64_t)value;
  }

  const char *threshold_str =
      json_get_string_or_null(player, CONTRIBUTE_KEY_THRESHOLD);
  if (threshold_str) {
    config_contribute_parse_threshold(threshold_str, threshold, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }

  const char *sampling_rule_str =
      json_get_string_or_null(player, CONTRIBUTE_KEY_SAMPLING_RULE);
  if (sampling_rule_str) {
    config_contribute_parse_sampling_rule(sampling_rule_str, sampling_rule,
                                          error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }

  const JsonValue *inference_margin =
      json_object_get(player, CONTRIBUTE_KEY_INFERENCE_MARGIN);
  if (inference_margin && !json_is_null(inference_margin)) {
    const double value =
        json_get_double_or(player, CONTRIBUTE_KEY_INFERENCE_MARGIN, 0.0);
    if (!isfinite(value) || value < 0 || value > EQUITY_MAX_DOUBLE) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
          get_formatted_string("server sent an invalid inference_margin: %f",
                               value));
      return;
    }
    *eq_margin_inference = double_to_equity(value);
  }

  const JsonValue *uwin =
      json_object_get(player, CONTRIBUTE_KEY_UTILITY_W_WINPCT);
  if (uwin && !json_is_null(uwin)) {
    *utility_w_winpct =
        json_get_double_or(player, CONTRIBUTE_KEY_UTILITY_W_WINPCT, 1.0);
  }
  const JsonValue *uspread =
      json_object_get(player, CONTRIBUTE_KEY_UTILITY_W_SPREAD);
  if (uspread && !json_is_null(uspread)) {
    *utility_w_spread =
        json_get_double_or(player, CONTRIBUTE_KEY_UTILITY_W_SPREAD, 0.0);
  }
  const JsonValue *uspread_scale =
      json_object_get(player, CONTRIBUTE_KEY_UTILITY_SPREAD_SCALE);
  if (uspread_scale && !json_is_null(uspread_scale)) {
    *utility_spread_scale =
        json_get_double_or(player, CONTRIBUTE_KEY_UTILITY_SPREAD_SCALE, 1.0);
  }

  if (*sim_plies > 0) {
    config_contribute_apply_rollout_search(config, player, player_index,
                                           error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }

  config_contribute_apply_inference_steer(config, player, player_index,
                                          error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_contribute_apply_solver_settings(config, player, player_index,
                                          error_stack);
}

// Resets the run-wide settings to MAGPIE's own defaults, for the same reason
// config_contribute_reset_player_settings resets the per-player ones: nothing
// a task computes may depend on the contributor's settings.txt, a command run
// before contribute, or an earlier task. The bingo bonus and the cutoff are
// then overwritten by what the request states
// (config_contribute_apply_run_settings); the rest have no field in birdtest's
// request, and each still changes what a task computes when left over:
//
// - the bingo bonus is part of every play's score, so it moves every game's
//   result and every move's equity;
// - the movegen margin decides which plays an 'equity' recorder keeps;
// - the cutoff decides when a simulation ranks plays that nearly always win, or
//   lose, by their equity;
// - intra-game parallelism hands a simming player's simulations every thread
//   rather than one, which changes what a sampled simulation plays (a games
//   or game_pairs request states its mode, applied after this by
//   config_contribute_apply_threading_mode);
// - small plays are the endgame's move list shape, not a ranked list;
// - the rollout finish, LAMC and RLAMC change what a simulation plays (the
//   opening-rack analysis states its player's, copied across by
//   config_contribute_use_player_settings_for_analysis);
// - autoplay's static opening changes every game's early moves (a games or
//   game_pairs request states it, applied after this by
//   config_contribute_apply_autoplay_static_bag).
//
// print_interval and print_boards are cosmetic, but a leftover one prints
// simulation progress, or every game's boards, into a contributor's terminal.
void config_contribute_reset_shared_settings(Config *config) {
  config->bingo_bonus = DEFAULT_BINGO_BONUS;
  config->eq_margin_movegen = int_to_equity(CONFIG_DEFAULT_EQ_MARGIN);
  config->cutoff = convert_user_cutoff_to_cutoff(CONFIG_DEFAULT_USER_CUTOFF);
  config->multi_threading_mode = MULTI_THREADING_MODE_PER_GAME_PARALLELISM;
  config->use_small_plays = false;
  config->use_heat_map = false;
  config->leavegen_max_games = 0;
  config->print_interval = 0;
  config->print_boards = false;
  // Read by the opening-rack analysis, which simulates with the run-wide
  // settings rather than a player's. Off for the reason
  // config_contribute_reset_player_settings gives.
  config->sim_margin_forecast = false;
  config->sim_bag_cycle = true;
  config->sim_census_rollout = false;
  config->sim_census_rollout_auto = false;
  // Off for the reason config_contribute_reset_player_settings gives, until
  // the opening-rack analysis copies its player's across
  // (config_contribute_use_player_settings_for_analysis); and autoplay's
  // static opening off until a games or game_pairs request's
  // autoplay_static_bag says otherwise
  // (config_contribute_apply_autoplay_static_bag).
  config->sim_finish = false;
  config->sim_lamc = false;
  config_lamc_args_set_defaults(&config->lamc_args);
  rlamc_args_set_defaults(&config->sim_rlamc);
  config->autoplay_static_bag = 0;
  // Inference carry-over is on by default in MAGPIE, and no request states
  // it: every birdtest job so far was played by builds without it, so a build
  // that carried over would play the same task differently from the rest of
  // the fleet. Off until birdtest states it.
  config->inference_carry = false;
  // Nor does any request state the belief networks, which would infer the
  // rest of the fleet's tasks differently.
  config->inference_belief = false;
  config->inference_belief_auto = false;
  // As is the steering of the run-wide inferences. A player's own is its
  // inference_steer (config_contribute_apply_inference_steer).
  config->inference_steer = false;
  // And what the run-wide ones make of the doubling cube.
  config->inference_cube_trust = CONFIG_DEFAULT_INFERENCE_CUBE_TRUST;
}

// Applies the run-wide settings a task request states, on top of
// config_contribute_reset_shared_settings. Every job type states the bingo
// bonus, since it is part of every play's score; the job types that can
// simulate state the cutoff as well. Both are required, for the reason
// contribute_required_player_keys gives.
void config_contribute_apply_run_settings(Config *config,
                                          const JsonValue *request,
                                          bool states_cutoff,
                                          ErrorStack *error_stack) {
  const int64_t bingo_bonus =
      json_get_int(request, CONTRIBUTE_KEY_BINGO_BONUS, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  if (bingo_bonus < INT_MIN || bingo_bonus > INT_MAX) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
        get_formatted_string("server sent an invalid bingo_bonus: %lld",
                             (long long)bingo_bonus));
    return;
  }
  config->bingo_bonus = (int)bingo_bonus;
  if (!states_cutoff) {
    return;
  }
  const double user_cutoff =
      json_get_double(request, CONTRIBUTE_KEY_SIM_CUTOFF, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  // The same range the -cutoff argument accepts.
  if (!isfinite(user_cutoff) || user_cutoff < 0 || user_cutoff > 100) {
    error_stack_push(error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
                     get_formatted_string(
                         "server sent an invalid sim_cutoff: %f", user_cutoff));
    return;
  }
  config->cutoff = convert_user_cutoff_to_cutoff(user_cutoff);
}

// Applies a games or game_pairs request's autoplay_static_bag (-apstaticbag),
// on top of the 0 config_contribute_reset_shared_settings sets. Required, in
// the range -apstaticbag accepts.
void config_contribute_apply_autoplay_static_bag(Config *config,
                                                 const JsonValue *request,
                                                 ErrorStack *error_stack) {
  static const char *const keys[] = {CONTRIBUTE_KEY_AUTOPLAY_STATIC_BAG};
  int static_bag = 0;
  if (!contribute_require_keys(request, keys, 1, "games request",
                               error_stack) ||
      !contribute_read_int(request, CONTRIBUTE_KEY_AUTOPLAY_STATIC_BAG, "", 0,
                           CONFIG_MAX_AUTOPLAY_STATIC_BAG, &static_bag,
                           error_stack)) {
    return;
  }
  config->autoplay_static_bag = static_bag;
}

// Reads the opening book a games or game_pairs player names into *name, or NULL
// for none: `opening_book`, or the `book` of its play_chooser, which is then
// *optional. Returns false, with an error pushed, for a name that is no name.
static bool contribute_read_book(const JsonValue *player, const char **name,
                                 bool *optional, ErrorStack *error_stack) {
  *name = NULL;
  *optional = contribute_states(player, CONTRIBUTE_KEY_PLAY_CHOOSER);
  const JsonValue *object =
      *optional ? json_object_get(player, CONTRIBUTE_KEY_PLAY_CHOOSER) : player;
  const char *key =
      *optional ? CONTRIBUTE_KEY_BOOK : CONTRIBUTE_KEY_OPENING_BOOK;
  if (!contribute_states(object, key)) {
    return true;
  }
  *name = json_get_string_or_null(object, key);
  if (!*name || !data_filepaths_is_safe_name(*name)) {
    contribute_push_invalid(*optional ? CONTRIBUTE_KEY_PLAY_CHOOSER "." : "",
                            key, error_stack);
    return false;
  }
  return true;
}

// Applies a games or game_pairs request's opening books, after both players'
// resets, each of which unloads the book and turns its player's off. Each
// player may name the book it opens each game with. MAGPIE loads one book, so
// two players with a book name the same one. Whether it was made for the
// task's game is checked when autoplay starts.
//
// The book of a player's `opening_book` must have its bytes pinned by the claim
// (expected_data, role "book"), which were checked before the task started: a
// book it does not pin is one nothing checked, and the task is refused.
//
// PlayChooser's book is one it plays from if this contributor has it, and
// nothing pins it: a book is too large to ask of everyone or to send. Without
// it, or with one that cannot be read, PlayChooser simulates its first move.
void config_contribute_apply_opening_books(Config *config,
                                           const JsonValue *player1,
                                           const JsonValue *player2,
                                           ContributeState *state,
                                           ErrorStack *error_stack) {
  const JsonValue *players[2] = {player1, player2};
  bool use_book[2] = {false, false};
  const char *name = NULL;
  bool all_optional = true;
  for (int player_index = 0; player_index < 2; player_index++) {
    const char *book = NULL;
    bool optional = false;
    if (!contribute_read_book(players[player_index], &book, &optional,
                              error_stack)) {
      return;
    }
    if (optional) {
      // Off for a PlayChooser without a book, which would otherwise play from
      // the other player's.
      config->play_chooser_settings[player_index]
          .values[PLAY_CHOOSER_SETTING_PC_BOOK] =
          book ? PLAY_CHOOSER_SWITCH_TRUE : PLAY_CHOOSER_SWITCH_FALSE;
    }
    if (!book) {
      continue;
    }
    if (name && !strings_equal(name, book)) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
          get_formatted_string("server sent players with two opening books, "
                               "%.40s and %.40s, and MAGPIE plays one",
                               name, book));
      return;
    }
    if (!optional && !contribute_expects_file(state, "book", book)) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
          get_formatted_string("server sent the opening book %.40s without "
                               "pinning its bytes in expected_data",
                               book));
      return;
    }
    name = book;
    use_book[player_index] = !optional;
    all_optional = all_optional && optional;
  }
  if (name) {
    ErrorStack *book_errors = error_stack_create();
    OpeningBook *book = opening_book_create(
        config->data_paths, name, all_optional ? book_errors : error_stack);
    error_stack_destroy(book_errors);
    if (book) {
      config_unload_opening_book(config);
      config->opening_book = book;
    } else if (all_optional) {
      char *key = get_formatted_string("book|%s", name);
      if (contribute_first_mention(state, key)) {
        thread_control_print_formatted(
            config->thread_control,
            "PlayChooser will simulate its first moves: the opening book %s is "
            "not installed ('magpie data fetch book %s' installs it)\n",
            name, name);
      }
      free(key);
    } else {
      return;
    }
  }
  config->p1_use_book = use_book[0];
  config->p2_use_book = use_book[1];
}

// A games or game_pairs task's multi-threading mode, from its request's
// threading_mode: "igp" (one game at a time, every thread on its
// simulations) when absent -- birdtest's default, though not the CLI's -- or
// "pgp" (a game per thread). It only matters when a player simulates or uses
// the play chooser: autoplay plays static and solving players a game per thread
// either way, so their games are the same under both. The other job types keep
// the pgp that config_contribute_reset_shared_settings sets; none of them reads
// it.
void config_contribute_apply_threading_mode(Config *config,
                                            const JsonValue *request,
                                            ErrorStack *error_stack) {
  const JsonValue *stated =
      json_object_get(request, CONTRIBUTE_KEY_THREADING_MODE);
  if (!stated || json_is_null(stated)) {
    config->multi_threading_mode = MULTI_THREADING_MODE_INTRA_GAME_PARALLELISM;
    return;
  }
  const char *mode =
      json_get_string_or_null(request, CONTRIBUTE_KEY_THREADING_MODE);
  if (mode &&
      strings_equal(mode, MULTI_THREADING_MODE_INTRA_GAME_PARALLELISM_STRING)) {
    config->multi_threading_mode = MULTI_THREADING_MODE_INTRA_GAME_PARALLELISM;
  } else if (mode &&
             strings_equal(mode,
                           MULTI_THREADING_MODE_PER_GAME_PARALLELISM_STRING)) {
    config->multi_threading_mode = MULTI_THREADING_MODE_PER_GAME_PARALLELISM;
  } else {
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
        get_formatted_string("server sent an unknown threading_mode: %.40s",
                             mode ? mode : "(not a string)"));
  }
}

// impl_move_gen and impl_sim are the entry points the CLI's generate and
// simulate commands use, and they read the run-wide settings (-plies,
// -numplays, -iterations, ...) rather than a player's. Autoplay is the only
// caller that reads per-player ones. So the opening-rack executor, which
// applies its player to the per-player settings like every executor does, was
// analysing every rack with the contributor's run-wide settings instead: a job
// asking for a 4-ply simmer ran whatever plies the worker's own MAGPIE had.
// This copies the player's settings across before the analysis.
void config_contribute_use_player_settings_for_analysis(Config *config,
                                                        int player_index) {
  const bool p1 = player_index == 0;
  config->plies = p1 ? config->p1_sim_plies : config->p2_sim_plies;
  config->num_plays = p1 ? config->p1_num_plays : config->p2_num_plays;
  config->max_iterations =
      p1 ? config->p1_max_iterations : config->p2_max_iterations;
  config->min_play_iterations =
      p1 ? config->p1_min_play_iterations : config->p2_min_play_iterations;
  config->stop_cond_pct =
      p1 ? config->p1_stop_cond_pct : config->p2_stop_cond_pct;
  config->time_limit_seconds =
      p1 ? config->p1_time_limit_seconds : config->p2_time_limit_seconds;
  config->movegen_budget =
      p1 ? config->p1_movegen_budget : config->p2_movegen_budget;
  config->threshold = p1 ? config->p1_threshold : config->p2_threshold;
  config->prune_options = config->player_prune_options[player_index];
  config->sampling_rule =
      p1 ? config->p1_sampling_rule : config->p2_sampling_rule;
  config->eq_margin_inference =
      p1 ? config->p1_eq_margin_inference : config->p2_eq_margin_inference;
  config->utility_w_winpct =
      p1 ? config->p1_utility_w_winpct : config->p2_utility_w_winpct;
  config->utility_w_spread =
      p1 ? config->p1_utility_w_spread : config->p2_utility_w_spread;
  config->utility_spread_scale =
      p1 ? config->p1_utility_spread_scale : config->p2_utility_spread_scale;
  config->sim_finish = p1 ? config->p1_sim_finish : config->p2_sim_finish;
  config->sim_lamc = p1 ? config->p1_sim_lamc : config->p2_sim_lamc;
  config->lamc_args = p1 ? config->p1_lamc_args : config->p2_lamc_args;
  config->sim_rlamc = p1 ? config->p1_sim_rlamc : config->p2_sim_rlamc;
  // The player states its per-play minimum and time limit, so RLAMC's own
  // defaults for unset ones do not replace them here either
  // (config_contribute_reset_player_settings).
  config->min_play_iterations_set = true;
  config->time_limit_set = true;
  // An opening rack has no previous play, so there is nothing to infer from.
  // Left on, impl_sim infers from config->game_history -- which is not reset
  // by the executor, and holds whatever game the contributor last loaded.
  config->sim_with_inference = false;
}

// The object of whichever player states `key`, preferring player 1: used for
// the settings MAGPIE has one value of for the whole run. birdtest only
// accepts a job whose two players agree on them where both state one, and a
// static player states no win% model at all -- so reading player 1's alone
// loaded no model for a static player 1 facing a simming player 2, and the run
// used whatever model an earlier task had left loaded.
static const JsonValue *contribute_stated_by_either(const JsonValue *player1,
                                                    const JsonValue *player2,
                                                    const char *key) {
  const JsonValue *value = json_object_get(player1, key);
  if (value && !json_is_null(value)) {
    return player1;
  }
  value = json_object_get(player2, key);
  return value && !json_is_null(value) ? player2 : player1;
}

// Applies a player's movegen_margin, on top of the default the shared reset
// put back.
static void config_contribute_apply_movegen_margin(Config *config,
                                                   const JsonValue *player,
                                                   ErrorStack *error_stack) {
  const JsonValue *movegen_margin =
      json_object_get(player, CONTRIBUTE_KEY_MOVEGEN_MARGIN);
  if (!movegen_margin || json_is_null(movegen_margin)) {
    return;
  }
  const double value =
      json_get_double_or(player, CONTRIBUTE_KEY_MOVEGEN_MARGIN, 0.0);
  if (!isfinite(value) || value < 0 || value > EQUITY_MAX_DOUBLE) {
    error_stack_push(error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
                     get_formatted_string(
                         "server sent an invalid movegen_margin: %f", value));
    return;
  }
  config->eq_margin_movegen = double_to_equity(value);
}

static char *config_contribute_games(Config *config, const JsonValue *request,
                                     bool game_pairs, int threads,
                                     ContributeState *state,
                                     ErrorStack *error_stack) {
  const char *lexicon = NULL;
  const char *variant = NULL;
  const char *letter_distribution = NULL;
  const char *board_layout = NULL;
  if (!config_contribute_validate_common(request, &lexicon, &variant,
                                         &letter_distribution, &board_layout,
                                         error_stack)) {
    return NULL;
  }

  const uint64_t seed =
      json_get_uint64_string(request, CONTRIBUTE_KEY_SEED, error_stack);
  const int64_t num_games =
      json_get_int(request, CONTRIBUTE_KEY_NUM_GAMES, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }
  if (num_games <= 0) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
        get_formatted_string("server asked for a non-positive batch size: %lld",
                             (long long)num_games));
    return NULL;
  }

  const JsonValue *player1 = json_object_get(request, CONTRIBUTE_KEY_PLAYER1);
  const JsonValue *player2 = json_object_get(request, CONTRIBUTE_KEY_PLAYER2);
  const char *p1_lexicon =
      json_get_string_or_null(player1, CONTRIBUTE_KEY_PLAYER_LEXICON);
  const char *p2_lexicon =
      json_get_string_or_null(player2, CONTRIBUTE_KEY_PLAYER_LEXICON);

  // Each player's use_wordmap applies to the lexicon that player actually
  // plays with, which is its own p*_lexicon when it has one and the job's
  // shared lexicon otherwise -- so two players on the same lexicon only need
  // it built once, and a player that did not ask for one never triggers a
  // build. It is used if this machine has room for it, and skipped
  // otherwise.
  const char *shared_lexicon = contribute_shared_lexicon(lexicon, p1_lexicon);
  ContributeTablePlayer table_players[2] = {
      contribute_table_player(player1,
                              p1_lexicon ? p1_lexicon : shared_lexicon),
      contribute_table_player(player2,
                              p2_lexicon ? p2_lexicon : shared_lexicon),
  };
  config_contribute_prepare_tables(config, state, table_players, 2,
                                   letter_distribution, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }

  config_contribute_load_lexicon_and_variant(
      config, shared_lexicon, variant, letter_distribution, board_layout,
      p1_lexicon, p2_lexicon,
      json_get_string_or_null(player1, CONTRIBUTE_KEY_LEAVES),
      json_get_string_or_null(player2, CONTRIBUTE_KEY_LEAVES),
      table_players[0].use_wordmap, table_players[1].use_wordmap, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }
  config_contribute_load_player_tables(config, player1, player2, state,
                                       error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }

  config->seed = seed;
  config->num_threads = threads;
  config->human_readable = false;
  config->print_on_finish = false;
  config->use_game_pairs = game_pairs;
  config_contribute_apply_player_settings(config, player1, 0, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }
  config_contribute_apply_player_settings(config, player2, 1, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }

  // Shared (not per-player) MAGPIE options that still affect play. birdtest
  // validates that two players stating one agree before a job is even
  // created, since MAGPIE has one value for the whole run; each is read from
  // whichever player states it, because a static player states no win% model.
  // The movegen margin is not among them: autoplay generates every move with
  // a margin of 0 and its own record type (get_top_move_for_player_on_turn,
  // get_top_simming_move), so a player's movegen_margin and recorder_type
  // are read only by an opening-rack static analysis, and are not applied
  // here.
  config_contribute_reset_shared_settings(config);
  config_contribute_apply_run_settings(config, request, /*states_cutoff=*/true,
                                       error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }
  config_contribute_apply_threading_mode(config, request, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }
  const bool uses_play_chooser = config->p1_play_chooser_time_ms >= 0.0 ||
                                 config->p2_play_chooser_time_ms >= 0.0;
  if (uses_play_chooser && config->multi_threading_mode !=
                               MULTI_THREADING_MODE_INTRA_GAME_PARALLELISM) {
    // A game per thread would hold two PlayChoosers per thread, each with
    // tables of its own.
    error_stack_push(error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
                     get_formatted_string(
                         "server sent a PlayChooser player without %s %s",
                         CONTRIBUTE_KEY_THREADING_MODE,
                         MULTI_THREADING_MODE_INTRA_GAME_PARALLELISM_STRING));
    return NULL;
  }
  config_contribute_apply_autoplay_static_bag(config, request, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }
  config_contribute_apply_opening_books(config, player1, player2, state,
                                        error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }
  const char *win_pct_model = json_get_string_or_null(
      contribute_stated_by_either(player1, player2,
                                  CONTRIBUTE_KEY_WIN_PCT_MODEL),
      CONTRIBUTE_KEY_WIN_PCT_MODEL);

  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot autoplay without lexicon"));
    return NULL;
  }
  if (config->p1_sim_plies > 0 || config->p2_sim_plies > 0 ||
      uses_play_chooser) {
    config_contribute_use_win_pct(config, win_pct_model, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return NULL;
    }
  }
  // A worker analyses a position on every turn regardless; the job decides
  // whether those analyses are kept rather than discarded.
  const bool capture_positions =
      json_get_bool_or(request, CONTRIBUTE_KEY_CAPTURE_POSITIONS, false);
  // How many ranked plays to report per position: each player's own
  // num_plays_recorded, which is not how many were simulated, for the
  // positions that player moved from.
  const JsonValue *capture_player =
      json_object_get(request, CONTRIBUTE_KEY_PLAYER1);
  config->max_num_display_plays =
      json_get_int_or(capture_player, CONTRIBUTE_KEY_NUM_PLAYS_RECORDED, 10);
  config->position_play_caps[0] = config->max_num_display_plays;
  config->position_play_caps[1] = json_get_int_or(
      json_object_get(request, CONTRIBUTE_KEY_PLAYER2),
      CONTRIBUTE_KEY_NUM_PLAYS_RECORDED, config->max_num_display_plays);
  // And how many plies to report, the other half of that pair.
  config->shplies =
      json_get_int_or(capture_player, CONTRIBUTE_KEY_NUM_PLIES_RECORDED,
                      CONFIG_DEFAULT_SHPLIES);
  // Or only each pair's first divergence. Refused where it means nothing
  // rather than ignored: a games task has no pairs to diverge, and a task that
  // captures nothing has nothing to narrow.
  const bool capture_first_divergence =
      json_get_bool_or(request, CONTRIBUTE_KEY_CAPTURE_FIRST_DIVERGENCE, false);
  if (capture_first_divergence && (!game_pairs || !capture_positions)) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
        string_duplicate("server asked for first divergences on a task that "
                         "is not a game_pairs task capturing positions"));
    return NULL;
  }
  const char *recorders = "games";
  if (capture_positions) {
    recorders = capture_first_divergence ? "games,divergentpositions"
                                         : "games,positions";
  }
  autoplay_results_set_options(config->autoplay_results, recorders,
                               error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }
  char *num_games_str = get_formatted_string("%lld", (long long)num_games);
  config_autoplay(config, config->autoplay_results, AUTOPLAY_TYPE_DEFAULT,
                  num_games_str, 0, /*forced_racks=*/NULL,
                  /*num_forced_racks=*/0, /*pat_gen_output_name=*/NULL,
                  error_stack);
  free(num_games_str);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }

  // The game recorder is always requested above, so this is a defensive
  // check rather than an expected failure.
  if (!(autoplay_results_get_options(config->autoplay_results) &
        autoplay_results_build_option(AUTOPLAY_RECORDER_TYPE_GAME))) {
    error_stack_push(error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
                     string_duplicate("autoplay produced no game results"));
    return NULL;
  }

  // The game recorder writes "all_games" and, for game pairs, "divergent_games"
  // (the subset whose two games did not play identically, where a paired run's
  // signal lives). The positions recorder, when the job asked for positions to
  // be captured, writes "positions" alongside it -- each recorder decides its
  // own shape, the same as autoplay_results_to_string.
  //
  // autoplay_results owns the string autoplay_results_get_json returns, but
  // the caller of this function frees what it gets back, so that string is
  // copied here rather than handed out directly.
  return string_duplicate(
      autoplay_results_get_json(config->autoplay_results, game_pairs));
}

// A candidate move as the server sends it, in the form a ranked play's "move"
// is reported (move_get_string), rewritten where the move parser reads it
// differently: an exchange is reported "(exch ABC)" and parsed "ex ABC". A
// placement ("8H HADJI", "H8 HADJI") and a pass read the same both ways.
// Returns a new string the caller frees.
static char *contribute_candidate_to_parsable(const char *candidate) {
  static const char exch_prefix[] = "(exch ";
  const size_t prefix_length = sizeof(exch_prefix) - 1;
  const size_t length = string_length(candidate);
  if (length > prefix_length + 1 &&
      strncmp(candidate, exch_prefix, prefix_length) == 0 &&
      candidate[length - 1] == ')') {
    return get_formatted_string("ex %.*s", (int)(length - prefix_length - 1),
                                candidate + prefix_length);
  }
  return string_duplicate(candidate);
}

// The rack's move list is the candidates the server sent, each validated
// against the empty board and the rack just drawn: a move the rack cannot
// make, a phony, or one listed twice is the server's error, refused rather
// than ranked. The list is not regenerated, so the simulation that follows
// ranks exactly these (up to the player's num_plays).
static bool contribute_load_candidates(Config *config, const char *rack_str,
                                       const JsonValue *candidates,
                                       ErrorStack *error_stack) {
  const int count = json_array_length(candidates);
  if (!json_is_array(candidates) || count < 1) {
    error_stack_push(error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
                     get_formatted_string(
                         "server sent no candidates for rack '%s'", rack_str));
    return false;
  }
  const int player_index = game_get_player_on_turn_index(config->game);
  config_recreate_move_list(config, count, MOVE_LIST_TYPE_DEFAULT);
  for (int i = 0; i < count; i++) {
    const char *candidate = json_array_get_string(candidates, i);
    if (!candidate || is_string_empty_or_whitespace(candidate)) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
          get_formatted_string(
              "candidate %d for rack '%s' is not a nonempty string", i,
              rack_str));
      return false;
    }
    char *parsable = contribute_candidate_to_parsable(candidate);
    ErrorStack *move_errors = error_stack_create();
    ValidatedMoves *vms =
        validated_moves_create(config->game, player_index, parsable,
                               /*allow_phonies=*/false,
                               /*allow_playthrough=*/false, move_errors);
    const bool valid = error_stack_is_empty(move_errors) &&
                       validated_moves_get_number_of_moves(vms) == 1;
    // With its tiles sorted, an exchange listed again in another tile order
    // is found in the list.
    bool is_new = true;
    if (valid) {
      validated_moves_sort_exchange_tiles(vms);
      validated_moves_add_to_sorted_move_list(vms, config->move_list, &is_new);
    }
    const bool repeated = valid && !is_new;
    validated_moves_destroy(vms);
    error_stack_destroy(move_errors);
    free(parsable);
    if (!valid || repeated) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
          get_formatted_string(
              "candidate '%s' for rack '%s' is %s", candidate, rack_str,
              repeated ? "listed twice" : "not a valid play of the rack"));
      return false;
    }
  }
  return true;
}

bool config_contribute_generate_for_rack(Config *config, const char *rack_str,
                                         uint64_t seed, bool simming,
                                         const JsonValue *candidates,
                                         ErrorStack *error_stack) {
  config_init_game(config);
  game_reset(config->game);
  config_reset_move_list_and_invalidate_sim_results(config);
  config->seed = seed;
  // At least one letter, drawable from the bag. An empty string drew nothing
  // and was "analysed" as a pass. Not a full rack: birdtest's opening-rack
  // jobs choose their rack size (1 to RACK_SIZE), and the request does not
  // restate it -- requiring RACK_SIZE letters refused every task of a job
  // with smaller racks. Over-long and malformed racks are the draw's to
  // refuse (negative codes).
  if (draw_rack_string_from_bag(config->game, 0, rack_str) < 1) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
        get_formatted_string("server sent an unusable rack: '%s'", rack_str));
    return false;
  }

  // Simulating needs a move list to simulate over; the CLI's "simulate"
  // command relies on the user already having run "generate", but a task
  // request has no such prior step to reuse.
  if (candidates) {
    // Only a simulation ranks a fixed set: a static player's ranking of its
    // candidates is their order by equity, which the server already has.
    if (!simming) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
          string_duplicate("server sent candidates for a static player"));
      return false;
    }
    return contribute_load_candidates(config, rack_str, candidates,
                                      error_stack);
  }
  if (!simming) {
    impl_move_gen(config, error_stack);
    return error_stack_is_empty(error_stack);
  }
  // A simulating player's candidates are every play, best first, up to its
  // num_plays -- whatever its recorder says, as for autoplay's simulating
  // player (get_top_simming_move). Generated with the player's own recorder,
  // a `best` one (birdtest accepts it with num_plays_recorded 1) kept a
  // single candidate, and the "simulation" reported the static top play.
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot generate moves without lexicon"));
    return false;
  }
  config_init_game(config);
  impl_move_gen_override_record_type(config, MOVE_RECORD_ALL);
  return true;
}

// Analyzes one opening rack onto an already-open JSON array, returning false
// and pushing onto the stack on failure. Always the empty board: an opening
// rack is by definition the start of the game, so the request sends just the
// racks to analyze rather than full positions.
//
// `seed` is the seed the server states for this rack: the task's seed plus the
// rack's index in the batch, which is its index in the job's rack space. The
// executor used to derive one from the rack's letters, which was the same on
// every machine but not the server's to choose; every task now states a seed,
// this one included, so what a simulation samples is a function of the task.
static bool config_contribute_analyze_rack_searching(
    Config *config, const char *rack_str, uint64_t seed,
    const JsonValue *player, bool simming, const JsonValue *candidates,
    StringBuilder *sb, ErrorStack *error_stack) {
  if (!config_contribute_generate_for_rack(config, rack_str, seed, simming,
                                           candidates, error_stack)) {
    return false;
  }
  if (simming) {
    impl_sim(config, ARG_TOKEN_SIM, 0, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return false;
    }
  }

  if (move_list_get_count(config->move_list) == 0) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
        get_formatted_string("no moves generated for rack '%s'", rack_str));
    return false;
  }

  // The leading num_plays_recorded moves are reported, and num_moves says how
  // many were actually ranked -- the same pair a position captured during a
  // game reports, and the same two numbers the server stores.
  //
  // The cap is not cosmetic. The server keeps num_plays_recorded moves per
  // rack and discards the rest, so everything past it is bytes nobody stores;
  // and a task is a *batch* of up to 10,000 racks, with a simming player's
  // num_plays (or a recorder type of 'equity'/'all') deciding how many moves
  // each one ranks. Uncapped, an ordinary job could put a submission past the
  // server's 64 MiB ceiling, which comes back 413 and counts as a failed task.
  // Both are required of every player (config_contribute_apply_player_settings
  // refuses a request without them), so the fallbacks here are never taken.
  const int max_plies =
      json_get_int_or(player, CONTRIBUTE_KEY_NUM_PLIES_RECORDED, INT_MAX);
  const int play_cap =
      json_get_int_or(player, CONTRIBUTE_KEY_NUM_PLAYS_RECORDED, 0);
  bool rack_first = true;
  json_write_object_start(sb);
  json_write_string_field(sb, CONTRIBUTE_KEY_RACK, rack_str, &rack_first);
  const int num_moves = autoplay_results_write_ranked_plays_json(
      sb, &rack_first, config->game, config->move_list,
      simming ? config->sim_results : NULL, play_cap, max_plies);
  // How many were ranked before the cap above. The stored moves are truncated,
  // so this is the one thing about the analysis they cannot recover.
  json_write_int_field(sb, CONTRIBUTE_KEY_NUM_MOVES, num_moves, &rack_first);
  json_write_object_end(sb);
  return true;
}

// One rack's analysis, within the player's movegen budget for it if it has
// one: the rack is the opening-rack job's move.
static bool
config_contribute_analyze_rack(Config *config, const char *rack_str,
                               uint64_t seed, const JsonValue *player,
                               bool simming, const JsonValue *candidates,
                               StringBuilder *sb, ErrorStack *error_stack) {
  if (config->movegen_budget == 0) {
    return config_contribute_analyze_rack_searching(
        config, rack_str, seed, player, simming, candidates, sb, error_stack);
  }
  MovegenBudget budget;
  movegen_budget_init(&budget, config->movegen_budget);
  MovegenBudget *previous = gen_set_movegen_budget(&budget);
  const bool ok = config_contribute_analyze_rack_searching(
      config, rack_str, seed, player, simming, candidates, sb, error_stack);
  (void)gen_set_movegen_budget(previous);
  return ok;
}

// Tells whoever watches the run the best plays of the rack just analyzed.
static void config_tell_watch_ranked_plays(const Config *config, bool simming) {
  StringBuilder *plays = string_builder_create();
  bool first = true;
  autoplay_results_write_ranked_plays_json(
      plays, &first, config->game, config->move_list,
      simming ? config->sim_results : NULL, CONTRIBUTE_WATCHED_PLAYS, 0);
  task_watch_finish_rack(config->task_watch, string_builder_peek(plays));
  string_builder_destroy(plays);
}

// A task covers a *batch* of racks. One rack per task would spend a
// claim/submit round trip on each, and the rack space runs to millions -- the
// per-worker rate limit alone would cap a worker at well under a rack a second.
// The lexicon and player settings are loaded once and reused across the batch.
static char *config_contribute_opening_rack(Config *config,
                                            const JsonValue *request,
                                            int threads, ContributeState *state,
                                            ErrorStack *error_stack) {
  const char *lexicon = NULL;
  const char *variant = NULL;
  const char *letter_distribution = NULL;
  const char *board_layout = NULL;
  if (!config_contribute_validate_common(request, &lexicon, &variant,
                                         &letter_distribution, &board_layout,
                                         error_stack)) {
    return NULL;
  }

  const JsonValue *racks = json_object_get(request, CONTRIBUTE_KEY_RACKS);
  const int rack_count = json_array_length(racks);
  if (rack_count <= 0) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
        string_duplicate("server sent an opening rack task with no racks"));
    return NULL;
  }
  // Optional, and when present an array parallel to the racks: element i is
  // the moves rack i ranks instead of every play (a later pass over a rack's
  // first-pass leaders). Null means none, as absent does.
  const JsonValue *candidates =
      json_object_get(request, CONTRIBUTE_KEY_CANDIDATES);
  if (candidates && json_is_null(candidates)) {
    candidates = NULL;
  }
  if (candidates && (!json_is_array(candidates) ||
                     json_array_length(candidates) != rack_count)) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
        get_formatted_string("server sent candidates that are not an array "
                             "with one element per rack (%d racks)",
                             rack_count));
    return NULL;
  }
  // Required, as it is for games and leave generation: rack i of the batch is
  // analysed from seed + i.
  const uint64_t seed =
      json_get_uint64_string(request, CONTRIBUTE_KEY_SEED, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }

  const JsonValue *player = json_object_get(request, CONTRIBUTE_KEY_PLAYER);
  // A book would answer the racks instead of analysing them, and books are
  // made from these analyses: birdtest refuses a player with one for this job
  // type, and so does this, before loading anything.
  if (!contribute_refuse_keys(player, contribute_games_only_keys,
                              CONTRIBUTE_NUM_GAMES_ONLY_KEYS,
                              "opening-rack player", error_stack)) {
    return NULL;
  }
  const char *p1_lexicon =
      json_get_string_or_null(player, CONTRIBUTE_KEY_PLAYER_LEXICON);

  // Player 2 gets player 1's leaves as well as its lexicon. A simulation plays
  // the opponent's replies with player 2's leaves, and a NULL here kept
  // whichever leaves player 2 last had -- another job's, or the KLV an earlier
  // leave-generation task fetched -- none of which this task's expected_data
  // verified. Its tables, as far as this machine has room for them, are the
  // player's too.
  ContributeTablePlayer table_player = contribute_table_player(
      player, contribute_shared_lexicon(lexicon, p1_lexicon));
  config_contribute_prepare_tables(config, state, &table_player, 1,
                                   letter_distribution, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }
  const char *leaves = json_get_string_or_null(player, CONTRIBUTE_KEY_LEAVES);
  config_contribute_load_lexicon_and_variant(
      config, contribute_shared_lexicon(lexicon, p1_lexicon), variant,
      letter_distribution, board_layout, p1_lexicon, NULL, leaves, leaves,
      table_player.use_wordmap, table_player.use_wordmap, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }
  // This job type's player has none: refused above.
  config_contribute_load_player_tables(config, NULL, NULL, state, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }

  config->num_threads = threads;
  config->human_readable = false;
  config_contribute_reset_shared_settings(config);
  config_contribute_apply_run_settings(config, request, /*states_cutoff=*/true,
                                       error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }
  // Both seats get the job's one player: the analysed player on turn, and the
  // opponent a simulation plays out, whose settings were otherwise whatever an
  // earlier task left for player 2.
  for (int player_index = 0; player_index < 2; player_index++) {
    config_contribute_apply_player_settings(config, player, player_index,
                                            error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return NULL;
    }
  }
  config_contribute_apply_movegen_margin(config, player, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }
  config_contribute_use_player_settings_for_analysis(config, 0);

  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot analyze a rack without lexicon"));
    return NULL;
  }
  config_init_game(config);

  // Decided the way autoplay decides it for a player in a game -- by plies --
  // so a player config means the same thing in both job types.
  const bool simming = config->p1_sim_plies > 0;
  if (simming) {
    config_contribute_use_win_pct(
        config, json_get_string_or_null(player, CONTRIBUTE_KEY_WIN_PCT_MODEL),
        error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return NULL;
    }
  }

  config_tell_watch_rules(config, /*one_at_a_time=*/false);
  StringBuilder *sb = string_builder_create();
  bool first = true;
  json_write_object_start(sb);
  json_write_array_start(sb, CONTRIBUTE_KEY_RACKS, &first);

  for (int i = 0; i < rack_count; i++) {
    const char *rack_str = json_array_get_string(racks, i);
    if (!rack_str) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
          get_formatted_string("rack at index %d is not a string", i));
      string_builder_destroy(sb);
      return NULL;
    }
    if (i > 0) {
      string_builder_add_string(sb, ",");
    }
    const bool watched =
        config->task_watch &&
        task_watch_start_rack(config->task_watch, rack_str, i, rack_count);
    if (!config_contribute_analyze_rack(
            config, rack_str, seed + (uint64_t)i, player, simming,
            candidates ? json_array_get(candidates, i) : NULL, sb,
            error_stack)) {
      string_builder_destroy(sb);
      return NULL;
    }
    if (watched) {
      config_tell_watch_ranked_plays(config, simming);
    }
  }

  json_write_array_end(sb);
  json_write_object_end(sb);
  char *result = string_builder_dump_and_destroy(sb, NULL);
  return result;
}

// A leave_generation task is one forced-rack partition of one generation:
// play up to num_games games, forcing draws from forced_racks whenever the
// bag runs low, and report every rack that occurred (forced or not) with its
// count and mean equity. Aggregating that across every task in a generation,
// and deciding when the generation is done, is entirely the server's job
// (leave_rack_progress / run_transition in birdtest's leave_gen.rs): the
// server holds the running per-rack counts, so no single task can tell
// whether the generation's target has been met overall.
//
// The generation's rack target is deliberately not part of the request, and
// num_games alone ends the task. A game contributes an occurrence for every
// rack it draws, not only the forced ones, and the server folds all of them
// into totals no single task can observe; stopping early when this task's own
// racks looked done would throw away coverage the server counts.
static char *config_contribute_leave_gen(Config *config,
                                         const JsonValue *request, int threads,
                                         ContributeState *state,
                                         ErrorStack *error_stack) {
  char *result = NULL;
  const char *lexicon = NULL;
  const char *variant = NULL;
  const char *letter_distribution = NULL;
  const char *board_layout = NULL;
  if (!config_contribute_validate_common(request, &lexicon, &variant,
                                         &letter_distribution, &board_layout,
                                         error_stack)) {
    return NULL;
  }

  const JsonValue *forced_racks_json =
      json_object_get(request, CONTRIBUTE_KEY_FORCED_RACKS);
  const int forced_racks_count = json_array_length(forced_racks_json);
  if (forced_racks_count <= 0) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
        string_duplicate(
            "server sent a leave_generation task with no forced racks"));
    return NULL;
  }
  const int64_t num_games =
      json_get_int(request, CONTRIBUTE_KEY_NUM_GAMES, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }
  if (num_games <= 0) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
        get_formatted_string("server asked for a non-positive batch size: %lld",
                             (long long)num_games));
    return NULL;
  }
  // Required, as it is for games. Every game of the task is seeded from it,
  // and before the server sent one this read config->seed, which no request
  // sets: the process start time, a -seed in settings.txt, or the seed of
  // whichever games task this worker ran last.
  const uint64_t seed =
      json_get_uint64_string(request, CONTRIBUTE_KEY_SEED, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }
  config_contribute_reset_shared_settings(config);
  // The bot plays statically, so there is no cutoff to state.
  config_contribute_apply_run_settings(config, request,
                                       /*states_cutoff=*/false, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }
  config->seed = seed;
  // Both required: birdtest sends them on every leave task, and a task that
  // played without its generation's KLV would play whatever this process had
  // loaded last.
  const char *previous_artifact_key = json_get_string(
      request, CONTRIBUTE_KEY_PREVIOUS_ARTIFACT_KEY, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }
  const char *previous_artifact_sha256 = json_get_string(
      request, CONTRIBUTE_KEY_PREVIOUS_ARTIFACT_SHA256, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }

  // One player, playing both seats, as for an opening rack. Its leaves are
  // never loaded: the bot plays with the KLV fetched below, whose values are
  // what the task is measuring.
  const JsonValue *player = json_object_get(request, CONTRIBUTE_KEY_PLAYER);
  // Nor does a leave bot open with a book, which would put the book's plays
  // in place of the ones whose leaves are measured: refused before anything
  // loads, as birdtest refuses it.
  if (!contribute_refuse_keys(player, contribute_games_only_keys,
                              CONTRIBUTE_NUM_GAMES_ONLY_KEYS,
                              "leave_generation player", error_stack)) {
    return NULL;
  }
  // The wordmap is used as far as this machine has room.
  ContributeTablePlayer table_player = contribute_table_player(player, lexicon);
  config_contribute_prepare_tables(config, state, &table_player, 1,
                                   letter_distribution, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }
  const bool use_wordmap = table_player.use_wordmap;

  // The fetched KLV is checked against the hash the server recorded when it
  // built it -- every other file a task loads is checked by digest, and this
  // is the one its statistics are computed from -- and written under a name
  // made from that hash, in the "lexica" directory data_filepaths resolves
  // DATA_FILEPATH_TYPE_KLV to (the shipped lexicon data is there, so it
  // exists).
  //
  // Named by content, a name always means the same bytes: the load's
  // name-keyed cache cannot hand a task another generation's leaves, and two
  // contribute processes sharing a data directory write identical bytes to a
  // shared name rather than overwriting each other's. It was one fixed name
  // per lexicon, overwritten every task, which is how both went wrong. Written
  // to a temporary file and renamed into place, so no reader sees half of it.
  // One file per generation a worker plays, 3.6 MB for English.
  //
  // The name starts with the lexicon's. MAGPIE checks leaves against their
  // lexicon by inferring a letter distribution from each *name's* prefix
  // (lexicons_and_leaves_compat), so a bare name was refused with "default
  // letter distribution not found" on every leave_generation task.
  if (string_length(previous_artifact_sha256) != 64 ||
      !data_filepaths_is_safe_name(previous_artifact_sha256)) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
        get_formatted_string(
            "server sent an unusable previous_artifact_sha256: '%s'",
            previous_artifact_sha256));
    return NULL;
  }
  ChttpResponse artifact;
  bool artifact_missing = false;
  contribute_fetch_artifact(state, previous_artifact_key, &artifact,
                            &artifact_missing, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    // A missing object is the server's to fix, as a mismatched one is: a
    // failure would count toward the five that end the run, on every leave
    // worker at once.
    if (artifact_missing) {
      error_stack_reset(error_stack);
      contribute_record_derived_mismatch(state, "klv", previous_artifact_key,
                                         previous_artifact_sha256, NULL);
      error_stack_push(error_stack, ERROR_STATUS_CONTRIBUTE_DERIVED_MISMATCH,
                       get_formatted_string("the server has no KLV at %s",
                                            previous_artifact_key));
    }
    return NULL;
  }
  char *fetched_sha256 = sha256_hash_bytes(artifact.body, artifact.body_length);
  const bool intact = strings_equal(fetched_sha256, previous_artifact_sha256);
  if (intact) {
    contribute_artifact_verified(state);
  } else {
    // Declined as a derived-file mismatch rather than failed: the fault is
    // the server's artifact, not this worker, so the job is set aside for
    // the run -- and a failure would count toward the five that stop it,
    // so one bad artifact would end every contributor's run in turn.
    chttp_response_destroy(&artifact);
    contribute_record_derived_mismatch(state, "klv", previous_artifact_key,
                                       previous_artifact_sha256,
                                       fetched_sha256);
    free(fetched_sha256);
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_DERIVED_MISMATCH,
        get_formatted_string("the KLV fetched from %s does not match the "
                             "sha256 the server recorded for it",
                             previous_artifact_key));
    return NULL;
  }
  free(fetched_sha256);
  char *leaves_name = get_formatted_string("%s_birdtest_%.16s", lexicon,
                                           previous_artifact_sha256);
  char *klv_path = data_filepaths_get_writable_filename(
      config->data_paths, leaves_name, DATA_FILEPATH_TYPE_KLV, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    chttp_response_destroy(&artifact);
    free(leaves_name);
    return NULL;
  }
  // Per process: two processes playing the same reissued task would share a
  // name made from the task.
  char *temp_path = temporary_sibling(klv_path);
  FILE *klv_file = cfile_open(temp_path, "wb", true);
  // Whether this process created the file, kept apart from the stream, which
  // is closed below.
  const bool created = klv_file != NULL;
  bool written = created && fwrite(artifact.body, 1, artifact.body_length,
                                   klv_file) == artifact.body_length;
  // A failed close can lose buffered bytes, which is a failed write too.
  if (created && fclose(klv_file) != 0) {
    written = false;
  }
  if (written && cfile_rename(temp_path, klv_path) != 0) {
    written = false;
  }
  if (!written) {
    // Only a file this process created: an exclusive open that failed found
    // someone else's.
    if (created) {
      (void)remove(temp_path);
    }
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
        get_formatted_string("could not write fetched KLV to %s", klv_path));
  }
  free(temp_path);
  free(klv_path);
  chttp_response_destroy(&artifact);
  if (!error_stack_is_empty(error_stack)) {
    free(leaves_name);
    return NULL;
  }

  config_contribute_load_lexicon_and_variant(
      config, lexicon, variant, letter_distribution, board_layout, NULL, NULL,
      leaves_name, leaves_name, use_wordmap, use_wordmap, error_stack);
  free(leaves_name);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }
  // This job type's player has none: refused above.
  config_contribute_load_player_tables(config, NULL, NULL, state, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }
  // Both seats are the job's player, applied the way the opening-rack
  // executor applies its one: on top of the reset, so nothing an earlier task
  // left -- a simming games task's plies, say -- plays a leavegen game.
  // birdtest only accepts a static player sorting on equity for this job type;
  // its leaves and movegen margin are not read here.
  for (int player_index = 0; player_index < 2; player_index++) {
    config_contribute_apply_player_settings(config, player, player_index,
                                            error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return NULL;
    }
  }
  if (!config_has_game_data(config)) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
        string_duplicate("cannot generate leaves without lexicon"));
    return NULL;
  }
  // Leave generation needs one shared KWG/KLV, not per-player ones -- there
  // is only one "player" concept here, the leave-generating bot.
  if (!players_data_get_is_shared(config->players_data,
                                  PLAYERS_DATA_TYPE_KWG) ||
      !players_data_get_is_shared(config->players_data,
                                  PLAYERS_DATA_TYPE_KLV)) {
    error_stack_push(
        error_stack, ERROR_STATUS_LEAVE_GEN_DIFFERENT_LEXICA_OR_LEAVES,
        string_duplicate("leave generation requires a single shared lexicon "
                         "and leaves"));
    return NULL;
  }

  // The server's forced racks go straight to autoplay as strings; nothing
  // is written to or read back from disk.
  const char **forced_racks =
      malloc_or_die(sizeof(const char *) * forced_racks_count);
  for (int i = 0; i < forced_racks_count; i++) {
    const char *rack_str = json_array_get_string(forced_racks_json, i);
    if (!rack_str) {
      free(forced_racks);
      error_stack_push(
          error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
          get_formatted_string("forced rack at index %d is not a string", i));
      return NULL;
    }
    forced_racks[i] = rack_str;
  }

  config->num_threads = threads;
  config->human_readable = false;
  config->print_on_finish = false;
  // One generation, ended by num_games alone. A hand-run `leavegen` takes a
  // comma-separated target per generation and plays until every rack reaches
  // it; here that target is the server's, so the run is given one no rack can
  // reach, and leavegen_max_games -- leavegen has no per-generation game cap
  // of its own -- is what ends it.
  char *min_rack_targets = get_formatted_string("%d", INT_MAX);
  config->leavegen_max_games = (uint64_t)num_games;
  // No per-generation KLV, CSV or report files: the results go back in the
  // response, and nothing should be written into a contributor's data
  // directory on every task.
  config->leavegen_write_files = false;
  autoplay_results_set_options(config->autoplay_results, "games", error_stack);
  // Cleared first: nothing else resets it between runs, so a run that ended
  // without reaching its generation's end would have returned the previous
  // task's racks under this task's claim.
  autoplay_results_set_leave_results_json(config->autoplay_results, NULL);
  if (error_stack_is_empty(error_stack)) {
    config_autoplay(config, config->autoplay_results, AUTOPLAY_TYPE_LEAVE_GEN,
                    min_rack_targets, 0, forced_racks, forced_racks_count,
                    /*pat_gen_output_name=*/NULL, error_stack);
  }
  config->leavegen_write_files = true;
  free(min_rack_targets);
  free(forced_racks);
  if (!error_stack_is_empty(error_stack)) {
    return NULL;
  }

  // Set once the generation ends, whether it ended by reaching the target or
  // by exhausting num_games -- either way the racks that did occur are the
  // task's result. NULL means the run never got as far as finishing a
  // generation at all.
  const char *leave_results_json =
      autoplay_results_get_leave_results_json(config->autoplay_results);
  if (!leave_results_json) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
        string_duplicate("leave generation finished without producing any "
                         "rack occurrences to report"));
    return NULL;
  }
  result = string_duplicate(leave_results_json);

  return result;
}

// The Config contribute's tasks run in: not the caller's. Every task mutates
// its config (lexicon, per-player settings, derived-file flags, capture
// options), and run in the caller's own, the REPL's save after the command
// wrote the last task's lexicon and flags into settings.txt -- or, restored
// from a snapshot, a replay that failed part way left a session holding a
// task's lexicon with a wordmap this machine lacks, and
// every later command failed. A config of its own leaves the caller's session
// and its settings file exactly as they were, with nothing to undo. It shares
// the caller's thread control, so `stop` and the output reach it; it never
// saves settings.
Config *config_create_for_contribute(Config *parent, ErrorStack *error_stack) {
  const ConfigArgs args = {.data_paths = parent->data_paths,
                           .settings_filename = parent->settings_filename,
                           .use_wmp = false};
  Config *task_config = config_create(&args, error_stack);
  if (!task_config) {
    return NULL;
  }
  task_config->save_settings = false;
  task_config->contribute_task = true;
  task_config->task_watch = parent->task_watch;
  thread_control_destroy(task_config->thread_control);
  task_config->thread_control = parent->thread_control;
  return task_config;
}

void config_destroy_for_contribute(Config *task_config) {
  if (!task_config) {
    return;
  }
  // The caller's, not this config's to free.
  task_config->thread_control = NULL;
  config_destroy(task_config);
}

// Points the task config at the data paths the claimed task runs with: the
// contributor's own, or -- when a file the job pins was fetched from the
// server -- the directory it was fetched into and then the contributor's
// (contribute_verify_expected_data). They change from one job to the next.
//
// What is in memory is kept or dropped by the file it would be read from now
// (config_contribute_evict_changed_data, and the same for the distribution
// and the layout), so data whose name resolves to another file under the new
// paths is read again. The win percentage table is the one thing held by
// name alone, so it is dropped here.
static void config_contribute_use_data_paths(Config *task_config,
                                             const char *data_paths) {
  if (strings_equal(task_config->data_paths, data_paths)) {
    return;
  }
  free(task_config->data_paths);
  task_config->data_paths = string_duplicate(data_paths);
  autoplay_results_set_data_paths(task_config->autoplay_results,
                                  task_config->data_paths);
  win_pct_destroy(task_config->win_pcts);
  task_config->win_pcts = NULL;
}

bool config_contribute_execute(Config *task_config, const char *job_type,
                               const JsonValue *request, int threads,
                               ContributeState *state, char **result_json,
                               uint64_t *movegens, ErrorStack *error_stack) {
  *result_json = NULL;
  *movegens = 0;
  // Before the executor, not only inside it: a task's derived files are
  // built first, with the config's thread count, which in a fresh task
  // config is every core rather than the count contribute.txt asks for.
  task_config->num_threads = threads;
  // Read on this thread with every thread the executor started joined: each
  // thread counts on its own move generator, unsynchronized
  // (gen_get_movegen_count), and only inside a counting session.
  gen_start_counting_movegens();
  const uint64_t movegens_before = gen_get_movegen_count();
  if (strings_equal(job_type, "games")) {
    *result_json = config_contribute_games(task_config, request, false, threads,
                                           state, error_stack);
  } else if (strings_equal(job_type, "game_pairs")) {
    *result_json = config_contribute_games(task_config, request, true, threads,
                                           state, error_stack);
  } else if (strings_equal(job_type, "opening_rack")) {
    *result_json = config_contribute_opening_rack(task_config, request, threads,
                                                  state, error_stack);
  } else if (strings_equal(job_type, "leave_generation")) {
    *result_json = config_contribute_leave_gen(task_config, request, threads,
                                               state, error_stack);
  } else {
    gen_stop_counting_movegens();
    return false;
  }
  *movegens = gen_get_movegen_count() - movegens_before;
  gen_stop_counting_movegens();
  return true;
}

void impl_contribute(Config *config, const char *settings_path,
                     ErrorStack *error_stack) {
#ifdef MAGPIE_BIG
  // The server is told a build's board and rack sizes, which a big build can
  // share with the normal one, and not that its wordmaps are of another kind.
  error_stack_push(
      error_stack, ERROR_STATUS_CONTRIBUTE_BIG_BUILD,
      string_duplicate("contribute needs the normal build of MAGPIE, made "
                       "without BIG=1"));
  return;
#endif
  // Every task is claimed and returned over HTTP. A build that cannot make a
  // request (wasm, or a host with no loadable libcurl) says so now: otherwise
  // the first claim spends its whole retry budget on what looks like a server
  // that is down, and only then reports why.
  if (!chttp_is_available()) {
    error_stack_push(
        error_stack, ERROR_STATUS_HTTP_UNAVAILABLE,
        string_duplicate("contribute needs HTTP, which this build cannot "
                         "make: libcurl was not found (Debian/Ubuntu: "
                         "libcurl4, Fedora: libcurl, macOS: preinstalled)"));
    return;
  }
  // The tasks run in a config of their own (config_create_for_contribute):
  // the caller's session, and the settings file the REPL saves from it,
  // stay exactly as they were.
  Config *task_config = config_create_for_contribute(config, error_stack);
  if (!task_config) {
    return;
  }

  ContributeState *state = NULL;
  ThreadControl *thread_control = config_get_thread_control(config);
  while (!contribute_should_stop(state) &&
         !contribute_interrupted(thread_control)) {
    if (config->task_watch) {
      task_watch_end_task(config->task_watch, contribute_get_completed(state));
    }
    const char *job_type = NULL;
    const JsonValue *request = NULL;
    const contribute_claim_outcome_t outcome = contribute_claim_task(
        &state, settings_path, config_get_magpie_version(),
        config_get_data_paths(config), config_get_thread_control(config),
        &job_type, &request, error_stack);
    if (outcome == CONTRIBUTE_CLAIM_FAILED ||
        outcome == CONTRIBUTE_CLAIM_SHUTDOWN) {
      // A shutdown has already printed why; a failure carries its reason on
      // the error stack.
      break;
    }
    if (outcome == CONTRIBUTE_CLAIM_NO_WORK ||
        outcome == CONTRIBUTE_CLAIM_DECLINED) {
      // Declining is an ordinary outcome: the job is remembered as
      // unsupported and the next claim lands somewhere else.
      continue;
    }

    if (config->task_watch) {
      task_watch_start_task(config->task_watch,
                            contribute_get_task_number(state),
                            contribute_get_job_name(state), job_type);
    }
    const char *task_data_paths = contribute_get_task_data_paths(state);
    config_contribute_use_data_paths(
        task_config,
        task_data_paths ? task_data_paths : config_get_data_paths(config));
    char *result_json = NULL;
    uint64_t movegens = 0;
    if (!config_contribute_execute(task_config, job_type, request,
                                   contribute_get_threads(state), state,
                                   &result_json, &movegens, error_stack)) {
      // A job type this build does not recognise means the server is newer
      // than this MAGPIE for *this job* -- not for every job. A client that
      // predates the leave_generation executor can still play games all day,
      // so decline and carry on rather than ending the session. Exit is
      // reserved for the case where nothing at all is doable, which the server
      // detects and reports as a shutdown.
      (void)contribute_task_hit_time_limit(state);
      thread_control_print_formatted_err(
          thread_control,
          "declining a task of type '%.40s', which this MAGPIE cannot run\n",
          job_type);
      contribute_decline_task(state, config_get_thread_control(config),
                              "unknown_job_type", error_stack);
      if (!error_stack_is_empty(error_stack)) {
        break;
      }
      continue;
    }
    // The task's time limit stops it the same way a stop request does
    // (below), and what comes back is no more the task the server asked for.
    // It is handed back for being too long, and the run goes on.
    if (contribute_task_hit_time_limit(state)) {
      free(result_json);
      error_stack_reset(error_stack);
      contribute_hand_back_timed_out_task(state, thread_control);
      continue;
    }
    // A stop request (the REPL's `stop`, the API's) cuts a running task
    // short -- autoplay starts no more games, simulations end early -- and
    // what comes back is not the task the server asked for: a short batch of
    // games, racks ranked on truncated simulations. Hand the claim back
    // rather than submit it, and stop. (It counts as nothing: the task did
    // not fail.)
    if (contribute_interrupted(thread_control)) {
      free(result_json);
      error_stack_reset(error_stack);
      thread_control_print_formatted(
          thread_control, "stopped: handing the task back unfinished\n");
      contribute_decline_task(state, thread_control, "task_failed",
                              error_stack);
      break;
    }

    // A derived file this worker cannot reproduce is a property of this
    // worker's build, not of the task, and it is not a result: hand the claim
    // straight back with both hashes so the disagreement is visible in the
    // admin view, and let the next claim land on another job. Submitting a
    // failed result instead would hold the slot until the heartbeat lapsed and
    // would tell the server nothing about which file differed.
    if (error_stack_top(error_stack) ==
        ERROR_STATUS_CONTRIBUTE_DERIVED_MISMATCH) {
      char *why = error_stack_get_string_and_reset(error_stack);
      free(result_json);
      contribute_decline_derived_mismatch(
          state, config_get_thread_control(config), why, error_stack);
      free(why);
      if (!error_stack_is_empty(error_stack)) {
        break;
      }
      continue;
    }

    char *error_message = NULL;
    if (!error_stack_is_empty(error_stack)) {
      error_message = error_stack_get_string_and_reset(error_stack);
    }
    contribute_submit_result(state, config_get_thread_control(config),
                             result_json, movegens, error_message, error_stack);
    free(result_json);
    free(error_message);
  }
  // A stop request gives up whatever request was waiting to retry; that is
  // the stop, not a failure to report.
  if (contribute_interrupted(thread_control)) {
    error_stack_reset(error_stack);
  }
  if (config->task_watch) {
    task_watch_end_task(config->task_watch, contribute_get_completed(state));
  }
  contribute_state_destroy(state);
  config_destroy_for_contribute(task_config);
}

void string_builder_add_exec_mode_type(StringBuilder *sb,
                                       const exec_mode_t exec_mode) {
  switch (exec_mode) {
  case EXEC_MODE_SYNC:
    string_builder_add_string(sb, EXEC_MODE_SYNC_STRING);
    break;
  case EXEC_MODE_ASYNC:
    string_builder_add_string(sb, EXEC_MODE_ASYNC_STRING);
    break;
  case EXEC_MODE_UNKNOWN:
    log_fatal("cannot convert unknown exec mode to string");
    break;
  }
}

void config_load_sampling_rule(Config *config, const char *sampling_rule_str,
                               ErrorStack *error_stack) {
  if (has_iprefix(sampling_rule_str, BAI_SAMPLING_RULE_ROUND_ROBIN_STRING)) {
    config->sampling_rule = BAI_SAMPLING_RULE_ROUND_ROBIN;
  } else if (has_iprefix(sampling_rule_str,
                         BAI_SAMPLING_RULE_TOP_TWO_IDS_STRING)) {
    config->sampling_rule = BAI_SAMPLING_RULE_TOP_TWO_IDS;
  } else {
    error_stack_push(error_stack,
                     ERROR_STATUS_CONFIG_LOAD_MALFORMED_SAMPLING_RULE,
                     get_formatted_string("unrecognized sampling rule: %s",
                                          sampling_rule_str));
  }
}

void string_builder_add_sampling_rule(StringBuilder *sb,
                                      const bai_sampling_rule_t sampling_rule) {
  switch (sampling_rule) {
  case BAI_SAMPLING_RULE_ROUND_ROBIN:
    string_builder_add_string(sb, BAI_SAMPLING_RULE_ROUND_ROBIN_STRING);
    break;
  case BAI_SAMPLING_RULE_TOP_TWO_IDS:
    string_builder_add_string(sb, BAI_SAMPLING_RULE_TOP_TWO_IDS_STRING);
    break;
  }
}

void config_load_threshold(Config *config, const char *threshold_str,
                           ErrorStack *error_stack) {
  if (has_iprefix(threshold_str, BAI_THRESHOLD_NONE_STRING)) {
    config->threshold = BAI_THRESHOLD_NONE;
  } else if (has_iprefix(threshold_str, BAI_THRESHOLD_GK16_STRING)) {
    config->threshold = BAI_THRESHOLD_GK16;
  } else {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_MALFORMED_THRESHOLD,
        get_formatted_string("unrecognized threshold type: %s", threshold_str));
  }
}

void string_builder_add_threshold(StringBuilder *sb,
                                  const bai_threshold_t threshold) {
  switch (threshold) {
  case BAI_THRESHOLD_NONE:
    string_builder_add_string(sb, BAI_THRESHOLD_NONE_STRING);
    break;
  case BAI_THRESHOLD_GK16:
    string_builder_add_string(sb, BAI_THRESHOLD_GK16_STRING);
    break;
  }
}

void string_builder_add_game_string_board_color_type(
    StringBuilder *sb,
    const game_string_board_color_t game_string_board_color) {
  switch (game_string_board_color) {
  case GAME_STRING_BOARD_COLOR_NONE:
    string_builder_add_string(sb, GAME_STRING_BOARD_COLOR_NONE_STRING);
    break;
  case GAME_STRING_BOARD_COLOR_ANSI:
    string_builder_add_string(sb, GAME_STRING_BOARD_COLOR_ANSI_STRING);
    break;
  case GAME_STRING_BOARD_COLOR_XTERM_256:
    string_builder_add_string(sb, GAME_STRING_BOARD_COLOR_XTERM_256_STRING);
    break;
  case GAME_STRING_BOARD_COLOR_TRUECOLOR:
    string_builder_add_string(sb, GAME_STRING_BOARD_COLOR_TRUECOLOR_STRING);
    break;
  }
}

void string_builder_add_game_string_board_tile_glyphs_type(
    StringBuilder *sb,
    const game_string_board_tile_glyphs_t game_string_board_tile_glyphs) {
  switch (game_string_board_tile_glyphs) {
  case GAME_STRING_BOARD_TILE_GLYPHS_PRIMARY:
    string_builder_add_string(sb, GAME_STRING_BOARD_TILE_GLYPHS_PRIMARY_STRING);
    break;
  case GAME_STRING_BOARD_TILE_GLYPHS_ALT:
    string_builder_add_string(sb, GAME_STRING_BOARD_TILE_GLYPHS_ALT_STRING);
    break;
  }
}

void string_builder_add_game_string_board_border_type(
    StringBuilder *sb,
    const game_string_board_border_t game_string_board_border) {
  switch (game_string_board_border) {
  case GAME_STRING_BOARD_BORDER_ASCII:
    string_builder_add_string(sb, GAME_STRING_BOARD_BORDER_ASCII_STRING);
    break;
  case GAME_STRING_BOARD_BORDER_BOX_DRAWING:
    string_builder_add_string(sb, GAME_STRING_BOARD_BORDER_BOX_DRAWING_STRING);
    break;
  }
}

void string_builder_add_game_string_board_column_label_type(
    StringBuilder *sb,
    const game_string_board_column_label_t game_string_board_column_label) {
  switch (game_string_board_column_label) {
  case GAME_STRING_BOARD_COLUMN_LABEL_ASCII:
    string_builder_add_string(sb, GAME_STRING_BOARD_COLUMN_LABEL_ASCII_STRING);
    break;
  case GAME_STRING_BOARD_COLUMN_LABEL_FULLWIDTH:
    string_builder_add_string(sb,
                              GAME_STRING_BOARD_COLUMN_LABEL_FULLWIDTH_STRING);
    break;
  }
}

void string_builder_add_game_string_on_turn_marker_type(
    StringBuilder *sb,
    const game_string_on_turn_marker_t game_string_on_turn_marker) {
  switch (game_string_on_turn_marker) {
  case GAME_STRING_ON_TURN_MARKER_ASCII:
    string_builder_add_string(sb, GAME_STRING_ON_TURN_MARKER_ASCII_STRING);
    break;
  case GAME_STRING_ON_TURN_MARKER_ARROWHEAD:
    string_builder_add_string(sb, GAME_STRING_ON_TURN_MARKER_ARROWHEAD_STRING);
    break;
  }
}

void string_builder_add_game_string_on_turn_color_type(
    StringBuilder *sb,
    const game_string_on_turn_color_t game_string_on_turn_color) {
  switch (game_string_on_turn_color) {
  case GAME_STRING_ON_TURN_COLOR_NONE:
    string_builder_add_string(sb, GAME_STRING_ON_TURN_COLOR_NONE_STRING);
    break;
  case GAME_STRING_ON_TURN_COLOR_ANSI_GREEN:
    string_builder_add_string(sb, GAME_STRING_ON_TURN_COLOR_ANSI_GREEN_STRING);
    break;
  }
}

void string_builder_add_game_string_on_turn_score_style_type(
    StringBuilder *sb,
    const game_string_on_turn_score_style_t game_string_on_turn_score_style) {
  switch (game_string_on_turn_score_style) {
  case GAME_STRING_ON_TURN_SCORE_NORMAL:
    string_builder_add_string(sb, GAME_STRING_ON_TURN_SCORE_NORMAL_STRING);
    break;
  case GAME_STRING_ON_TURN_SCORE_BOLD:
    string_builder_add_string(sb, GAME_STRING_ON_TURN_SCORE_BOLD_STRING);
    break;
  }
}

// Exec mode

exec_mode_t get_exec_mode_type_from_name(const char *exec_mode_str) {
  exec_mode_t exec_mode = EXEC_MODE_UNKNOWN;
  if (has_iprefix(exec_mode_str, EXEC_MODE_SYNC_STRING)) {
    exec_mode = EXEC_MODE_SYNC;
  } else if (has_iprefix(exec_mode_str, EXEC_MODE_ASYNC_STRING)) {
    exec_mode = EXEC_MODE_ASYNC;
  }
  return exec_mode;
}

// LAMC off and rollout finishes on for both players, with LAMC's other
// settings at their defaults.
static void config_set_lamc_defaults(Config *config) {
  config_lamc_args_set_defaults(&config->lamc_args);
  config->p1_lamc_args = config->lamc_args;
  config->p2_lamc_args = config->lamc_args;
  config->sim_lamc = false;
  config->p1_sim_lamc = false;
  config->p2_sim_lamc = false;
  rlamc_args_set_defaults(&config->sim_rlamc);
  rlamc_args_set_defaults(&config->p1_sim_rlamc);
  rlamc_args_set_defaults(&config->p2_sim_rlamc);
  config->autoplay_static_bag = 0;
  config->sim_finish = true;
  config->p1_sim_finish = true;
  config->p2_sim_finish = true;
}

// How an RLAMC option's values read (config_load_rlamc_option).
typedef enum {
  RLAMC_VALUE_INT,
  RLAMC_VALUE_BOOL,
  RLAMC_VALUE_SEARCH,
} rlamc_value_t;

// Sets the setting arg_token names in settings to value (a bool as 0 or 1,
// -rlamcsearch as 1 for lamc and 0 for topk).
static void rlamc_settings_set_value(RlamcSettings *settings,
                                     const arg_token_t arg_token,
                                     const int value) {
  if (arg_token == ARG_TOKEN_RLAMC_PLIES) {
    settings->last_ply = value;
  } else if (arg_token == ARG_TOKEN_RLAMC_PEG) {
    settings->pre_endgame = value != 0;
  } else if (arg_token == ARG_TOKEN_RLAMC_CACHE) {
    settings->decision_cache = value != 0;
  } else if (arg_token == ARG_TOKEN_RLAMC_SAMPLES) {
    settings->num_samples = value;
  } else if (arg_token == ARG_TOKEN_RLAMC_HORIZON) {
    settings->horizon_plies = value;
  } else if (arg_token == ARG_TOKEN_RLAMC_FINISH) {
    settings->skip_finish = value == 0;
  } else if (arg_token == ARG_TOKEN_RLAMC_POOL) {
    settings->pool_size = value;
  } else if (arg_token == ARG_TOKEN_RLAMC_ROUNDS) {
    settings->rounds = value;
  } else if (arg_token == ARG_TOKEN_RLAMC_BINGO) {
    settings->bingo_seeds = value;
  } else if (arg_token == ARG_TOKEN_RLAMC_BINGO_BAG) {
    settings->bingo_bag = value;
  } else if (arg_token == ARG_TOKEN_RLAMC_SPLITS) {
    settings->split_rollouts = value != 0;
  } else if (arg_token == ARG_TOKEN_RLAMC_SEARCH) {
    settings->lamc_search = value != 0;
  } else if (arg_token == ARG_TOKEN_RLAMC_K) {
    settings->num_candidates = value;
  } else {
    settings->margin = value;
  }
}

// Reads one value of an RLAMC option into *value (a bool as 0 or 1,
// -rlamcsearch as 1 for lamc and 0 for topk), or pushes why it cannot.
static void rlamc_read_value(const Config *config, const arg_token_t arg_token,
                             const rlamc_value_t kind, const int min,
                             const int max, const char *item, int *value,
                             ErrorStack *error_stack) {
  const char *name = config_get_parg_name(config, arg_token);
  if (kind == RLAMC_VALUE_BOOL) {
    if (item[0] != '\0' && has_iprefix(item, "true")) {
      *value = 1;
    } else if (item[0] != '\0' && has_iprefix(item, "false")) {
      *value = 0;
    } else {
      error_stack_push(
          error_stack, ERROR_STATUS_RLAMC_BAD_OPTION,
          get_formatted_string("%s takes true or false, not '%s'", name, item));
    }
    return;
  }
  if (kind == RLAMC_VALUE_SEARCH) {
    if (strings_iequal(item, "lamc")) {
      *value = 1;
    } else if (strings_iequal(item, "topk")) {
      *value = 0;
    } else {
      error_stack_push(
          error_stack, ERROR_STATUS_RLAMC_BAD_OPTION,
          get_formatted_string("%s takes lamc or topk, not '%s'", name, item));
    }
    return;
  }
  ErrorStack *item_errors = error_stack_create();
  const int parsed = item[0] == '\0' ? 0 : string_to_int(item, item_errors);
  const bool ok = item[0] != '\0' && error_stack_is_empty(item_errors) &&
                  parsed >= min && parsed <= max;
  error_stack_destroy(item_errors);
  if (!ok) {
    error_stack_push(
        error_stack, ERROR_STATUS_RLAMC_BAD_OPTION,
        get_formatted_string("%s takes an integer from %d to %d, not '%s'",
                             name, min, max, item));
    return;
  }
  *value = parsed;
}

// Loads an RLAMC setting into rlamc_args, if the command gives it: one value
// per level of search, comma-separated, for at most max_count levels. A level
// without a value of its own takes the level before it's, so a single value
// sets every level.
static void config_load_rlamc_option(const Config *config,
                                     RlamcArgs *rlamc_args,
                                     const arg_token_t arg_token,
                                     const rlamc_value_t kind, const int min,
                                     const int max, const int max_count,
                                     ErrorStack *error_stack) {
  const char *text = config_get_parg_value(config, arg_token, 0);
  if (text == NULL) {
    return;
  }
  StringSplitter *split = split_string(text, ',', false);
  const int count = string_splitter_get_number_of_items(split);
  int values[RLAMC_MAX_DEPTH] = {0};
  bool has_empty_value = count < 1;
  for (int item_idx = 0; item_idx < count; item_idx++) {
    if (string_splitter_get_item(split, item_idx)[0] == '\0') {
      has_empty_value = true;
    }
  }
  if (has_empty_value) {
    error_stack_push(
        error_stack, ERROR_STATUS_RLAMC_BAD_OPTION,
        get_formatted_string("%s is missing a value in '%s'",
                             config_get_parg_name(config, arg_token), text));
  } else if (count > max_count) {
    if (arg_token == ARG_TOKEN_RLAMC_PEG) {
      error_stack_push(
          error_stack, ERROR_STATUS_RLAMC_BAD_OPTION,
          get_formatted_string("%s acts at the first level of search "
                               "only, so it takes one value, not %s",
                               config_get_parg_name(config, arg_token), text));
    } else {
      error_stack_push(
          error_stack, ERROR_STATUS_RLAMC_BAD_OPTION,
          get_formatted_string(
              "%s takes at most one value per level of search, and "
              "-rlamcdepth is %d, so %d values (%s) are too many",
              config_get_parg_name(config, arg_token), max_count, count, text));
    }
  }
  for (int level_idx = 0;
       error_stack_is_empty(error_stack) && level_idx < count; level_idx++) {
    rlamc_read_value(config, arg_token, kind, min, max,
                     string_splitter_get_item(split, level_idx),
                     &values[level_idx], error_stack);
  }
  string_splitter_destroy(split);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  for (int level_idx = 0; level_idx < RLAMC_MAX_DEPTH; level_idx++) {
    rlamc_settings_set_value(&rlamc_args->levels[level_idx], arg_token,
                             values[level_idx < count ? level_idx : count - 1]);
  }
}

// Loads -rlamc, -rlamcdepth and the settings of each level, which the players
// share, and the per-player -rlamc1 and -rlamc2, which default to -rlamc. A
// command with any value refused changes none of them.
static void config_load_rlamc(Config *config, ErrorStack *error_stack) {
  RlamcArgs rlamc_args = config->sim_rlamc;
  config_load_bool(config, ARG_TOKEN_RLAMC, &rlamc_args.enabled, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_int(config, ARG_TOKEN_RLAMC_DEPTH, 1, RLAMC_MAX_DEPTH,
                  &rlamc_args.depth, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  const int depth = rlamc_args.depth;
  const struct {
    arg_token_t arg_token;
    rlamc_value_t kind;
    int min;
    int max;
    int max_count;
  } options[] = {
      {ARG_TOKEN_RLAMC_PLIES, RLAMC_VALUE_INT, 0, RLAMC_MAX_PLY_INDEX, depth},
      {ARG_TOKEN_RLAMC_PEG, RLAMC_VALUE_BOOL, 0, 1, 1},
      {ARG_TOKEN_RLAMC_CACHE, RLAMC_VALUE_BOOL, 0, 1, depth},
      {ARG_TOKEN_RLAMC_SAMPLES, RLAMC_VALUE_INT, 1, RLAMC_MAX_SAMPLES, depth},
      {ARG_TOKEN_RLAMC_HORIZON, RLAMC_VALUE_INT, 0, RLAMC_MAX_PLIES, depth},
      {ARG_TOKEN_RLAMC_FINISH, RLAMC_VALUE_BOOL, 0, 1, depth},
      {ARG_TOKEN_RLAMC_POOL, RLAMC_VALUE_INT, 2, RLAMC_MAX_POOL_SIZE, depth},
      {ARG_TOKEN_RLAMC_ROUNDS, RLAMC_VALUE_INT, 1, RLAMC_MAX_ROUNDS, depth},
      {ARG_TOKEN_RLAMC_BINGO, RLAMC_VALUE_INT, 0, RLAMC_MAX_BINGO_SEEDS, depth},
      {ARG_TOKEN_RLAMC_BINGO_BAG, RLAMC_VALUE_INT, 1, RLAMC_MAX_BINGO_BAG,
       depth},
      {ARG_TOKEN_RLAMC_SPLITS, RLAMC_VALUE_BOOL, 0, 1, depth},
      {ARG_TOKEN_RLAMC_SEARCH, RLAMC_VALUE_SEARCH, 0, 1, depth},
      {ARG_TOKEN_RLAMC_K, RLAMC_VALUE_INT, 1, RLAMC_MAX_CANDIDATES, depth},
      {ARG_TOKEN_RLAMC_MARGIN, RLAMC_VALUE_INT, 0, RLAMC_MAX_MARGIN, depth},
  };
  for (size_t option_idx = 0; error_stack_is_empty(error_stack) &&
                              option_idx < sizeof(options) / sizeof(options[0]);
       option_idx++) {
    config_load_rlamc_option(config, &rlamc_args, options[option_idx].arg_token,
                             options[option_idx].kind, options[option_idx].min,
                             options[option_idx].max,
                             options[option_idx].max_count, error_stack);
  }
  bool p1_enabled = config->p1_sim_rlamc.enabled;
  bool p2_enabled = config->p2_sim_rlamc.enabled;
  if (config_get_parg_value(config, ARG_TOKEN_RLAMC, 0) != NULL) {
    p1_enabled = rlamc_args.enabled;
    p2_enabled = rlamc_args.enabled;
  }
  config_load_bool(config, ARG_TOKEN_P1_RLAMC, &p1_enabled, error_stack);
  config_load_bool(config, ARG_TOKEN_P2_RLAMC, &p2_enabled, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config->sim_rlamc = rlamc_args;
  config->p1_sim_rlamc = rlamc_args;
  config->p2_sim_rlamc = rlamc_args;
  config->p1_sim_rlamc.enabled = p1_enabled;
  config->p2_sim_rlamc.enabled = p2_enabled;
}

// Loads -lamc, the per-player -lamc1 and -lamc2, which default to it, and the
// LAMC settings, which set the run-wide ones and both players' alike, as
// config_load_rlamc does RLAMC's.
static void config_load_lamc(Config *config, ErrorStack *error_stack) {
  // Loaded into copies and kept only once every value loads, stopping at
  // the first refused value so that the options after it are not reported
  // as malformed. A command that a later option refuses is undone by
  // config_load_command (ConfigRolloutState).
  bool sim_lamc = config->sim_lamc;
  bool p1_sim_lamc = config->p1_sim_lamc;
  bool p2_sim_lamc = config->p2_sim_lamc;
  config_load_bool(config, ARG_TOKEN_LAMC, &sim_lamc, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  if (config_get_parg_value(config, ARG_TOKEN_LAMC, 0) != NULL) {
    p1_sim_lamc = sim_lamc;
    p2_sim_lamc = sim_lamc;
  }
  config_load_bool(config, ARG_TOKEN_P1_LAMC, &p1_sim_lamc, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_bool(config, ARG_TOKEN_P2_LAMC, &p2_sim_lamc, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  LamcArgs args = config->lamc_args;
  const struct {
    arg_token_t arg_token;
    int min;
    int max;
    int *value;
  } int_options[] = {
      {ARG_TOKEN_LAMC_POOL, 2, LAMC_MAX_POOL_SIZE, &args.pool_size},
      {ARG_TOKEN_LAMC_KEEP, 1, LAMC_MAX_KEEP, &args.keep},
      {ARG_TOKEN_LAMC_SEED_PLAYS, 1, LAMC_MAX_POOL_SIZE, &args.seed_plays},
      {ARG_TOKEN_LAMC_SHALLOW, 1, LAMC_MAX_SHALLOW_SAMPLES,
       &args.shallow_samples},
      {ARG_TOKEN_LAMC_ROUNDS, 1, LAMC_MAX_ROUNDS, &args.max_rounds},
      {ARG_TOKEN_LAMC_STABLE, 1, LAMC_MAX_ROUNDS, &args.stable_rounds},
      {ARG_TOKEN_LAMC_UNIVERSE, 2, LAMC_MAX_UNIVERSE, &args.max_universe},
      {ARG_TOKEN_LAMC_EVALUATED, 2, LAMC_MAX_EVALUATED, &args.max_evaluated},
      {ARG_TOKEN_LAMC_FINALISTS, 0, LAMC_MAX_POOL_SIZE, &args.num_finalists},
      {ARG_TOKEN_LAMC_MAX_BAG, 0, LAMC_MAX_BAG, &args.max_bag},
      {ARG_TOKEN_LAMC_STATIC_FINALISTS, 0, LAMC_MAX_POOL_SIZE,
       &args.static_finalists},
  };
  for (size_t option_idx = 0;
       option_idx < sizeof(int_options) / sizeof(int_options[0]);
       option_idx++) {
    config_load_int(config, int_options[option_idx].arg_token,
                    int_options[option_idx].min, int_options[option_idx].max,
                    int_options[option_idx].value, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }
  const struct {
    arg_token_t arg_token;
    double min;
    double max;
    double *value;
  } double_options[] = {
      {ARG_TOKEN_LAMC_EXPLORE, 0.01, 0.95, &args.explore_share},
      {ARG_TOKEN_LAMC_LENGTH, 0.01, 100.0, &args.length_scale},
      {ARG_TOKEN_LAMC_BETA, 0.0, 100.0, &args.ucb_beta},
  };
  for (size_t option_idx = 0;
       option_idx < sizeof(double_options) / sizeof(double_options[0]);
       option_idx++) {
    config_load_double(config, double_options[option_idx].arg_token,
                       double_options[option_idx].min,
                       double_options[option_idx].max,
                       double_options[option_idx].value, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }
  config_load_bool(config, ARG_TOKEN_LAMC_REFINE, &args.refine, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_bool(config, ARG_TOKEN_LAMC_TWINS, &args.skip_twins, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  const char *features =
      config_get_parg_value(config, ARG_TOKEN_LAMC_FEATURES, 0);
  if (features) {
    bool active[NUMBER_OF_PLAY_FEATURES];
    play_feature_parse_set(features, active, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    memcpy(args.features, active, sizeof(active));
  }
  config->sim_lamc = sim_lamc;
  config->p1_sim_lamc = p1_sim_lamc;
  config->p2_sim_lamc = p2_sim_lamc;
  config->lamc_args = args;
  config->p1_lamc_args = args;
  config->p2_lamc_args = args;
  // A value the user gives is theirs: RLAMC's own defaults no longer apply.
  if (config_get_parg_value(config, ARG_TOKEN_LAMC_ROUNDS, 0) != NULL) {
    config->lamc_max_rounds_set = true;
  }
  if (config_get_parg_value(config, ARG_TOKEN_LAMC_EVALUATED, 0) != NULL) {
    config->lamc_max_evaluated_set = true;
  }
  if (config_get_parg_value(config, ARG_TOKEN_LAMC_FINALISTS, 0) != NULL) {
    config->lamc_num_finalists_set = true;
  }
}

// Loads the LAMC, recursive search, rollout finish and autoplay static bag
// options (see config_load_data, which is at the function size limit).
static void config_load_rollout_search(Config *config,
                                       ErrorStack *error_stack) {
  config_load_lamc(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_rlamc(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_int(config, ARG_TOKEN_AUTOPLAY_STATIC_BAG, 0,
                  CONFIG_MAX_AUTOPLAY_STATIC_BAG, &config->autoplay_static_bag,
                  error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_bool(config, ARG_TOKEN_SIM_FINISH, &config->sim_finish,
                   error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  if (config_get_parg_value(config, ARG_TOKEN_SIM_FINISH, 0) != NULL) {
    config->p1_sim_finish = config->sim_finish;
    config->p2_sim_finish = config->sim_finish;
  }
  config_load_bool(config, ARG_TOKEN_P1_SIM_FINISH, &config->p1_sim_finish,
                   error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_bool(config, ARG_TOKEN_P2_SIM_FINISH, &config->p2_sim_finish,
                   error_stack);
}

// Assumes all args are parsed and correctly set in pargs.
// Loads -sbagcycle and the per-player -sbc1 and -sbc2, which default to it.
static void config_load_sim_bag_cycle(Config *config, ErrorStack *error_stack) {
  config_load_bool(config, ARG_TOKEN_SIM_BAG_CYCLE, &config->sim_bag_cycle,
                   error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  if (config_get_parg_value(config, ARG_TOKEN_SIM_BAG_CYCLE, 0) != NULL) {
    config->p1_sim_bag_cycle = config->sim_bag_cycle;
    config->p2_sim_bag_cycle = config->sim_bag_cycle;
  }
  config_load_bool(config, ARG_TOKEN_P1_SIM_BAG_CYCLE,
                   &config->p1_sim_bag_cycle, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_bool(config, ARG_TOKEN_P2_SIM_BAG_CYCLE,
                   &config->p2_sim_bag_cycle, error_stack);
}

// Loads the board display options: color, tile glyphs, border, column
// labels and the on-turn marker, color and score style.
static void config_load_board_display(Config *config, ErrorStack *error_stack) {
  // Board color

  const char *board_color_str =
      config_get_parg_value(config, ARG_TOKEN_BOARD_COLOR, 0);
  if (board_color_str) {
    if (has_iprefix(board_color_str, GAME_STRING_BOARD_COLOR_NONE_STRING)) {
      config->game_string_options->board_color = GAME_STRING_BOARD_COLOR_NONE;
    } else if (has_iprefix(board_color_str,
                           GAME_STRING_BOARD_COLOR_ANSI_STRING)) {
      config->game_string_options->board_color = GAME_STRING_BOARD_COLOR_ANSI;
    } else if (has_iprefix(board_color_str,
                           GAME_STRING_BOARD_COLOR_XTERM_256_STRING)) {
      config->game_string_options->board_color =
          GAME_STRING_BOARD_COLOR_XTERM_256;
    } else if (has_iprefix(board_color_str,
                           GAME_STRING_BOARD_COLOR_TRUECOLOR_STRING)) {
      config->game_string_options->board_color =
          GAME_STRING_BOARD_COLOR_TRUECOLOR;
    } else {
      error_stack_push(
          error_stack, ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_BOARD_COLOR,
          get_formatted_string("invalid board color: %s", board_color_str));
      return;
    }
  }

  // Board tile glyphs

  const char *board_tiles_str =
      config_get_parg_value(config, ARG_TOKEN_BOARD_TILE_GLYPHS, 0);
  if (board_tiles_str) {
    if (strings_iequal(board_tiles_str, "primary")) {
      config->game_string_options->board_tile_glyphs =
          GAME_STRING_BOARD_TILE_GLYPHS_PRIMARY;
    } else if (strings_iequal(board_tiles_str, "alt")) {
      config->game_string_options->board_tile_glyphs =
          GAME_STRING_BOARD_TILE_GLYPHS_ALT;
    } else {
      error_stack_push(
          error_stack, ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_BOARD_TILES,
          get_formatted_string("invalid board tiles: %s", board_tiles_str));
      return;
    }
  }

  // Board border

  const char *board_border_str =
      config_get_parg_value(config, ARG_TOKEN_BOARD_BORDER, 0);
  if (board_border_str) {
    if (strings_iequal(board_border_str, "ascii")) {
      config->game_string_options->board_border =
          GAME_STRING_BOARD_BORDER_ASCII;
    } else if (strings_iequal(board_border_str, "box")) {
      config->game_string_options->board_border =
          GAME_STRING_BOARD_BORDER_BOX_DRAWING;
    } else {
      error_stack_push(
          error_stack, ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_BOARD_BORDER,
          get_formatted_string("invalid board border: %s", board_border_str));
      return;
    }
  }

  // Board column labels

  const char *board_columns_str =
      config_get_parg_value(config, ARG_TOKEN_BOARD_COLUMN_LABEL, 0);
  if (board_columns_str) {
    if (strings_iequal(board_columns_str, "ascii")) {
      config->game_string_options->board_column_label =
          GAME_STRING_BOARD_COLUMN_LABEL_ASCII;
    } else if (strings_iequal(board_columns_str, "fullwidth")) {
      config->game_string_options->board_column_label =
          GAME_STRING_BOARD_COLUMN_LABEL_FULLWIDTH;
    } else {
      error_stack_push(
          error_stack, ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_BOARD_COLUMNS,
          get_formatted_string("invalid board columns: %s", board_columns_str));
      return;
    }
  }

  // On-turn marker

  const char *on_turn_marker_str =
      config_get_parg_value(config, ARG_TOKEN_ON_TURN_MARKER, 0);
  if (on_turn_marker_str) {
    if (strings_iequal(on_turn_marker_str, "ascii")) {
      config->game_string_options->on_turn_marker =
          GAME_STRING_ON_TURN_MARKER_ASCII;
    } else if (strings_iequal(on_turn_marker_str, "arrowhead")) {
      config->game_string_options->on_turn_marker =
          GAME_STRING_ON_TURN_MARKER_ARROWHEAD;
    } else {
      error_stack_push(error_stack,
                       ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ON_TURN_MARKER,
                       get_formatted_string("invalid on-turn marker: %s",
                                            on_turn_marker_str));
      return;
    }
  }

  // On-turn color

  const char *on_turn_color_str =
      config_get_parg_value(config, ARG_TOKEN_ON_TURN_COLOR, 0);
  if (on_turn_color_str) {
    if (strings_iequal(on_turn_color_str, "none")) {
      config->game_string_options->on_turn_color =
          GAME_STRING_ON_TURN_COLOR_NONE;
    } else if (strings_iequal(on_turn_color_str, "green")) {
      config->game_string_options->on_turn_color =
          GAME_STRING_ON_TURN_COLOR_ANSI_GREEN;
    } else {
      error_stack_push(
          error_stack, ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ON_TURN_COLOR,
          get_formatted_string("invalid on-turn color: %s", on_turn_color_str));
      return;
    }
  }

  // On-turn score style

  const char *on_turn_score_str =
      config_get_parg_value(config, ARG_TOKEN_ON_TURN_SCORE_STYLE, 0);
  if (on_turn_score_str) {
    if (strings_iequal(on_turn_score_str, "normal")) {
      config->game_string_options->on_turn_score_style =
          GAME_STRING_ON_TURN_SCORE_NORMAL;
    } else if (strings_iequal(on_turn_score_str, "bold")) {
      config->game_string_options->on_turn_score_style =
          GAME_STRING_ON_TURN_SCORE_BOLD;
    } else {
      error_stack_push(
          error_stack,
          ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ON_TURN_SCORE_STYLE,
          get_formatted_string("invalid on-turn score style: %s",
                               on_turn_score_str));
      return;
    }
  }
}

// Loads one of the cube player options into the styles of the players from
// first_player_index to last_player_index.
static void config_load_cube_style(Config *config, const arg_token_t arg_token,
                                   const int first_player_index,
                                   const int last_player_index,
                                   ErrorStack *error_stack) {
  const char *style_str = config_get_parg_value(config, arg_token, 0);
  if (style_str == NULL) {
    return;
  }
  CubeStyle style = {.type = CUBE_STYLE_MIXED};
  cube_style_load(style_str, &style, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  for (int player_index = first_player_index; player_index <= last_player_index;
       player_index++) {
    config->cube_styles[player_index] = style;
  }
}

// How the players play the cube: -cubeplayer sets both, and -cubeplayer1 and
// -cubeplayer2 then set one.
static void config_load_cube_styles(Config *config, ErrorStack *error_stack) {
  config_load_cube_style(config, ARG_TOKEN_CUBE_PLAYER, 0, 1, error_stack);
  config_load_cube_style(config, ARG_TOKEN_P1_CUBE_PLAYER, 0, 0, error_stack);
  config_load_cube_style(config, ARG_TOKEN_P2_CUBE_PLAYER, 1, 1, error_stack);
  const char *compared_styles_str =
      config_get_parg_value(config, ARG_TOKEN_CUBE_STYLES, 0);
  if (compared_styles_str != NULL) {
    cube_style_list_load(compared_styles_str, &config->compared_cube_styles,
                         error_stack);
  }
}

// How far inferences trust the opponent's use of the cube: -icube sets the
// run-wide trust and both players', and -icube1 and -icube2 then set one's.
static void config_load_inference_cube_trust(Config *config,
                                             ErrorStack *error_stack) {
  if (config_get_parg_value(config, ARG_TOKEN_INFERENCE_CUBE, 0)) {
    config_load_double(config, ARG_TOKEN_INFERENCE_CUBE, 0, 1,
                       &config->inference_cube_trust, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    config->player_inference_cube_trust[0] = config->inference_cube_trust;
    config->player_inference_cube_trust[1] = config->inference_cube_trust;
  }
  config_load_double(config, ARG_TOKEN_P1_INFERENCE_CUBE, 0, 1,
                     &config->player_inference_cube_trust[0], error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_double(config, ARG_TOKEN_P2_INFERENCE_CUBE, 0, 1,
                     &config->player_inference_cube_trust[1], error_stack);
}

// Loads the cube option, which a game that has yet to start takes at once.
static void config_load_cube_limit(Config *config, ErrorStack *error_stack) {
  if (!config_get_parg_value(config, ARG_TOKEN_CUBE, 0)) {
    return;
  }
  int cube_limit = CUBE_LIMIT_OFF;
  config_load_int(config, ARG_TOKEN_CUBE, CUBE_LIMIT_OFF, CUBE_MAX_LIMIT,
                  &cube_limit, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  if (!cube_limit_is_valid(cube_limit)) {
    error_stack_push(
        error_stack, ERROR_STATUS_INVALID_CUBE_LIMIT,
        get_formatted_string("the doubling cube's limit must be 0 or a power "
                             "of two from %d to %d, but got %d",
                             CUBE_MIN_LIMIT, CUBE_MAX_LIMIT, cube_limit));
    return;
  }
  config->cube_limit = cube_limit;
  if (game_history_get_num_events(config->game_history) == 0 &&
      game_history_get_last_offer(config->game_history) == CUBE_OFFER_NONE) {
    game_history_set_cube_limit(config->game_history, cube_limit);
  }
}

void config_load_data(Config *config, ErrorStack *error_stack) {
  const char *new_path = config_get_parg_value(config, ARG_TOKEN_DATA_PATH, 0);
  if (new_path) {
    free(config->data_paths);
    config->data_paths = string_duplicate(new_path);
  }
  autoplay_results_set_data_paths(config->autoplay_results, config->data_paths);
  // Exec Mode

  const char *new_exec_mode_str =
      config_get_parg_value(config, ARG_TOKEN_EXEC_MODE, 0);
  if (new_exec_mode_str) {
    exec_mode_t new_exec_mode = get_exec_mode_type_from_name(new_exec_mode_str);
    if (new_exec_mode == EXEC_MODE_UNKNOWN) {
      error_stack_push(error_stack,
                       ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_EXEC_MODE,
                       get_formatted_string("unrecognized exec mode: %s",
                                            new_exec_mode_str));
      return;
    }
    config->exec_mode = new_exec_mode;
  }

  // Int values

  config_load_int(config, ARG_TOKEN_BINGO_BONUS, INT_MIN, INT_MAX,
                  &config->bingo_bonus, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_int(config, ARG_TOKEN_CHALLENGE_BONUS, 0, INT_MAX,
                  &config->challenge_bonus, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_cube_limit(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_cube_styles(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_inference_cube_trust(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  const char *gcg_scores_str =
      config_get_parg_value(config, ARG_TOKEN_GCG_SCORES, 0);
  if (gcg_scores_str) {
    if (has_iprefix(gcg_scores_str, GCG_SCORES_RECORDED_STRING)) {
      config->gcg_scores = GCG_SCORES_RECORDED;
    } else if (has_iprefix(gcg_scores_str, GCG_SCORES_STRICT_STRING)) {
      config->gcg_scores = GCG_SCORES_STRICT;
    } else {
      error_stack_push(
          error_stack, ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG,
          get_formatted_string("unrecognized GCG scores setting '%s': use '%s' "
                               "or '%s'",
                               gcg_scores_str, GCG_SCORES_RECORDED_STRING,
                               GCG_SCORES_STRICT_STRING));
      return;
    }
  }

  config_load_int(config, ARG_TOKEN_PLIES, 0, MAX_PLIES, &config->plies,
                  error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_int(config, ARG_TOKEN_SHPLIES, 1, MAX_PLIES, &config->shplies,
                  error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_bool(config, ARG_TOKEN_SHOW_BU, &config->show_bu, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  if (config_get_parg_value(config, ARG_TOKEN_ENDGAME_PLIES, 0)) {
    config_load_int(config, ARG_TOKEN_ENDGAME_PLIES, 1, MAX_VARIANT_LENGTH,
                    &config->endgame_plies, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    config->endgame_plies_set = true;
  }

  config_load_int(config, ARG_TOKEN_ENDGAME_TOP_K, 1, MAX_ENDGAME_DISPLAY_PVS,
                  &config->endgame_top_k, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_bool(config, ARG_TOKEN_ENDGAME_BEST_REPLY,
                   &config->endgame_best_reply_shortcuts, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_double(config, ARG_TOKEN_ENDGAME_TIME_LIMIT, 0, 1e9,
                     &config->endgame_time_limit_seconds, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_double(config, ARG_TOKEN_PEG_TIME_LIMIT, 0, 1e9,
                     &config->peg_time_limit_seconds, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_peg_stage_top_k(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_peg_plies(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_int(config, ARG_TOKEN_PEG_STRIDE, 0, INT_MAX,
                  &config->peg_scenario_stride, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_int(config, ARG_TOKEN_PEG_OUT_WIDTH, 0, INT_MAX,
                  &config->peg_out_width, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_int(config, ARG_TOKEN_PEG_OUT_LINES, 0, INT_MAX,
                  &config->peg_out_lines, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_bool(config, ARG_TOKEN_PEG_PESSIMISTIC, &config->peg_pessimistic,
                   error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_bool(config, ARG_TOKEN_PEG_SPREAD, &config->peg_rank_spread,
                   error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_bool(config, ARG_TOKEN_PEG_NESTED, &config->peg_nested,
                   error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_bool(config, ARG_TOKEN_PEG_JSON, &config->peg_json, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_bool(config, ARG_TOKEN_PEG_OUTCOMES, &config->peg_show_outcomes,
                   error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // PEG "never prune" list persists across commands (pargs reset each parse).
  // Update only when given this parse; an empty value or "-" clears the
  // restriction.
  // -pnoprune was removed: the moves to protect are now the peg command's
  // second argument, which lasts one solve rather than outliving the position.
  if (config_get_parg_num_set_values(config, ARG_TOKEN_PEG_NOPRUNE) > 0) {
    error_stack_push(
        error_stack, ERROR_STATUS_PEG_NOPRUNE_REMOVED,
        string_duplicate("-pnoprune was removed: give the moves to protect as "
                         "peg's second argument, e.g. peg leaves1 8D.WORD"));
    return;
  }

  config_load_int(config, ARG_TOKEN_NUMBER_OF_PLAYS, 1, INT_MAX,
                  &config->num_plays, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_int(config, ARG_TOKEN_MAX_NUMBER_OF_DISPLAY_PLAYS, 1, INT_MAX,
                  &config->max_num_display_plays, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_uint64(config, ARG_TOKEN_MAX_ITERATIONS, 1,
                     &config->max_iterations, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_uint64(config, ARG_TOKEN_MOVEGEN_LIMIT, 0, &config->movegen_limit,
                     error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_uint64(config, ARG_TOKEN_MIN_PLAY_ITERATIONS, 1,
                     &config->min_play_iterations, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  if (config_get_parg_value(config, ARG_TOKEN_MIN_PLAY_ITERATIONS, 0) != NULL) {
    config->min_play_iterations_set = true;
  }

  config_load_int(config, ARG_TOKEN_NUMBER_OF_THREADS, 1, MAX_THREADS,
                  &config->num_threads, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_int(config, ARG_TOKEN_PRINT_INTERVAL, 0, INT_MAX,
                  &config->print_interval, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_double(config, ARG_TOKEN_TIME_LIMIT, 0, 1e9,
                     &config->time_limit_seconds, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  if (config_get_parg_value(config, ARG_TOKEN_TIME_LIMIT, 0) != NULL) {
    config->time_limit_set = true;
  }

  // Double values

  const char *new_stop_cond_str =
      config_get_parg_value(config, ARG_TOKEN_STOP_COND_PCT, 0);
  if (new_stop_cond_str && has_iprefix(new_stop_cond_str, "none")) {
    config->stop_cond_pct = 1000;
  } else {
    config_load_double(config, ARG_TOKEN_STOP_COND_PCT, 1e-10, 100 - 1e-10,
                       &config->stop_cond_pct, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }

  const char *new_eq_margin_inference_double =
      config_get_parg_value(config, ARG_TOKEN_INFERENCE_MARGIN, 0);
  if (new_eq_margin_inference_double) {
    double eq_margin_inference_double = 0;
    config_load_double(config, ARG_TOKEN_INFERENCE_MARGIN, 0, EQUITY_MAX_DOUBLE,
                       &eq_margin_inference_double, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    config->eq_margin_inference = double_to_equity(eq_margin_inference_double);
  }

  config_load_bool(config, ARG_TOKEN_INFERENCE_CARRY, &config->inference_carry,
                   error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_table_setting(config, ARG_TOKEN_INFERENCE_BELIEF,
                            &config->inference_belief,
                            &config->inference_belief_auto, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_bool(config, ARG_TOKEN_INFERENCE_STEER, &config->inference_steer,
                   error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_int(config, ARG_TOKEN_INFERENCE_STEER_RACKS,
                  INFERENCE_STEER_MIN_RACKS, INFERENCE_STEER_MAX_RACKS,
                  &config->inference_steer_racks, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_int(config, ARG_TOKEN_INFERENCE_STEER_ROLLOUTS, 1,
                  INFERENCE_STEER_MAX_ROLLOUTS,
                  &config->inference_steer_rollouts, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_int(config, ARG_TOKEN_INFERENCE_STEER_BAG, 1,
                  INFERENCE_STEER_MAX_MAX_BAG, &config->inference_steer_max_bag,
                  error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_steer_both_players(config);

  const char *new_eq_margin_movegen =
      config_get_parg_value(config, ARG_TOKEN_MOVEGEN_MARGIN, 0);
  if (new_eq_margin_movegen) {
    double eq_margin_movegen = NAN;
    config_load_double(config, ARG_TOKEN_MOVEGEN_MARGIN, 0, EQUITY_MAX_DOUBLE,
                       &eq_margin_movegen, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    config->eq_margin_movegen = double_to_equity(eq_margin_movegen);
  }

  config_load_double(config, ARG_TOKEN_TT_FRACTION_OF_MEM, 0, 1,
                     &config->tt_fraction_of_mem, error_stack);

  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // Game variant

  const char *new_game_variant_str =
      config_get_parg_value(config, ARG_TOKEN_GAME_VARIANT, 0);
  config_load_game_variant(config, new_game_variant_str, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // Game pairs

  config_load_bool(config, ARG_TOKEN_USE_GAME_PAIRS, &config->use_game_pairs,
                   error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_bool(config, ARG_TOKEN_USE_SMALL_PLAYS, &config->use_small_plays,
                   error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // Sim with inference

  config_load_bool(config, ARG_TOKEN_SIM_WITH_INFERENCE,
                   &config->sim_with_inference, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_bool(config, ARG_TOKEN_SIM_MARGIN_FORECAST,
                   &config->sim_margin_forecast, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // Use heatmaps

  config_load_bool(config, ARG_TOKEN_USE_HEAT_MAP, &config->use_heat_map,
                   error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // Human readable

  config_load_bool(config, ARG_TOKEN_HUMAN_READABLE, &config->human_readable,
                   error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // Show mistakes

  config_load_bool(config, ARG_TOKEN_SHOW_MISTAKES, &config->show_mistakes,
                   error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_int(config, ARG_TOKEN_ANALYZE_PEG_MAX_BAG, 0, PEG_MAX_BAG,
                  &config->analyze_peg_max_bag, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_bool(config, ARG_TOKEN_ANALYZE_ENDGAME_SPREAD,
                   &config->analyze_endgame_spread, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_int(config, ARG_TOKEN_ANALYZE_RLAMC_MAX_BAG, 0,
                  CONFIG_ANALYZE_RLAMC_MAX_BAG_LIMIT,
                  &config->analyze_rlamc_max_bag, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // Print boards

  config_load_bool(config, ARG_TOKEN_PRINT_BOARDS, &config->print_boards,
                   error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // Print on finish

  config_load_bool(config, ARG_TOKEN_PRINT_ON_FINISH, &config->print_on_finish,
                   error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // Show game with moves

  config_load_bool(config, ARG_TOKEN_SHOW_GAME_WITH_MOVES,
                   &config->show_game_with_moves, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // Show prompt

  config_load_bool(config, ARG_TOKEN_SHOW_PROMPT, &config->show_prompt,
                   error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // Save settings

  config_load_bool(config, ARG_TOKEN_SAVE_SETTINGS, &config->save_settings,
                   error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // Settings version: only checked. A saved file's stale settings are dropped
  // before its line is run (config_upgrade_settings_line).
  int settings_version = CONFIG_SETTINGS_VERSION;
  config_load_int(config, ARG_TOKEN_SETTINGS_VERSION, 1,
                  CONFIG_SETTINGS_VERSION, &settings_version, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // Autosave GCG
  config_load_bool(config, ARG_TOKEN_AUTOSAVE_GCG, &config->autosave_gcg,
                   error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // FG required
  config_load_bool(config, ARG_TOKEN_FG_REQUIRED, &config->fg_required,
                   error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_board_display(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // Pretty mode - sets multiple board options at once

  bool pretty_mode = false;
  config_load_bool(config, ARG_TOKEN_PRETTY, &pretty_mode, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  if (pretty_mode) {
    config->print_boards = true;
    config->game_string_options->board_color = GAME_STRING_BOARD_COLOR_ANSI;
    config->game_string_options->board_tile_glyphs =
        GAME_STRING_BOARD_TILE_GLYPHS_ALT;
    config->game_string_options->board_border =
        GAME_STRING_BOARD_BORDER_BOX_DRAWING;
    config->game_string_options->board_column_label =
        GAME_STRING_BOARD_COLUMN_LABEL_FULLWIDTH;
    config->game_string_options->on_turn_marker =
        GAME_STRING_ON_TURN_MARKER_ARROWHEAD;
    config->game_string_options->on_turn_color =
        GAME_STRING_ON_TURN_COLOR_ANSI_GREEN;
    game_string_options_fit_output(config->game_string_options);
  }

  const char *write_buffer_size_str =
      config_get_parg_value(config, ARG_TOKEN_WRITE_BUFFER_SIZE, 0);
  if (write_buffer_size_str) {
    int write_buffer_size = 0;
    config_load_int(config, ARG_TOKEN_WRITE_BUFFER_SIZE, 1, INT_MAX,
                    &write_buffer_size, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    autoplay_results_set_write_buffer_size(config->autoplay_results,
                                           (size_t)write_buffer_size);
  }

  // Seed

  if (config_get_parg_value(config, ARG_TOKEN_RANDOM_SEED, 0)) {
    config_load_uint64(config, ARG_TOKEN_RANDOM_SEED, 0, &config->seed,
                       error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  } else {
    config->seed++;
  }

  // Board layout
  const char *new_board_layout_name =
      config_get_parg_value(config, ARG_TOKEN_BOARD_LAYOUT, 0);
  config_load_board_layout(config, new_board_layout_name, false, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  const char *sampling_rule =
      config_get_parg_value(config, ARG_TOKEN_SAMPLING_RULE, 0);
  if (sampling_rule) {
    config_load_sampling_rule(config, sampling_rule, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }

  const char *threshold = config_get_parg_value(config, ARG_TOKEN_THRESHOLD, 0);
  if (threshold) {
    config_load_threshold(config, threshold, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }

  const char *cutoff = config_get_parg_value(config, ARG_TOKEN_CUTOFF, 0);
  if (cutoff) {
    double user_cutoff = 0;
    config_load_double(config, ARG_TOKEN_CUTOFF, 0, 100, &user_cutoff,
                       error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    config->cutoff = convert_user_cutoff_to_cutoff(user_cutoff);
  }

  config_load_prune_options(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_utility_weights(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // Per-player sim options (global overwrites p1/p2 if user provided it, then
  // per-player tokens override)

  if (config_get_parg_value(config, ARG_TOKEN_PLIES, 0) != NULL) {
    config->p1_sim_plies = config->plies;
    config->p2_sim_plies = config->plies;
  }
  config_load_int(config, ARG_TOKEN_P1_SIM_PLIES, 0, MAX_PLIES,
                  &config->p1_sim_plies, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_int(config, ARG_TOKEN_P2_SIM_PLIES, 0, MAX_PLIES,
                  &config->p2_sim_plies, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  if (config_get_parg_value(config, ARG_TOKEN_NUMBER_OF_PLAYS, 0) != NULL) {
    config->p1_num_plays = config->num_plays;
    config->p2_num_plays = config->num_plays;
  }
  config_load_int(config, ARG_TOKEN_P1_NUM_PLAYS, 1, INT_MAX,
                  &config->p1_num_plays, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_int(config, ARG_TOKEN_P2_NUM_PLAYS, 1, INT_MAX,
                  &config->p2_num_plays, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  if (config_get_parg_value(config, ARG_TOKEN_STOP_COND_PCT, 0) != NULL) {
    config->p1_stop_cond_pct = config->stop_cond_pct;
    config->p2_stop_cond_pct = config->stop_cond_pct;
  }
  const char *p1_stop_cond_str =
      config_get_parg_value(config, ARG_TOKEN_P1_STOP_COND_PCT, 0);
  if (p1_stop_cond_str && has_iprefix(p1_stop_cond_str, "none")) {
    config->p1_stop_cond_pct = 1000;
  } else {
    config_load_double(config, ARG_TOKEN_P1_STOP_COND_PCT, 1e-10, 100 - 1e-10,
                       &config->p1_stop_cond_pct, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }
  const char *p2_stop_cond_str =
      config_get_parg_value(config, ARG_TOKEN_P2_STOP_COND_PCT, 0);
  if (p2_stop_cond_str && has_iprefix(p2_stop_cond_str, "none")) {
    config->p2_stop_cond_pct = 1000;
  } else {
    config_load_double(config, ARG_TOKEN_P2_STOP_COND_PCT, 1e-10, 100 - 1e-10,
                       &config->p2_stop_cond_pct, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }

  if (config_get_parg_value(config, ARG_TOKEN_MAX_ITERATIONS, 0) != NULL) {
    config->p1_max_iterations = config->max_iterations;
    config->p2_max_iterations = config->max_iterations;
  }
  config_load_uint64(config, ARG_TOKEN_P1_MAX_ITERATIONS, 1,
                     &config->p1_max_iterations, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_uint64(config, ARG_TOKEN_P2_MAX_ITERATIONS, 1,
                     &config->p2_max_iterations, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  if (config_get_parg_value(config, ARG_TOKEN_MIN_PLAY_ITERATIONS, 0) != NULL) {
    config->p1_min_play_iterations = config->min_play_iterations;
    config->p2_min_play_iterations = config->min_play_iterations;
    config->p1_min_play_iterations_set = true;
    config->p2_min_play_iterations_set = true;
  }
  // Kept only once both load: a refused per-player value sets neither
  // player's own value (a shared value given before it is already set).
  uint64_t p1_min_play_iterations = config->p1_min_play_iterations;
  uint64_t p2_min_play_iterations = config->p2_min_play_iterations;
  config_load_uint64(config, ARG_TOKEN_P1_MIN_PLAY_ITERATIONS, 1,
                     &p1_min_play_iterations, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_uint64(config, ARG_TOKEN_P2_MIN_PLAY_ITERATIONS, 1,
                     &p2_min_play_iterations, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config->p1_min_play_iterations = p1_min_play_iterations;
  config->p2_min_play_iterations = p2_min_play_iterations;
  if (config_get_parg_value(config, ARG_TOKEN_P1_MIN_PLAY_ITERATIONS, 0) !=
      NULL) {
    config->p1_min_play_iterations_set = true;
  }
  if (config_get_parg_value(config, ARG_TOKEN_P2_MIN_PLAY_ITERATIONS, 0) !=
      NULL) {
    config->p2_min_play_iterations_set = true;
  }

  if (config_get_parg_value(config, ARG_TOKEN_SIM_WITH_INFERENCE, 0) != NULL) {
    config->p1_sim_with_inference = config->sim_with_inference;
    config->p2_sim_with_inference = config->sim_with_inference;
  }
  config_load_int(config, ARG_TOKEN_PAT_LABEL_PLIES, 1, PAT_MAX_LABEL_PLIES,
                  &config->pat_label_plies, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_bool(config, ARG_TOKEN_P1_SIM_WITH_INFERENCE,
                   &config->p1_sim_with_inference, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_bool(config, ARG_TOKEN_P2_SIM_WITH_INFERENCE,
                   &config->p2_sim_with_inference, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  if (config_get_parg_value(config, ARG_TOKEN_SIM_MARGIN_FORECAST, 0) != NULL) {
    config->p1_sim_margin_forecast = config->sim_margin_forecast;
    config->p2_sim_margin_forecast = config->sim_margin_forecast;
  }
  config_load_bool(config, ARG_TOKEN_P1_SIM_MARGIN_FORECAST,
                   &config->p1_sim_margin_forecast, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_bool(config, ARG_TOKEN_P2_SIM_MARGIN_FORECAST,
                   &config->p2_sim_margin_forecast, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_sim_bag_cycle(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_bool(config, ARG_TOKEN_SIM_TIME_LIMIT_INCLUDES_INFERENCE,
                   &config->sim_time_limit_includes_inference, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_rollout_search(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_table_setting(config, ARG_TOKEN_SIM_CENSUS_ROLLOUT,
                            &config->sim_census_rollout,
                            &config->sim_census_rollout_auto, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  if (config_get_parg_value(config, ARG_TOKEN_TIME_LIMIT, 0) != NULL) {
    config->p1_time_limit_seconds = config->time_limit_seconds;
    config->p2_time_limit_seconds = config->time_limit_seconds;
    config->p1_time_limit_set = true;
    config->p2_time_limit_set = true;
  }
  // Kept only once both load: a refused per-player value sets neither
  // player's own value (a shared value given before it is already set).
  double p1_time_limit_seconds = config->p1_time_limit_seconds;
  double p2_time_limit_seconds = config->p2_time_limit_seconds;
  config_load_double(config, ARG_TOKEN_P1_TIME_LIMIT, 0, 1e9,
                     &p1_time_limit_seconds, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_double(config, ARG_TOKEN_P2_TIME_LIMIT, 0, 1e9,
                     &p2_time_limit_seconds, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config->p1_time_limit_seconds = p1_time_limit_seconds;
  config->p2_time_limit_seconds = p2_time_limit_seconds;
  if (config_get_parg_value(config, ARG_TOKEN_P1_TIME_LIMIT, 0) != NULL) {
    config->p1_time_limit_set = true;
  }
  if (config_get_parg_value(config, ARG_TOKEN_P2_TIME_LIMIT, 0) != NULL) {
    config->p2_time_limit_set = true;
  }

  config_load_movegen_budgets(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_books(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_opening_book(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_double(config, ARG_TOKEN_P1_PLAY_CHOOSER_TIME, -1, 1e12,
                     &config->p1_play_chooser_time_ms, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_double(config, ARG_TOKEN_P2_PLAY_CHOOSER_TIME, -1, 1e12,
                     &config->p2_play_chooser_time_ms, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_play_chooser_settings(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_int(config, ARG_TOKEN_OVERTIME_PENALTY_POINTS, 0, INT_MAX,
                  &config->overtime_penalty_points, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_double(config, ARG_TOKEN_OVERTIME_PERIOD, 1, 1e12,
                     &config->overtime_period_ms, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  if (config_get_parg_value(config, ARG_TOKEN_THRESHOLD, 0) != NULL) {
    config->p1_threshold = config->threshold;
    config->p2_threshold = config->threshold;
  }
  const char *p1_threshold =
      config_get_parg_value(config, ARG_TOKEN_P1_THRESHOLD, 0);
  if (p1_threshold) {
    if (has_iprefix(p1_threshold, BAI_THRESHOLD_NONE_STRING)) {
      config->p1_threshold = BAI_THRESHOLD_NONE;
    } else if (has_iprefix(p1_threshold, BAI_THRESHOLD_GK16_STRING)) {
      config->p1_threshold = BAI_THRESHOLD_GK16;
    } else {
      error_stack_push(error_stack,
                       ERROR_STATUS_CONFIG_LOAD_MALFORMED_THRESHOLD,
                       get_formatted_string("unrecognized threshold type: %s",
                                            p1_threshold));
      return;
    }
  }
  const char *p2_threshold =
      config_get_parg_value(config, ARG_TOKEN_P2_THRESHOLD, 0);
  if (p2_threshold) {
    if (has_iprefix(p2_threshold, BAI_THRESHOLD_NONE_STRING)) {
      config->p2_threshold = BAI_THRESHOLD_NONE;
    } else if (has_iprefix(p2_threshold, BAI_THRESHOLD_GK16_STRING)) {
      config->p2_threshold = BAI_THRESHOLD_GK16;
    } else {
      error_stack_push(error_stack,
                       ERROR_STATUS_CONFIG_LOAD_MALFORMED_THRESHOLD,
                       get_formatted_string("unrecognized threshold type: %s",
                                            p2_threshold));
      return;
    }
  }

  if (config_get_parg_value(config, ARG_TOKEN_SAMPLING_RULE, 0) != NULL) {
    config->p1_sampling_rule = config->sampling_rule;
    config->p2_sampling_rule = config->sampling_rule;
  }
  const char *p1_sampling_rule =
      config_get_parg_value(config, ARG_TOKEN_P1_SAMPLING_RULE, 0);
  if (p1_sampling_rule) {
    if (has_iprefix(p1_sampling_rule, BAI_SAMPLING_RULE_ROUND_ROBIN_STRING)) {
      config->p1_sampling_rule = BAI_SAMPLING_RULE_ROUND_ROBIN;
    } else if (has_iprefix(p1_sampling_rule,
                           BAI_SAMPLING_RULE_TOP_TWO_IDS_STRING)) {
      config->p1_sampling_rule = BAI_SAMPLING_RULE_TOP_TWO_IDS;
    } else {
      error_stack_push(error_stack,
                       ERROR_STATUS_CONFIG_LOAD_MALFORMED_SAMPLING_RULE,
                       get_formatted_string("unrecognized sampling rule: %s",
                                            p1_sampling_rule));
      return;
    }
  }
  const char *p2_sampling_rule =
      config_get_parg_value(config, ARG_TOKEN_P2_SAMPLING_RULE, 0);
  if (p2_sampling_rule) {
    if (has_iprefix(p2_sampling_rule, BAI_SAMPLING_RULE_ROUND_ROBIN_STRING)) {
      config->p2_sampling_rule = BAI_SAMPLING_RULE_ROUND_ROBIN;
    } else if (has_iprefix(p2_sampling_rule,
                           BAI_SAMPLING_RULE_TOP_TWO_IDS_STRING)) {
      config->p2_sampling_rule = BAI_SAMPLING_RULE_TOP_TWO_IDS;
    } else {
      error_stack_push(error_stack,
                       ERROR_STATUS_CONFIG_LOAD_MALFORMED_SAMPLING_RULE,
                       get_formatted_string("unrecognized sampling rule: %s",
                                            p2_sampling_rule));
      return;
    }
  }

  if (config_get_parg_value(config, ARG_TOKEN_INFERENCE_MARGIN, 0) != NULL) {
    config->p1_eq_margin_inference = config->eq_margin_inference;
    config->p2_eq_margin_inference = config->eq_margin_inference;
  }
  const char *new_p1_eq_margin_inference =
      config_get_parg_value(config, ARG_TOKEN_P1_INFERENCE_MARGIN, 0);
  if (new_p1_eq_margin_inference) {
    double p1_eq_margin_inference_double = 0;
    config_load_double(config, ARG_TOKEN_P1_INFERENCE_MARGIN, 0,
                       EQUITY_MAX_DOUBLE, &p1_eq_margin_inference_double,
                       error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    config->p1_eq_margin_inference =
        double_to_equity(p1_eq_margin_inference_double);
  }
  const char *new_p2_eq_margin_inference =
      config_get_parg_value(config, ARG_TOKEN_P2_INFERENCE_MARGIN, 0);
  if (new_p2_eq_margin_inference) {
    double p2_eq_margin_inference_double = 0;
    config_load_double(config, ARG_TOKEN_P2_INFERENCE_MARGIN, 0,
                       EQUITY_MAX_DOUBLE, &p2_eq_margin_inference_double,
                       error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    config->p2_eq_margin_inference =
        double_to_equity(p2_eq_margin_inference_double);
  }

  if (config_get_parg_value(config, ARG_TOKEN_INFERENCE_TEMP, 0)) {
    double temperature = 0;
    config_load_double(config, ARG_TOKEN_INFERENCE_TEMP, 0, EQUITY_MAX_DOUBLE,
                       &temperature, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    config->inference_temperature = double_to_equity(temperature);
    config->p1_inference_temperature = config->inference_temperature;
    config->p2_inference_temperature = config->inference_temperature;
  }

  if (config_get_parg_value(config, ARG_TOKEN_P1_INFERENCE_TEMP, 0)) {
    double temperature = 0;
    config_load_double(config, ARG_TOKEN_P1_INFERENCE_TEMP, 0,
                       EQUITY_MAX_DOUBLE, &temperature, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    config->p1_inference_temperature = double_to_equity(temperature);
  }

  if (config_get_parg_value(config, ARG_TOKEN_P2_INFERENCE_TEMP, 0)) {
    double temperature = 0;
    config_load_double(config, ARG_TOKEN_P2_INFERENCE_TEMP, 0,
                       EQUITY_MAX_DOUBLE, &temperature, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    config->p2_inference_temperature = double_to_equity(temperature);
  }

  config_load_solver_settings(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  const char *mtmode_str =
      config_get_parg_value(config, ARG_TOKEN_MULTI_THREADING_MODE, 0);
  if (mtmode_str) {
    if (has_iprefix(mtmode_str,
                    MULTI_THREADING_MODE_PER_GAME_PARALLELISM_STRING)) {
      config->multi_threading_mode = MULTI_THREADING_MODE_PER_GAME_PARALLELISM;
    } else if (has_iprefix(
                   mtmode_str,
                   MULTI_THREADING_MODE_INTRA_GAME_PARALLELISM_STRING)) {
      config->multi_threading_mode =
          MULTI_THREADING_MODE_INTRA_GAME_PARALLELISM;
    } else {
      error_stack_push(
          error_stack, ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG,
          get_formatted_string("unrecognized multi-threading mode: %s",
                               mtmode_str));
      return;
    }
  }

  // Non-lexical player data

  const arg_token_t sort_type_args[2] = {ARG_TOKEN_P1_MOVE_SORT_TYPE,
                                         ARG_TOKEN_P2_MOVE_SORT_TYPE};
  const arg_token_t record_type_args[2] = {ARG_TOKEN_P1_MOVE_RECORD_TYPE,
                                           ARG_TOKEN_P2_MOVE_RECORD_TYPE};

  for (int player_index = 0; player_index < 2; player_index++) {
    const char *new_player_sort_type_str =
        config_get_parg_value(config, sort_type_args[player_index], 0);
    if (new_player_sort_type_str) {
      config_load_sort_type(config, new_player_sort_type_str, player_index,
                            error_stack);
      if (!error_stack_is_empty(error_stack)) {
        return;
      }
    }

    const char *new_player_record_type_str =
        config_get_parg_value(config, record_type_args[player_index], 0);
    if (new_player_record_type_str) {
      config_load_record_type(config, new_player_record_type_str, player_index,
                              error_stack);
      if (!error_stack_is_empty(error_stack)) {
        return;
      }
    }
  }

  // Lexicon settings
  const char *new_lexicon_name =
      config_get_parg_value(config, ARG_TOKEN_LEXICON, 0);
  const char *new_p1_lexicon_name = new_lexicon_name;
  const char *new_p2_lexicon_name = new_lexicon_name;
  // The "l1" and "l2" args override the "lex" arg
  if (config_get_parg_num_set_values(config, ARG_TOKEN_P1_LEXICON) > 0) {
    new_p1_lexicon_name =
        config_get_parg_value(config, ARG_TOKEN_P1_LEXICON, 0);
  }
  if (config_get_parg_num_set_values(config, ARG_TOKEN_P2_LEXICON) > 0) {
    new_p2_lexicon_name =
        config_get_parg_value(config, ARG_TOKEN_P2_LEXICON, 0);
  }

  // Leave settings
  const char *new_leaves_name =
      config_get_parg_value(config, ARG_TOKEN_LEAVES, 0);
  const char *new_p1_leaves_name = new_leaves_name;
  const char *new_p2_leaves_name = new_leaves_name;
  // The "k1" and "k2" args override the "leaves" arg
  if (config_get_parg_num_set_values(config, ARG_TOKEN_P1_LEAVES) > 0) {
    new_p1_leaves_name = config_get_parg_value(config, ARG_TOKEN_P1_LEAVES, 0);
  }
  if (config_get_parg_num_set_values(config, ARG_TOKEN_P2_LEAVES) > 0) {
    new_p2_leaves_name = config_get_parg_value(config, ARG_TOKEN_P2_LEAVES, 0);
  }

  // Letter distribution settings
  const char *new_ld_name =
      config_get_parg_value(config, ARG_TOKEN_LETTER_DISTRIBUTION, 0);

  // WMP settings
  const bool use_wmp = config_get_parg_value(config, ARG_TOKEN_USE_WMP, 0);
  const bool p1_use_wmp =
      config_get_parg_value(config, ARG_TOKEN_P1_USE_WMP, 0);
  const bool p2_use_wmp =
      config_get_parg_value(config, ARG_TOKEN_P2_USE_WMP, 0);

  // The pre-endgame adjustment options come first, so that the lexicon's
  // load resolves the players set to auto as this command leaves them.
  config_load_peg_adjust_options(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config_load_pool_shift_options(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  config_load_lexicon_dependent_data(
      config, new_lexicon_name, new_p1_lexicon_name, new_p2_lexicon_name,
      new_leaves_name, new_p1_leaves_name, new_p2_leaves_name, new_ld_name,
      use_wmp, p1_use_wmp, p2_use_wmp, false, error_stack);
  // If the letter distribution changed, destroy the existing game
  // and recreate it so that it will be lazily recreated with the new
  // letter distribution when initialized. A load that failed after the
  // distribution changed (for want of a table the new lexicon's leaves lack,
  // say) does too: the next load of the same lexicon sees no change, and
  // would leave the game on the old distribution.
  if (config->ld_changed && config->game) {
    game_destroy(config->game);
    config->game = NULL;
  }
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // Update the game history
  update_game_history_with_config(config);

  // Set win pct. An explicit -winpct is loaded and checked now. A default
  // table stays lazy (loaded and checked by config_load_win_pcts on first
  // use); one already loaded is dropped when a lexicon or distribution
  // change makes it the wrong default or too small, so it is reloaded, and
  // checked, only if something needs it.
  const char *new_win_pct_name =
      config_get_parg_value(config, ARG_TOKEN_WIN_PCT, 0);
  // The table named before, put back if the new one fails to load, so a
  // bad -winpct is not left behind for the next sim to fail on.
  char *previous_win_pct_explicit_name = config->win_pct_explicit_name;
  if (new_win_pct_name != NULL) {
    config->win_pct_explicit_name =
        strings_equal(new_win_pct_name, DEFAULT_WIN_PCT_ARG)
            ? NULL
            : string_duplicate(new_win_pct_name);
  }
  if (config->win_pct_explicit_name != NULL) {
    config_ensure_win_pcts(config, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      if (new_win_pct_name != NULL) {
        free(config->win_pct_explicit_name);
        config->win_pct_explicit_name = previous_win_pct_explicit_name;
      }
      return;
    }
  }
  if (new_win_pct_name != NULL) {
    free(previous_win_pct_explicit_name);
  }
  if (config->win_pct_explicit_name == NULL && config->win_pcts != NULL) {
    char *target_name = config_win_pct_target_name(config);
    ErrorStack *coverage_errors = error_stack_create();
    config_check_win_pct_coverage(config, coverage_errors);
    if (target_name == NULL ||
        !strings_equal(win_pct_get_name(config->win_pcts), target_name) ||
        !error_stack_is_empty(coverage_errors)) {
      win_pct_destroy(config->win_pcts);
      config->win_pcts = NULL;
    }
    error_stack_destroy(coverage_errors);
    free(target_name);
  }

  // Set the PAT weights, per player. A player's setting is the weights'
  // name, none, or auto, as for the pre-endgame adjustments (see
  // config_load_peg_adjust_options): auto, which every player starts on,
  // gives it its lexicon's weights when there are any (see
  // config_default_pat_name), and a name or none stays as given until auto
  // returns the choice to the lexicon. The "pat1" and "pat2" args override
  // the "pat" arg, and an unset arg keeps the player's setting. Weights that
  // cannot be loaded are an error, which leaves the settings and the weights
  // as they were.
  bool pat_auto[2];
  // Copies, since loading may free the weights an existing name belongs to.
  char *updated_pat_names[2];
  bool pat_names_changed = false;
  for (int player_index = 0; player_index < 2; player_index++) {
    const char *existing_name = players_data_get_data_name(
        config->players_data, PLAYERS_DATA_TYPE_PAT, player_index);
    const char *value =
        config_get_player_arg_value(config, ARG_TOKEN_PAT, ARG_TOKEN_P1_PAT,
                                    ARG_TOKEN_P2_PAT, player_index);
    pat_auto[player_index] =
        value ? config_arg_value_is_auto(value)
              : config->table_auto[PLAYERS_DATA_TYPE_PAT][player_index];
    if (pat_auto[player_index]) {
      updated_pat_names[player_index] =
          config_default_pat_name(config, player_index);
      if (!strings_equal(updated_pat_names[player_index], existing_name)) {
        pat_names_changed = true;
      }
    } else if (value) {
      updated_pat_names[player_index] =
          strings_iequal(value, "none") ? NULL : string_duplicate(value);
      pat_names_changed = true;
    } else {
      updated_pat_names[player_index] =
          string_duplicate_allow_null(existing_name);
    }
  }
  if (pat_names_changed) {
    players_data_set(config->players_data, PLAYERS_DATA_TYPE_PAT,
                     config->data_paths, updated_pat_names[0],
                     updated_pat_names[1], error_stack);
  }
  free(updated_pat_names[0]);
  free(updated_pat_names[1]);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  config->table_auto[PLAYERS_DATA_TYPE_PAT][0] = pat_auto[0];
  config->table_auto[PLAYERS_DATA_TYPE_PAT][1] = pat_auto[1];

  // How each player uses its PAT weights. The global option sets both
  // players and the per-player one overrides it; unset means "keep what is
  // set", and a fresh config's defaults come from players_data_create.
  for (int player_index = 0; player_index < 2; player_index++) {
    config_load_player_pat_usage(config, player_index, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }

  config_prepare_pat_weights(config, error_stack);
}

// The settings that decide how a sim's rollouts search (-lamc*, -rlamc*,
// -sfinish, -apstaticbag) and which of RLAMC's own defaults apply (the sim's
// per-play minimum and time limit, shared and per player, and whether the user
// set them). A command that any option refuses restores them, so none of them
// changes, whichever of the command's options it was that was refused.
typedef struct ConfigRolloutState {
  bool sim_lamc;
  bool p1_sim_lamc;
  bool p2_sim_lamc;
  LamcArgs lamc_args;
  LamcArgs p1_lamc_args;
  LamcArgs p2_lamc_args;
  bool lamc_max_evaluated_set;
  bool lamc_max_rounds_set;
  bool lamc_num_finalists_set;
  RlamcArgs sim_rlamc;
  RlamcArgs p1_sim_rlamc;
  RlamcArgs p2_sim_rlamc;
  bool sim_finish;
  bool p1_sim_finish;
  bool p2_sim_finish;
  int autoplay_static_bag;
  uint64_t min_play_iterations;
  uint64_t p1_min_play_iterations;
  uint64_t p2_min_play_iterations;
  double time_limit_seconds;
  double p1_time_limit_seconds;
  double p2_time_limit_seconds;
  bool min_play_iterations_set;
  bool p1_min_play_iterations_set;
  bool p2_min_play_iterations_set;
  bool time_limit_set;
  bool p1_time_limit_set;
  bool p2_time_limit_set;
} ConfigRolloutState;

static void config_rollout_state_save(const Config *config,
                                      ConfigRolloutState *state) {
  state->sim_lamc = config->sim_lamc;
  state->p1_sim_lamc = config->p1_sim_lamc;
  state->p2_sim_lamc = config->p2_sim_lamc;
  state->lamc_args = config->lamc_args;
  state->p1_lamc_args = config->p1_lamc_args;
  state->p2_lamc_args = config->p2_lamc_args;
  state->lamc_max_evaluated_set = config->lamc_max_evaluated_set;
  state->lamc_max_rounds_set = config->lamc_max_rounds_set;
  state->lamc_num_finalists_set = config->lamc_num_finalists_set;
  state->sim_rlamc = config->sim_rlamc;
  state->p1_sim_rlamc = config->p1_sim_rlamc;
  state->p2_sim_rlamc = config->p2_sim_rlamc;
  state->sim_finish = config->sim_finish;
  state->p1_sim_finish = config->p1_sim_finish;
  state->p2_sim_finish = config->p2_sim_finish;
  state->autoplay_static_bag = config->autoplay_static_bag;
  state->min_play_iterations = config->min_play_iterations;
  state->p1_min_play_iterations = config->p1_min_play_iterations;
  state->p2_min_play_iterations = config->p2_min_play_iterations;
  state->time_limit_seconds = config->time_limit_seconds;
  state->p1_time_limit_seconds = config->p1_time_limit_seconds;
  state->p2_time_limit_seconds = config->p2_time_limit_seconds;
  state->min_play_iterations_set = config->min_play_iterations_set;
  state->p1_min_play_iterations_set = config->p1_min_play_iterations_set;
  state->p2_min_play_iterations_set = config->p2_min_play_iterations_set;
  state->time_limit_set = config->time_limit_set;
  state->p1_time_limit_set = config->p1_time_limit_set;
  state->p2_time_limit_set = config->p2_time_limit_set;
}

static void config_rollout_state_restore(Config *config,
                                         const ConfigRolloutState *state) {
  config->sim_lamc = state->sim_lamc;
  config->p1_sim_lamc = state->p1_sim_lamc;
  config->p2_sim_lamc = state->p2_sim_lamc;
  config->lamc_args = state->lamc_args;
  config->p1_lamc_args = state->p1_lamc_args;
  config->p2_lamc_args = state->p2_lamc_args;
  config->lamc_max_evaluated_set = state->lamc_max_evaluated_set;
  config->lamc_max_rounds_set = state->lamc_max_rounds_set;
  config->lamc_num_finalists_set = state->lamc_num_finalists_set;
  config->sim_rlamc = state->sim_rlamc;
  config->p1_sim_rlamc = state->p1_sim_rlamc;
  config->p2_sim_rlamc = state->p2_sim_rlamc;
  config->sim_finish = state->sim_finish;
  config->p1_sim_finish = state->p1_sim_finish;
  config->p2_sim_finish = state->p2_sim_finish;
  config->autoplay_static_bag = state->autoplay_static_bag;
  config->min_play_iterations = state->min_play_iterations;
  config->p1_min_play_iterations = state->p1_min_play_iterations;
  config->p2_min_play_iterations = state->p2_min_play_iterations;
  config->time_limit_seconds = state->time_limit_seconds;
  config->p1_time_limit_seconds = state->p1_time_limit_seconds;
  config->p2_time_limit_seconds = state->p2_time_limit_seconds;
  config->min_play_iterations_set = state->min_play_iterations_set;
  config->p1_min_play_iterations_set = state->p1_min_play_iterations_set;
  config->p2_min_play_iterations_set = state->p2_min_play_iterations_set;
  config->time_limit_set = state->time_limit_set;
  config->p1_time_limit_set = state->p1_time_limit_set;
  config->p2_time_limit_set = state->p2_time_limit_set;
}

// Parses the arguments given by the cmd string and updates the state of
// the config data values, but does not execute the command.
void config_load_command(Config *config, const char *cmd,
                         ErrorStack *error_stack) {
  // If the command is empty, consider this a set options
  // command where zero options are set and return without error.
  if (is_string_empty_or_whitespace(cmd)) {
    config->exec_parg_token = NUMBER_OF_ARG_TOKENS;
    return;
  }

  StringSplitter *cmd_split_string = split_string_by_whitespace(cmd, true);
  // CGP data can have semicolons at the end, so
  // we trim these off to make loading easier.
  string_splitter_trim_char(cmd_split_string, ';');
  config_load_parsed_args(config, cmd_split_string, cmd, error_stack);

  if (error_stack_is_empty(error_stack)) {
    ConfigRolloutState saved;
    config_rollout_state_save(config, &saved);
    config_load_data(config, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      config_rollout_state_restore(config, &saved);
    } else {
      if (config->inference_belief) {
        config_find_belief_sim(config, config->inference_belief_auto);
      }
    }
  }

  string_splitter_destroy(cmd_split_string);
}

// Prints that the command stopped at its movegen limit, when it did.
static void config_report_movegen_limit(Config *config, bool reached) {
  if (reached) {
    char *msg = get_formatted_string(
        "stopped at the movegen limit of %" PRIu64 "\n", config->movegen_limit);
    thread_control_print(config_get_thread_control(config), msg);
    free(msg);
  }
}

void config_execute_command(Config *config, ErrorStack *error_stack) {
  if (config_exec_parg_is_set(config)) {
    gen_start_movegen_limit(config->movegen_limit,
                            config_get_thread_control(config));
    config_get_parg_exec_func(config, config->exec_parg_token)(config,
                                                               error_stack);
    config_report_movegen_limit(config, gen_stop_movegen_limit());
    if (config->print_on_finish) {
      char *finished_msg = get_status_finished_str(config);
      thread_control_print(config_get_thread_control(config), finished_msg);
      free(finished_msg);
    }
  }
}

bool config_run_str_api_command(Config *config, ErrorStack *error_stack,
                                char **output) {
  if (!config_exec_parg_is_set(config)) {
    thread_control_set_status(config_get_thread_control(config),
                              THREAD_CONTROL_STATUS_FINISHED);
    return false;
  }
  gen_start_movegen_limit(config->movegen_limit,
                          config_get_thread_control(config));
  *output = config_get_parg_api_func(config, config->exec_parg_token)(
      config, error_stack);
  config_report_movegen_limit(config, gen_stop_movegen_limit());
  thread_control_set_status(config_get_thread_control(config),
                            THREAD_CONTROL_STATUS_FINISHED);
  return true;
}

char *config_get_execute_status(Config *config) {
  char *status = NULL;
  if (config_exec_parg_is_set(config)) {
    status =
        config_get_parg_status_func(config, config->exec_parg_token)(config);
  }
  return status;
}

// API surface
// -------------------------------------
// There are two sets of API functions:
// 1. execute_*, called by the magpie console and cli
//    - prints output, if any, to stdout
// 2. str_api_*, meant to be called by programs embedding magpie as a library
//    - all functions are char* func(Config*, ErrorStack*, char* cmd)
//    - uses the same parser as the execute commands, but returns output as a
//      string

void execute_load_cgp(Config *config, ErrorStack *error_stack) {
  impl_load_cgp(config, error_stack);
}

char *str_api_load_cgp(Config *config, ErrorStack *error_stack) {
  impl_load_cgp(config, error_stack);
  return empty_string();
}

void execute_add_moves(Config *config, ErrorStack *error_stack) {
  char *result = impl_add_moves(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    thread_control_print(config->thread_control, result);
  }
  free(result);
}

char *str_api_add_moves(Config *config, ErrorStack *error_stack) {
  return impl_add_moves(config, error_stack);
}

void execute_set_rack(Config *config, ErrorStack *error_stack) {
  impl_set_rack(config, ARG_TOKEN_RACK, error_stack);
}

char *str_api_set_rack(Config *config, ErrorStack *error_stack) {
  impl_set_rack(config, ARG_TOKEN_RACK, error_stack);
  return empty_string();
}

void execute_set_random_rack(Config *config, ErrorStack *error_stack) {
  impl_set_random_rack(config, error_stack);
}

char *str_api_set_random_rack(Config *config, ErrorStack *error_stack) {
  impl_set_random_rack(config, error_stack);
  return empty_string();
}

void execute_move_gen(Config *config, ErrorStack *error_stack) {
  impl_move_gen(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  execute_show_moves_or_sim_results(config, error_stack);
}

char *str_api_move_gen(Config *config, ErrorStack *error_stack) {
  impl_move_gen(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }
  return impl_show_moves_or_sim_results(config, error_stack);
}

void execute_sim(Config *config, ErrorStack *error_stack) {
  impl_sim(config, ARG_TOKEN_SIM, 0, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  execute_show_moves_or_sim_results(config, error_stack);
}

char *str_api_sim(Config *config, ErrorStack *error_stack) {
  impl_sim(config, ARG_TOKEN_SIM, 0, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }
  return impl_show_moves_or_sim_results(config, error_stack);
}

// Simulates as the sim command does with RLAMC on for this simulation only,
// with the -rlamc* settings; -rlamc is then restored, so that a later sim
// runs as before.
static void impl_rlamc_sim(Config *config, ErrorStack *error_stack) {
  const bool was_enabled = config->sim_rlamc.enabled;
  config->sim_rlamc.enabled = true;
  impl_sim(config, ARG_TOKEN_RLAMC_SIM, 0, error_stack);
  config->sim_rlamc.enabled = was_enabled;
}

void execute_rlamc_sim(Config *config, ErrorStack *error_stack) {
  impl_rlamc_sim(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  execute_show_moves_or_sim_results(config, error_stack);
}

char *str_api_rlamc_sim(Config *config, ErrorStack *error_stack) {
  impl_rlamc_sim(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }
  return impl_show_moves_or_sim_results(config, error_stack);
}

void execute_snoprune(Config *config, ErrorStack *error_stack) {
  impl_snoprune(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  execute_show_moves_or_sim_results(config, error_stack);
}

char *str_api_snoprune(Config *config, ErrorStack *error_stack) {
  impl_snoprune(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }
  return impl_show_moves_or_sim_results(config, error_stack);
}

void execute_gen_and_sim(Config *config, ErrorStack *error_stack) {
  impl_gen_and_sim(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  execute_show_moves_or_sim_results(config, error_stack);
}

char *str_api_gen_and_sim(Config *config, ErrorStack *error_stack) {
  impl_gen_and_sim(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }
  return impl_show_moves_or_sim_results(config, error_stack);
}

void execute_rack_and_gen(Config *config, ErrorStack *error_stack) {
  impl_rack_and_gen(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  execute_show_moves_or_sim_results(config, error_stack);
}

char *str_api_rack_and_gen(Config *config, ErrorStack *error_stack) {
  impl_rack_and_gen(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }
  return impl_show_moves_or_sim_results(config, error_stack);
}

void execute_rack_and_gen_and_sim(Config *config, ErrorStack *error_stack) {
  impl_rack_and_gen_and_sim(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  execute_show_moves_or_sim_results(config, error_stack);
}

char *str_api_rack_and_gen_and_sim(Config *config, ErrorStack *error_stack) {
  impl_rack_and_gen_and_sim(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }
  return impl_show_moves_or_sim_results(config, error_stack);
}

void execute_infer(Config *config, ErrorStack *error_stack) {
  impl_infer(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  execute_show_inference(config, error_stack);
}

char *str_api_infer(Config *config, ErrorStack *error_stack) {
  impl_infer(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }
  return impl_show_inference(config, error_stack);
}

void execute_endgame(Config *config, ErrorStack *error_stack) {
  impl_endgame(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  execute_show_endgame(config, error_stack);
}

char *str_api_endgame(Config *config, ErrorStack *error_stack) {
  impl_endgame(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }
  return impl_show_endgame(config, error_stack);
}

void execute_peg(Config *config, ErrorStack *error_stack) {
  impl_peg(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  char *result =
      config_peg_display(config, &config->peg_result, NULL, PEG_DISPLAY_ROWS);
  thread_control_print(config->thread_control, result);
  free(result);
}

char *str_api_peg(Config *config, ErrorStack *error_stack) {
  impl_peg(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }
  return impl_show_peg(config, error_stack);
}

void execute_choose(Config *config, ErrorStack *error_stack) {
  impl_choose(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  char *result = config_chosen_move_string(config);
  thread_control_print(config->thread_control, result);
  free(result);
}

char *str_api_choose(Config *config, ErrorStack *error_stack) {
  impl_choose(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }
  return config_chosen_move_string(config);
}

void execute_challenge_decide(Config *config, ErrorStack *error_stack) {
  impl_challenge_decide(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  char *result = config_challenge_decision_string(config);
  thread_control_print(config->thread_control, result);
  free(result);
}

char *str_api_challenge_decide(Config *config, ErrorStack *error_stack) {
  impl_challenge_decide(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return empty_string();
  }
  return config_challenge_decision_string(config);
}

void execute_choose_cube(Config *config, ErrorStack *error_stack) {
  char *result = impl_choose_cube(config, error_stack);
  if (error_stack_is_empty(error_stack)) {
    thread_control_print(config->thread_control, result);
  }
  free(result);
}

char *str_api_choose_cube(Config *config, ErrorStack *error_stack) {
  return impl_choose_cube(config, error_stack);
}

void execute_autoplay(Config *config, ErrorStack *error_stack) {
  impl_autoplay(config, error_stack);
}

char *str_api_autoplay(Config *config, ErrorStack *error_stack) {
  impl_autoplay(config, error_stack);
  return empty_string();
}

void execute_contribute(Config *config, ErrorStack *error_stack) {
  const char *settings_path =
      config_get_parg_value(config, ARG_TOKEN_CONTRIBUTE, 0);
  impl_contribute(
      config, settings_path ? settings_path : config->contribute_settings_path,
      error_stack);
}

char *str_api_contribute(Config *config, ErrorStack *error_stack) {
  execute_contribute(config, error_stack);
  return empty_string();
}

void execute_convert(Config *config, ErrorStack *error_stack) {
  impl_convert(config, error_stack);
}

char *str_api_convert(Config *config, ErrorStack *error_stack) {
  impl_convert(config, error_stack);
  return empty_string();
}

void execute_leave_gen(Config *config, ErrorStack *error_stack) {
  impl_leave_gen(config, error_stack);
}

char *str_api_leave_gen(Config *config, ErrorStack *error_stack) {
  impl_leave_gen(config, error_stack);
  return empty_string();
}

void execute_census(Config *config, ErrorStack *error_stack) {
  impl_census(config, error_stack);
}

char *str_api_census(Config *config, ErrorStack *error_stack) {
  impl_census(config, error_stack);
  return empty_string();
}

void execute_leave_blend(Config *config, ErrorStack *error_stack) {
  impl_leave_blend(config, error_stack);
}

char *str_api_leave_blend(Config *config, ErrorStack *error_stack) {
  impl_leave_blend(config, error_stack);
  return empty_string();
}

void execute_pat_gen(Config *config, ErrorStack *error_stack) {
  impl_pat_gen(config, error_stack);
}

char *str_api_pat_gen(Config *config, ErrorStack *error_stack) {
  impl_pat_gen(config, error_stack);
  return empty_string();
}

void execute_inference_temperature_fit(Config *config,
                                       ErrorStack *error_stack) {
  impl_inference_temperature_fit(config, error_stack);
}

char *str_api_inference_temperature_fit(Config *config,
                                        ErrorStack *error_stack) {
  impl_inference_temperature_fit(config, error_stack);
  return empty_string();
}

void execute_peg_fit(Config *config, ErrorStack *error_stack) {
  impl_peg_fit(config, error_stack);
}

char *str_api_peg_fit(Config *config, ErrorStack *error_stack) {
  impl_peg_fit(config, error_stack);
  return empty_string();
}

void execute_create_data(Config *config, ErrorStack *error_stack) {
  impl_create_data(config, error_stack);
}

char *str_api_create_data(Config *config, ErrorStack *error_stack) {
  impl_create_data(config, error_stack);
  return empty_string();
}

// Analyze command helpers

// Resolves a comma-separated list of player names/nicknames into a per-player
// boolean array. When player_list_str is NULL, all players are enabled. At
// least one name in the list must match a player; unrecognized names are
// silently ignored. Sets error only if no name matches any player.
static void resolve_analyze_players(const GameHistory *game_history,
                                    const char *player_list_str,
                                    bool analyze_players[2],
                                    ErrorStack *error_stack) {
  if (!player_list_str) {
    analyze_players[0] = true;
    analyze_players[1] = true;
    return;
  }
  analyze_players[0] = false;
  analyze_players[1] = false;
  StringSplitter *ss = split_string(player_list_str, ',', true);
  const int num_names = string_splitter_get_number_of_items(ss);
  for (int name_idx = 0; name_idx < num_names; name_idx++) {
    const char *name = string_splitter_get_item(ss, name_idx);
    for (int player_idx = 0; player_idx < 2; player_idx++) {
      const char *pname =
          game_history_player_get_name(game_history, player_idx);
      const char *pnick =
          game_history_player_get_nickname(game_history, player_idx);
      if (strings_equal(name, pname) || strings_equal(name, pnick)) {
        analyze_players[player_idx] = true;
        break;
      }
    }
  }
  string_splitter_destroy(ss);
  if (!analyze_players[0] && !analyze_players[1]) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_MALFORMED_PLAYER_NAME,
        get_formatted_string("no player matched any name in list: '%s'",
                             player_list_str));
  }
}

// The sim settings that differ between a sim with RLAMC and one without.
static AnalyzeSimSettings analyze_sim_settings(const SimArgs *sim_args) {
  return (AnalyzeSimSettings){
      .rlamc_args = sim_args->rlamc_args,
      .lamc_max_evaluated = sim_args->lamc_args.max_evaluated,
      .lamc_max_rounds = sim_args->lamc_args.max_rounds,
      .sample_minimum = sim_args->bai_options.sample_minimum,
      .time_limit_seconds = sim_args->bai_options.time_limit_seconds,
  };
}

// Fills analyze's two sets of sim settings: the sim as filled, for bags
// larger than -arlamcbag, and the same sim with RLAMC on, for the bags up to
// it. With -rlamc on, both are the sim as filled.
static void config_fill_analyze_rlamc(const Config *config,
                                      AnalyzeArgs *analyze_args) {
  analyze_args->rlamc_max_bag = config->analyze_rlamc_max_bag;
  analyze_args->rlamc_off_sim = analyze_sim_settings(&analyze_args->sim_args);
  if (config->sim_rlamc.enabled) {
    analyze_args->rlamc_sim = analyze_args->rlamc_off_sim;
    return;
  }
  SimArgs rlamc_sim_args = analyze_args->sim_args;
  RlamcArgs rlamc_args = config->sim_rlamc;
  rlamc_args.enabled = true;
  config_set_sim_args_rlamc(config, &rlamc_args,
                            config->min_play_iterations_set,
                            config->time_limit_set, &rlamc_sim_args);
  analyze_args->rlamc_sim = analyze_sim_settings(&rlamc_sim_args);
}

// Fills the AnalyzeArgs fields that depend on the current Config state. Called
// once before analyzing; the per-turn game/move_list/rack fields in sim_args
// and endgame_args are set later inside analyze.c.
static void config_fill_analyze_args(Config *config, AnalyzeArgs *analyze_args,
                                     Rack *target_played_tiles,
                                     Rack *nontarget_known_tiles,
                                     Rack *target_known_inference_tiles) {
  config_fill_sim_args(config, /*known_opp_rack=*/NULL, target_played_tiles,
                       nontarget_known_tiles, target_known_inference_tiles,
                       &analyze_args->sim_args);
  config_fill_endgame_args(config, &analyze_args->endgame_args);
  analyze_args->endgame_args.num_top_moves = 1;
  // Analyze's endgame turns are graded on the result, which a first-win solve
  // to the end of the game proves; -aegspread keeps the full window for the
  // spreads, and -eplies a depth of its own.
  if (!config->endgame_plies_set) {
    analyze_args->endgame_args.plies = MAX_SEARCH_DEPTH;
  }
  analyze_args->endgame_args.first_win = !config->analyze_endgame_spread;
  analyze_args->endgame_spread = config->analyze_endgame_spread;
  config_fill_peg_args(config, &analyze_args->peg_args);
  analyze_args->human_readable = config->human_readable;
  analyze_args->show_mistakes = config->show_mistakes;
  analyze_args->peg_max_bag = config->analyze_peg_max_bag;
  config_fill_analyze_rlamc(config, analyze_args);
  analyze_args->max_num_display_plays = config->max_num_display_plays;
}

// One player's totals across every game of a directory run in which that
// player was analyzed, keyed by the player's nickname.
typedef struct PlayerTournamentStats {
  char *nickname;
  int game_count;
  AnalyzePlayerTotals totals;
} PlayerTournamentStats;

typedef struct AnalyzeSummary {
  int success_count;
  int error_count;
  int skipped_count; // already-complete reports left untouched this run
  int not_started_count;
  bool interrupted;
  bool show_mistakes; // mirrors AnalyzeArgs.show_mistakes for this run
  // "<gcg filename>: <error>\n" per failed game; NULL until the first error.
  StringBuilder *error_details;
  // Tournament aggregate accumulated across every game in this directory
  // run (freshly analyzed or skipped), one entry per analyzed player, read
  // back from the totals of each game's .analysis.json report for the
  // players it was asked to analyze. Losses are already clamped to >= 0 per
  // turn by analyze.c.
  PlayerTournamentStats *player_stats;
  int num_player_stats;
  int player_stats_capacity;
  int game_count;
  // The "=== Game Summary: <player> ===" blocks of the players counted in
  // the aggregate, labeled by GCG filename, for tournament_summary.txt. NULL
  // until a directory run counts its first game.
  StringBuilder *tournament_blocks;
  // Per-player "Game Summary" text for a single-game (non-directory) run;
  // NULL for directory runs or when the run wasn't human-readable. Owned by
  // whichever of execute_analyze/str_api_analyze consumes it.
  char *dialog_summary;
} AnalyzeSummary;

// Frees everything the summary still owns. A consumer that takes
// dialog_summary or error_details sets that field to NULL first.
static void analyze_summary_free(AnalyzeSummary *summary) {
  for (int stats_idx = 0; stats_idx < summary->num_player_stats; stats_idx++) {
    free(summary->player_stats[stats_idx].nickname);
  }
  free(summary->player_stats);
  summary->player_stats = NULL;
  summary->num_player_stats = 0;
  summary->player_stats_capacity = 0;
  if (summary->tournament_blocks) {
    string_builder_destroy(summary->tournament_blocks);
    summary->tournament_blocks = NULL;
  }
  if (summary->error_details) {
    string_builder_destroy(summary->error_details);
    summary->error_details = NULL;
  }
  free(summary->dialog_summary);
  summary->dialog_summary = NULL;
}

// Returns the summary's aggregate entry for nickname, adding an empty one
// if this is the player's first counted game.
static PlayerTournamentStats *
analyze_summary_get_player_stats(AnalyzeSummary *summary,
                                 const char *nickname) {
  for (int stats_idx = 0; stats_idx < summary->num_player_stats; stats_idx++) {
    if (strings_equal(summary->player_stats[stats_idx].nickname, nickname)) {
      return &summary->player_stats[stats_idx];
    }
  }
  if (summary->num_player_stats == summary->player_stats_capacity) {
    summary->player_stats_capacity =
        summary->player_stats_capacity ? summary->player_stats_capacity * 2 : 4;
    summary->player_stats = realloc_or_die(summary->player_stats,
                                           sizeof(PlayerTournamentStats) *
                                               summary->player_stats_capacity);
  }
  PlayerTournamentStats *player_stats =
      &summary->player_stats[summary->num_player_stats++];
  *player_stats = (PlayerTournamentStats){0};
  player_stats->nickname = string_duplicate(nickname);
  return player_stats;
}

static int compare_player_tournament_stats(const void *first,
                                           const void *second) {
  return strcmp(((const PlayerTournamentStats *)first)->nickname,
                ((const PlayerTournamentStats *)second)->nickname);
}

// Advances *str past literal if str starts with it, and returns true.
// Otherwise leaves *str untouched and returns false.
static bool consume_literal(const char **str, const char *literal) {
  const size_t literal_length = strlen(literal);
  if (strncmp(*str, literal, literal_length) != 0) {
    return false;
  }
  *str += literal_length;
  return true;
}

// Returns the contents of the file at path, or NULL if it cannot be read,
// e.g. because it doesn't exist yet.
static char *get_string_from_file_if_exists(const char *path) {
  ErrorStack *probe_error_stack = error_stack_create();
  char *content = get_string_from_file(path, probe_error_stack);
  const bool file_exists = error_stack_is_empty(probe_error_stack);
  error_stack_destroy(probe_error_stack);
  if (!file_exists) {
    free(content);
    return NULL;
  }
  return content;
}

// Loads the game to analyze and resolves player_list_str into
// analyze_args->analyze_players. If gcg_source is NULL the game history is
// already loaded and parsing is skipped. When gcg_source is non-NULL the GCG
// must be parsed from config->gcg_result; if the caller (impl_analyze's 1-arg
// probe path) already downloaded the GCG into config->gcg_result, that
// download is reused and get_gcg is not called again.
static void load_game_for_analysis(Config *config, AnalyzeArgs *analyze_args,
                                   const char *gcg_source,
                                   const char *player_list_str,
                                   ErrorStack *error_stack) {
  if (gcg_source) {
    if (!config->gcg_result.gcg_string) {
      GetGCGArgs download_args = {.source_identifier = gcg_source};
      get_gcg(&download_args, &config->gcg_result, error_stack);
      if (!error_stack_is_empty(error_stack)) {
        return;
      }
    }
    LoadReplacedSettings replaced_settings = config_begin_load(config);
    config_parse_gcg_string(config, config->gcg_result.gcg_string,
                            config->game_history, error_stack);
    config_end_load(config, &replaced_settings, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }

  if (game_history_get_num_events(config->game_history) == 0) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_HISTORY_ERROR,
                     string_duplicate("cannot analyze an empty game history"));
    return;
  }

  config_set_gcg_filename_and_save(config, &config->gcg_result, gcg_source,
                                   error_stack);
  get_gcg_reset_result(&config->gcg_result);

  analyze_args->analyze_players[0] = true;
  analyze_args->analyze_players[1] = true;
  if (player_list_str) {
    resolve_analyze_players(config->game_history, player_list_str,
                            analyze_args->analyze_players, error_stack);
  }
}

// The settings that change only how analysis results are shown, or how fast
// they come, not what they are: left out of a .analysis.json report's
// settings fingerprint, so a run with more threads or other display options
// still reuses a game's analysis.
static const char *const ANALYSIS_FINGERPRINT_IGNORED_SETTINGS[] = {
    "path",        "threads",       "pfrequency",   "mode",
    "mtmode",      "ttfraction",    "wb",           "hr",
    "mistakes",    "maxnumdplays",  "showbu",       "shplies",
    "useheatmap",  "printboards",   "boardcolor",   "boardtiles",
    "boardborder", "boardcolumns",  "onturnmarker", "onturncolor",
    "onturnscore", "printonfinish", "shprompt",     "savesettings",
    "fileversion", "autosavegcg",   "fgrequired",   "shwithmoves",
    "pegoutwidth", "pegoutlines",
};

static bool analysis_fingerprint_ignores(const char *flag) {
  const int num_ignored =
      (int)(sizeof(ANALYSIS_FINGERPRINT_IGNORED_SETTINGS) /
            sizeof(ANALYSIS_FINGERPRINT_IGNORED_SETTINGS[0]));
  for (int ignored_idx = 0; ignored_idx < num_ignored; ignored_idx++) {
    if (strings_equal(flag,
                      ANALYSIS_FINGERPRINT_IGNORED_SETTINGS[ignored_idx])) {
      return true;
    }
  }
  return false;
}

// The settings an analysis runs with, as config's settings string gives
// them less ANALYSIS_FINGERPRINT_IGNORED_SETTINGS: what a game's
// .analysis.json report records, to be reused only by a run with the same.
// Each setting there is a "-<name>" token and one value; a value can itself
// start with '-' (a negative number), but never with "-" and a letter.
static char *analysis_settings_fingerprint(const Config *config) {
  StringBuilder *settings_sb = string_builder_create();
  config_add_settings_to_string_builder(config, settings_sb);
  StringSplitter *tokens =
      split_string_by_whitespace(string_builder_peek(settings_sb), true);
  string_builder_destroy(settings_sb);
  StringBuilder *fingerprint_sb = string_builder_create();
  const int num_tokens = string_splitter_get_number_of_items(tokens);
  bool skipping = false;
  for (int token_idx = 0; token_idx < num_tokens; token_idx++) {
    const char *token = string_splitter_get_item(tokens, token_idx);
    const bool is_flag = token[0] == '-' && token[1] != '\0' &&
                         !(token[1] >= '0' && token[1] <= '9') &&
                         token[1] != '.';
    if (is_flag) {
      skipping = analysis_fingerprint_ignores(token + 1);
    }
    if (skipping) {
      continue;
    }
    if (string_builder_length(fingerprint_sb) > 0) {
      string_builder_add_string(fingerprint_sb, " ");
    }
    string_builder_add_string(fingerprint_sb, token);
  }
  string_splitter_destroy(tokens);
  return string_builder_dump_and_destroy(fingerprint_sb, NULL);
}

// Analyzes the game load_game_for_analysis loaded, for the players it
// resolved, writing the report next to the game's GCG.
static void analyze_loaded_game(Config *config, AnalyzeArgs *analyze_args,
                                AnalyzeCtx **ctx, ErrorStack *error_stack) {
  if (!config_has_game_data(config)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
                     string_duplicate("cannot run analyze without lexicon"));
    return;
  }

  config_init_game(config);
  analyze_args->sim_args.game = config->game;
  analyze_args->sim_args.inference_args.game = config->game;

  // Lazy load win_pcts if not already loaded
  config_load_win_pcts(config, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  analyze_args->sim_args.win_pcts = config->win_pcts;

  const char *gcg_filename =
      game_history_get_gcg_filename(config->game_history);

  thread_control_print_formatted(analyze_args->sim_args.thread_control,
                                 "\nAnalyzing %s\n\n", gcg_filename);

  // Build the report filepath
  char *base = cut_off_after_last_char(gcg_filename, '.');
  char *report_path = get_formatted_string("%s_report.txt", base);
  free(base);
  analyze_args->report_path = report_path;

  // Build the settings string
  StringBuilder *settings_sb = string_builder_create();
  config_add_settings_to_string_builder(config, settings_sb);
  char *settings_str = string_builder_dump_and_destroy(settings_sb, NULL);
  analyze_args->config_settings_str = settings_str;

  analyze_game(analyze_args, ctx, error_stack);

  free(settings_str);
  analyze_args->config_settings_str = NULL;
  free(report_path);
  analyze_args->report_path = NULL;
}

static void analyze_single_game(Config *config, AnalyzeArgs *analyze_args,
                                AnalyzeCtx **ctx, const char *gcg_source,
                                const char *player_list_str,
                                ErrorStack *error_stack) {
  load_game_for_analysis(config, analyze_args, gcg_source, player_list_str,
                         error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  analyze_loaded_game(config, analyze_args, ctx, error_stack);
}

// Scans content for "=== Game Summary: <player> ===" blocks (the
// "Combined Game Summary" block has a different header and is skipped) and
// appends each one to sb, prefixed with "--- <label> ---" when label is
// non-NULL. When nicknames is non-NULL, only the blocks of the
// num_nicknames players it names are appended. content must contain a
// leading '\n' before each such marker, true of every report analyze.c
// writes.
static void extract_game_summary_blocks(const char *content, const char *label,
                                        const char *const *nicknames,
                                        int num_nicknames, StringBuilder *sb) {
  const char *block_prefix = "\n=== Game Summary: ";
  const int content_length = (int)string_length(content);
  const char *cursor = content;
  while ((cursor = strstr(cursor, block_prefix)) != NULL) {
    cursor++; // skip the leading '\n' so the block itself starts at "==="
    const char *next_marker = strstr(cursor + 1, "\n=== ");
    bool wanted = nicknames == NULL;
    const char *block_name = cursor + strlen(block_prefix) - 1;
    for (int nickname_idx = 0; !wanted && nickname_idx < num_nicknames;
         nickname_idx++) {
      const char *after_name = block_name;
      wanted = consume_literal(&after_name, nicknames[nickname_idx]) &&
               consume_literal(&after_name, " ===\n");
    }
    if (wanted) {
      const int block_start = (int)(cursor - content);
      const int block_end =
          next_marker ? (int)(next_marker - content) : content_length;
      char *block = get_substring(content, block_start, block_end);
      if (label) {
        string_builder_add_formatted_string(sb, "--- %s ---\n", label);
      }
      string_builder_add_string(sb, block);
      string_builder_add_string(sb, "\n");
      free(block);
    }
    cursor = next_marker ? next_marker : content + content_length;
  }
}

// Formats one player's stats from one game for the per-game progress line,
// e.g. "Tim 11 turns, WPL 14.20, Mistakes S:1 M:0 L:0 (MI 0.60)".
static void
string_builder_add_player_game_stats(StringBuilder *sb, const char *nickname,
                                     const AnalyzePlayerTotals *stats,
                                     bool show_mistakes) {
  string_builder_add_formatted_string(sb, "%s %d turns, WPL %.2f", nickname,
                                      stats->turn_count, stats->win_pct_lost);
  if (show_mistakes) {
    string_builder_add_formatted_string(
        sb, ", Mistakes S:%d M:%d L:%d (MI %.2f)", stats->small_mistakes,
        stats->medium_mistakes, stats->large_mistakes, stats->mistake_index);
  }
}

// Counts a directory-mode game whose report is complete for the requested
// players: adds each requested player's stats to the tournament aggregate,
// keeps their Game Summary blocks for tournament_summary.txt, and prints the
// game's progress line, labeled by player.
static void analyze_summary_add_game(
    AnalyzeSummary *summary, const GameHistory *game_history,
    const bool analyze_players[2], const AnalyzePlayerTotals player_stats[2],
    const char *report_content, const char *gcg_filename, int file_idx,
    int num_gcg_files, bool skipped, ThreadControl *thread_control) {
  const char *nicknames[2];
  int num_nicknames = 0;
  StringBuilder *line_sb = string_builder_create();
  string_builder_add_formatted_string(line_sb, "  [%d/%d] %s: ", file_idx + 1,
                                      num_gcg_files, gcg_filename);
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    if (!analyze_players[player_idx]) {
      continue;
    }
    const char *nickname =
        game_history_player_get_nickname(game_history, player_idx);
    const AnalyzePlayerTotals *game_stats = &player_stats[player_idx];
    PlayerTournamentStats *tournament_stats =
        analyze_summary_get_player_stats(summary, nickname);
    AnalyzePlayerTotals *totals = &tournament_stats->totals;
    tournament_stats->game_count++;
    totals->turn_count += game_stats->turn_count;
    totals->win_pct_lost += game_stats->win_pct_lost;
    totals->equity_lost += game_stats->equity_lost;
    totals->adjusted_equity_lost += game_stats->adjusted_equity_lost;
    totals->small_mistakes += game_stats->small_mistakes;
    totals->medium_mistakes += game_stats->medium_mistakes;
    totals->large_mistakes += game_stats->large_mistakes;
    totals->mistake_index += game_stats->mistake_index;

    if (num_nicknames > 0) {
      string_builder_add_string(line_sb, "; ");
    }
    string_builder_add_player_game_stats(line_sb, nickname, game_stats,
                                         summary->show_mistakes);
    nicknames[num_nicknames++] = nickname;
  }
  summary->game_count++;

  if (!summary->tournament_blocks) {
    summary->tournament_blocks = string_builder_create();
  }
  extract_game_summary_blocks(report_content, gcg_filename, nicknames,
                              num_nicknames, summary->tournament_blocks);

  string_builder_add_string(line_sb, skipped ? " [skipped]\n" : "\n");
  char *line = string_builder_dump_and_destroy(line_sb, NULL);
  thread_control_print(thread_control, line);
  free(line);
}

// Appends one player's "=== Tournament Averages: <player> ===" block
// (games/turns analyzed, average WPL/EqL/AEqL per turn and per game, and
// mistake totals/averages) to sb.
static void
append_player_tournament_averages(StringBuilder *sb,
                                  const PlayerTournamentStats *player_stats,
                                  bool show_mistakes) {
  const AnalyzePlayerTotals *totals = &player_stats->totals;
  const int turn_count = totals->turn_count;
  const int game_count = player_stats->game_count;
  const double avg_wpl_per_turn =
      turn_count ? totals->win_pct_lost / turn_count : 0.0;
  const double avg_eql_per_turn =
      turn_count ? totals->equity_lost / turn_count : 0.0;
  const double avg_aeql_per_turn =
      turn_count ? totals->adjusted_equity_lost / turn_count : 0.0;
  const double avg_mi_per_turn =
      turn_count ? totals->mistake_index / turn_count : 0.0;
  const double avg_wpl_per_game =
      game_count ? totals->win_pct_lost / game_count : 0.0;
  const double avg_eql_per_game =
      game_count ? totals->equity_lost / game_count : 0.0;
  const double avg_aeql_per_game =
      game_count ? totals->adjusted_equity_lost / game_count : 0.0;
  const double avg_mi_per_game =
      game_count ? totals->mistake_index / game_count : 0.0;

  string_builder_add_formatted_string(sb, "=== Tournament Averages: %s ===\n",
                                      player_stats->nickname);
  string_builder_add_formatted_string(sb, "Games: %d\n", game_count);
  string_builder_add_formatted_string(sb, "Turns: %d\n", turn_count);
  string_builder_add_formatted_string(sb, "Average WPL per turn: %.2f\n",
                                      avg_wpl_per_turn);
  string_builder_add_formatted_string(sb, "Average EqL per turn: %.2f\n",
                                      avg_eql_per_turn);
  string_builder_add_formatted_string(sb, "Average AEqL per turn: %.2f\n",
                                      avg_aeql_per_turn);
  string_builder_add_formatted_string(sb, "Average WPL per game: %.2f\n",
                                      avg_wpl_per_game);
  string_builder_add_formatted_string(sb, "Average EqL per game: %.2f\n",
                                      avg_eql_per_game);
  string_builder_add_formatted_string(sb, "Average AEqL per game: %.2f\n",
                                      avg_aeql_per_game);
  if (show_mistakes) {
    string_builder_add_formatted_string(
        sb, "Mistakes: %d small, %d medium, %d large (MI %.2f)\n",
        totals->small_mistakes, totals->medium_mistakes, totals->large_mistakes,
        totals->mistake_index);
    string_builder_add_formatted_string(sb, "Average MI per turn: %.2f\n",
                                        avg_mi_per_turn);
    string_builder_add_formatted_string(sb, "Average MI per game: %.2f\n",
                                        avg_mi_per_game);
  }
}

// Appends a "=== Tournament Averages: <player> ===" block for each player in
// the summary's aggregate, in the order impl_analyze sorted them (by
// nickname), separated by blank lines. Shared between the
// tournament_summary.txt file and the dialog output for directory-mode runs.
// There is deliberately no block combining players, so one player's averages
// never include an opponent's losses.
static void append_tournament_averages(StringBuilder *sb,
                                       const AnalyzeSummary *summary) {
  for (int stats_idx = 0; stats_idx < summary->num_player_stats; stats_idx++) {
    if (stats_idx > 0) {
      string_builder_add_string(sb, "\n");
    }
    append_player_tournament_averages(sb, &summary->player_stats[stats_idx],
                                      summary->show_mistakes);
  }
}

// Writes <dir_path>/tournament_summary.txt: the Game Summary blocks of every
// player counted this run (see analyze_summary_add_game) followed by each
// player's tournament averages. The file is left untouched when it already
// holds exactly this content, to avoid needless rewrites.
static void write_tournament_summary(const char *dir_path,
                                     const AnalyzeSummary *summary,
                                     ThreadControl *thread_control) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_formatted_string(sb, "Tournament summary for %s\n\n",
                                      dir_path);
  if (summary->tournament_blocks) {
    string_builder_add_string(sb,
                              string_builder_peek(summary->tournament_blocks));
  }
  append_tournament_averages(sb, summary);
  char *summary_str = string_builder_dump_and_destroy(sb, NULL);

  char *summary_path =
      get_formatted_string("%s/tournament_summary.txt", dir_path);
  char *existing = get_string_from_file_if_exists(summary_path);
  const bool unchanged = existing && strings_equal(existing, summary_str);
  free(existing);
  if (!unchanged) {
    ErrorStack *write_error_stack = error_stack_create();
    write_string_to_file(summary_path, "wb", summary_str, write_error_stack);
    if (!error_stack_is_empty(write_error_stack)) {
      char *err_str = error_stack_get_string_and_reset(write_error_stack);
      thread_control_print_formatted(thread_control, "Failed to write %s: %s\n",
                                     summary_path, err_str);
      free(err_str);
    }
    error_stack_destroy(write_error_stack);
  }
  free(summary_str);
  free(summary_path);
}

void impl_analyze(Config *config, AnalyzeSummary *summary,
                  ErrorStack *error_stack) {
  const char *arg0 = config_get_parg_value(config, ARG_TOKEN_ANALYZE, 0);
  const char *arg1 = config_get_parg_value(config, ARG_TOKEN_ANALYZE, 1);
  bool arg0_is_directory = false;
  const char *gcg_source = NULL;
  const char *player_list_str = NULL;
  ErrorStack *analyze_error_stack = error_stack_create();
  get_gcg_reset_result(&config->gcg_result);

  if (path_is_directory(arg0)) {
    arg0_is_directory = true;
    player_list_str = arg1;
  } else {
    if (arg1 != NULL) {
      gcg_source = arg0;
      player_list_str = arg1;
    } else if (arg0 != NULL) {
      // arg0 could be either a gcg source or a player list
      // If the get_gcg call fails, we treat arg0 as a player list and analyze
      // the currently loaded game.
      GetGCGArgs download_args = {.source_identifier = arg0};
      get_gcg(&download_args, &config->gcg_result, analyze_error_stack);
      const bool get_gcg_succeeded = error_stack_is_empty(analyze_error_stack);
      error_stack_reset(analyze_error_stack);
      if (!get_gcg_succeeded) {
        player_list_str = arg0;
      } else {
        // The probe call succeeded: arg0 is a GCG source identifier and the
        // downloaded GCG string is already sitting in config->gcg_result.
        // Set gcg_source so that analyze_single_game knows it must parse the
        // GCG (it would otherwise treat a NULL gcg_source as "game already
        // loaded"). analyze_single_game skips the get_gcg download when
        // config->gcg_result.gcg_string is already populated, so no
        // double-download occurs.
        gcg_source = arg0;
        player_list_str = arg1;
      }
    }
  }

  const int ld_size = config->ld ? ld_get_size(config->ld) : 0;
  Rack target_played_tiles;
  rack_set_dist_size_and_reset(&target_played_tiles, ld_size);
  Rack nontarget_known_tiles;
  rack_set_dist_size_and_reset(&nontarget_known_tiles, ld_size);
  Rack target_known_inference_tiles;
  rack_set_dist_size_and_reset(&target_known_inference_tiles, ld_size);

  AnalyzeArgs analyze_args = {0};
  analyze_args.game_history = config->game_history;
  config_fill_analyze_args(config, &analyze_args, &target_played_tiles,
                           &nontarget_known_tiles,
                           &target_known_inference_tiles);
  summary->show_mistakes = analyze_args.show_mistakes;
  ThreadControl *thread_control = analyze_args.sim_args.thread_control;
  AnalyzeCtx *ctx = NULL;
  if (arg0_is_directory) {
    int num_gcg_files = 0;
    char **gcg_files =
        get_files_in_directory(arg0, ".gcg", &num_gcg_files, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      error_stack_destroy(analyze_error_stack);
      return;
    }
    thread_control_print_formatted(analyze_args.sim_args.thread_control,
                                   "Analyzing %d game(s)\n", num_gcg_files);
    char *fingerprint = analysis_settings_fingerprint(config);
    for (int file_idx = 0; file_idx < num_gcg_files; file_idx++) {
      char *gcg_path = get_formatted_string("%s/%s", arg0, gcg_files[file_idx]);
      char *report_base = cut_off_after_last_char(gcg_path, '.');
      char *report_path = get_formatted_string("%s_report.txt", report_base);
      char *json_path = get_formatted_string("%s.analysis.json", report_base);
      free(report_base);

      // Load the game first so the requested players are known: an
      // existing analysis is reused only if its .analysis.json report is
      // complete, was made with these settings, and covers every one of
      // them.
      load_game_for_analysis(config, &analyze_args, gcg_path, player_list_str,
                             analyze_error_stack);
      free(gcg_path);
      AnalyzePlayerTotals player_stats[2] = {{0}, {0}};
      char *report_content = NULL;
      bool skipped = false;
      bool report_complete = false;
      if (error_stack_is_empty(analyze_error_stack)) {
        char *json_content = get_string_from_file_if_exists(json_path);
        skipped = json_content &&
                  analysis_json_read_totals(json_content, fingerprint,
                                            analyze_args.analyze_players,
                                            player_stats);
        free(json_content);
        report_complete = skipped;
        if (skipped) {
          report_content = get_string_from_file_if_exists(report_path);
        } else {
          analyze_args.json_path = json_path;
          analyze_args.settings_fingerprint = fingerprint;
          analyze_loaded_game(config, &analyze_args, &ctx, analyze_error_stack);
          analyze_args.json_path = NULL;
          analyze_args.settings_fingerprint = NULL;
        }
      }
      if (!error_stack_is_empty(analyze_error_stack)) {
        char *err_str = error_stack_get_string_and_reset(analyze_error_stack);
        thread_control_print_formatted(thread_control, "%s\n", err_str);
        if (!summary->error_details) {
          summary->error_details = string_builder_create();
        }
        string_builder_add_formatted_string(summary->error_details, "%s: %s\n",
                                            gcg_files[file_idx], err_str);
        free(err_str);
        summary->error_count++;
      } else {
        summary->success_count++;
        if (skipped) {
          summary->skipped_count++;
        } else {
          report_content = get_string_from_file_if_exists(report_path);
          char *json_content = get_string_from_file_if_exists(json_path);
          report_complete =
              json_content && analysis_json_read_totals(
                                  json_content, fingerprint,
                                  analyze_args.analyze_players, player_stats);
          free(json_content);
        }
        if (report_complete) {
          analyze_summary_add_game(summary, config->game_history,
                                   analyze_args.analyze_players, player_stats,
                                   report_content ? report_content : "",
                                   gcg_files[file_idx], file_idx, num_gcg_files,
                                   skipped, thread_control);
        }
      }
      free(report_content);
      free(report_path);
      free(json_path);
      if (!skipped && thread_control_get_status(thread_control) ==
                          THREAD_CONTROL_STATUS_USER_INTERRUPT) {
        summary->interrupted = true;
        summary->not_started_count += num_gcg_files - file_idx - 1;
        break;
      }
    }
    if (summary->num_player_stats > 1) {
      qsort(summary->player_stats, (size_t)summary->num_player_stats,
            sizeof(PlayerTournamentStats), compare_player_tournament_stats);
    }
    free(fingerprint);
    write_tournament_summary(arg0, summary, thread_control);
    for (int file_idx = 0; file_idx < num_gcg_files; file_idx++) {
      free(gcg_files[file_idx]);
    }
    free(gcg_files);
  } else {
    analyze_single_game(config, &analyze_args, &ctx, gcg_source,
                        player_list_str, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      summary->error_count++;
    } else {
      summary->success_count++;
      // Surface each player's Game Summary in the dialog, not just the
      // report file. Only human-readable reports contain these blocks.
      if (analyze_args.human_readable) {
        const char *gcg_filename =
            game_history_get_gcg_filename(config->game_history);
        char *base = cut_off_after_last_char(gcg_filename, '.');
        char *report_path = get_formatted_string("%s_report.txt", base);
        free(base);
        ErrorStack *read_error_stack = error_stack_create();
        char *content = get_string_from_file(report_path, read_error_stack);
        if (error_stack_is_empty(read_error_stack)) {
          StringBuilder *dialog_sb = string_builder_create();
          extract_game_summary_blocks(content, NULL, NULL, 0, dialog_sb);
          summary->dialog_summary =
              string_builder_dump_and_destroy(dialog_sb, NULL);
        }
        error_stack_destroy(read_error_stack);
        free(content);
        free(report_path);
      }
    }
  }
  analyze_ctx_destroy(ctx);
  error_stack_destroy(analyze_error_stack);
}

// Builds the display string for an analyze summary, consuming the
// summary's error_details string builder.
char *analyze_summary_to_string(AnalyzeSummary *summary) {
  int curr_row = 0;
  int curr_col = 0;
  StringGrid *sg = string_grid_create(4, 2, 1);
  string_grid_set_cell(sg, curr_row, curr_col++, string_duplicate("Success"));
  string_grid_set_cell(sg, curr_row, curr_col,
                       get_formatted_string("%d", summary->success_count));
  curr_row++;
  curr_col = 0;
  string_grid_set_cell(sg, curr_row, curr_col++, string_duplicate("Skipped"));
  string_grid_set_cell(sg, curr_row, curr_col,
                       get_formatted_string("%d", summary->skipped_count));
  curr_row++;
  curr_col = 0;
  string_grid_set_cell(sg, curr_row, curr_col++, string_duplicate("Error"));
  string_grid_set_cell(sg, curr_row, curr_col,
                       get_formatted_string("%d", summary->error_count));
  curr_row++;
  curr_col = 0;
  string_grid_set_cell(sg, curr_row, curr_col++, string_duplicate("Unstarted"));
  string_grid_set_cell(sg, curr_row, curr_col,
                       get_formatted_string("%d", summary->not_started_count));
  StringBuilder *summary_sb = string_builder_create();
  string_builder_add_string(summary_sb, "\n");
  string_builder_add_string_grid(summary_sb, sg, false);
  string_grid_destroy(sg);
  string_builder_add_string(
      summary_sb, summary->interrupted ? "\nFinished (user interrupt)\n"
                                       : "\nFinished (all games analyzed)\n");
  if (summary->error_details) {
    string_builder_add_string(summary_sb, "\n=== Errors ===\n");
    char *error_details_str =
        string_builder_dump_and_destroy(summary->error_details, NULL);
    string_builder_add_string(summary_sb, error_details_str);
    free(error_details_str);
    summary->error_details = NULL;
  }
  char *summary_str = string_builder_dump_and_destroy(summary_sb, NULL);
  return summary_str;
}

void execute_analyze(Config *config, ErrorStack *error_stack) {
  AnalyzeSummary summary = {0};
  impl_analyze(config, &summary, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    analyze_summary_free(&summary);
    return;
  }
  StringBuilder *summary_sb = string_builder_create();
  if (summary.dialog_summary) {
    string_builder_add_string(summary_sb, summary.dialog_summary);
  }
  if (summary.game_count > 0) {
    append_tournament_averages(summary_sb, &summary);
  }
  char *grid_str = analyze_summary_to_string(&summary);
  string_builder_add_string(summary_sb, grid_str);
  free(grid_str);
  char *summary_str = string_builder_dump_and_destroy(summary_sb, NULL);
  thread_control_print(config->thread_control, summary_str);
  free(summary_str);
  analyze_summary_free(&summary);
}

char *str_api_analyze(Config *config, ErrorStack *error_stack) {
  AnalyzeSummary summary = {0};
  impl_analyze(config, &summary, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    analyze_summary_free(&summary);
    return empty_string();
  }
  if (summary.dialog_summary) {
    char *dialog_summary = summary.dialog_summary;
    summary.dialog_summary = NULL;
    analyze_summary_free(&summary);
    return dialog_summary;
  }
  StringBuilder *sb = string_builder_create();
  if (summary.game_count > 0) {
    append_tournament_averages(sb, &summary);
  }
  char *grid_str = analyze_summary_to_string(&summary);
  string_builder_add_string(sb, grid_str);
  free(grid_str);
  char *result = string_builder_dump_and_destroy(sb, NULL);
  analyze_summary_free(&summary);
  return result;
}

Config *config_create(const ConfigArgs *config_args, ErrorStack *error_stack) {
  Config *config = calloc_or_die(1, sizeof(Config));
  // Set the values specified by the args first
  if (!config_args || !config_args->data_paths) {
    config->data_paths = string_duplicate(DEFAULT_DATA_PATHS);
  } else {
    config->data_paths = string_duplicate(config_args->data_paths);
  }
  if (!config_args || !config_args->settings_filename) {
    config->settings_filename = string_duplicate(DEFAULT_SETTINGS_FILENAME);
  } else {
    config->settings_filename =
        string_duplicate(config_args->settings_filename);
  }
  bool default_use_wmp = true;
  config->auto_table_cap_bytes = CONFIG_AUTO_TABLE_CAP_BYTES;
  if (config_args) {
    default_use_wmp = config_args->use_wmp;
    config->build_missing_wordmaps = config_args->build_missing_wordmaps;
    if (config_args->auto_table_cap_bytes > 0) {
      config->auto_table_cap_bytes = config_args->auto_table_cap_bytes;
    }
  }
  // Attempt to load fields that might fail first
  config->board_layout =
      board_layout_create_default(config->data_paths, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_BOARD_LAYOUT_ERROR,
        string_duplicate(
            "encountered an error loading the default board layout"));
    config_destroy(config);
    return NULL;
  }

  // win_pcts is loaded lazily on first use (simulation, etc.)
  config->win_pcts = NULL;
  config->win_pct_explicit_name = NULL;

  // Command parsed from string input
#define cmd(token, name, n_req, n_val, func, stat, hotkey)                     \
  parsed_arg_create(config, token, name, n_req, n_val, execute_##func,         \
                    str_api_##func, status_##stat, hotkey, true)

  // Non-command arg
#define arg(token, name, n_req, n_val)                                         \
  parsed_arg_create(config, token, name, n_req, n_val, execute_fatal,          \
                    str_api_fatal, status_generic, false, false)

  cmd(ARG_TOKEN_HELP, "help", 0, 1, help, generic, false);
  cmd(ARG_TOKEN_VERSION, "version", 0, 0, version, generic, false);
  cmd(ARG_TOKEN_BUILDERS, "builders", 0, 0, builders, generic, false);
  cmd(ARG_TOKEN_DATA, "data", 1, 3, data, generic, false);
  cmd(ARG_TOKEN_SET, "setoptions", 0, 0, noop, generic, false);
  cmd(ARG_TOKEN_CGP, "cgp", 4, 4, load_cgp, generic, false);
  cmd(ARG_TOKEN_LOAD, "load", 1, 1, load_gcg, generic, false);
  cmd(ARG_TOKEN_ANALYZE, "analyze", 0, 2, analyze, generic, false);
  cmd(ARG_TOKEN_NEW_GAME, "newgame", 0, 1, new_game, generic, false);
  cmd(ARG_TOKEN_EXPORT, "export", 0, 1, export, generic, true);
  cmd(ARG_TOKEN_CNOTE, "cnote", 1, 1, cnote, generic, false);
  cmd(ARG_TOKEN_COMMIT, "commit", 1, 3, commit, generic, true);
  cmd(ARG_TOKEN_TOP_COMMIT, "tcommit", 0, 1, top_commit, generic, true);
  cmd(ARG_TOKEN_CHALLENGE, "challenge", 0, 1, challenge, generic, false);
  cmd(ARG_TOKEN_UNCHALLENGE, "unchallenge", 0, 1, unchallenge, generic, false);
  cmd(ARG_TOKEN_OVERTIME, "overtimepenalty", 2, 2, overtime, generic, false);
  cmd(ARG_TOKEN_DOUBLE, "double", 0, 0, double, generic, false);
  cmd(ARG_TOKEN_ACCEPT, "accept", 0, 0, accept, generic, false);
  cmd(ARG_TOKEN_DECLINE, "decline", 0, 0, decline, generic, false);
  cmd(ARG_TOKEN_SWITCH_NAMES, "switchnames", 0, 0, switch_names, generic,
      false);
  cmd(ARG_TOKEN_SHOW_GAME, "shgame", 0, 0, show_game, generic, true);
  cmd(ARG_TOKEN_SHOW_MOVES, "shmoves", 0, 2, show_moves_or_sim_results, generic,
      false);
  cmd(ARG_TOKEN_THREATS, "threats", 0, 2, threats, generic, false);
  cmd(ARG_TOKEN_SHOW_INFERENCE, "shinference", 0, 1, show_inference, generic,
      false);
  cmd(ARG_TOKEN_SHOW_ENDGAME, "shendgame", 0, 1, show_endgame, generic, false);
  cmd(ARG_TOKEN_SHOW_PEG, "shpeg", 0, 1, show_peg, peg, false);
  cmd(ARG_TOKEN_SHOW_HEAT_MAP, "heatmap", 1, 3, show_heat_map, generic, false);
  cmd(ARG_TOKEN_MOVES, "addmoves", 1, 1, add_moves, generic, true);
  cmd(ARG_TOKEN_RACK, "rack", 1, 1, set_rack, generic, true);
  cmd(ARG_TOKEN_RANDOM_RACK, "rrack", 0, 0, set_random_rack, generic, true);
  cmd(ARG_TOKEN_GEN, "generate", 0, 0, move_gen, generic, true);
  cmd(ARG_TOKEN_SIM, "simulate", 0, 1, sim, sim, false);
  cmd(ARG_TOKEN_RLAMC_SIM, "rsimulate", 0, 1, rlamc_sim, sim, false);
  cmd(ARG_TOKEN_SNOPRUNE, "snoprune", 0, 1, snoprune, snoprune, false);
  cmd(ARG_TOKEN_GEN_AND_SIM, "gsimulate", 0, 1, gen_and_sim, gen_and_sim,
      false);
  cmd(ARG_TOKEN_RACK_AND_GEN, "rg", 1, 1, rack_and_gen, generic, false);
  cmd(ARG_TOKEN_RACK_AND_GEN_AND_SIM, "rgsimulate", 1, 2, rack_and_gen_and_sim,
      rack_and_gen_and_sim, false);
  cmd(ARG_TOKEN_INFER, "infer", 0, 5, infer, generic, false);
  cmd(ARG_TOKEN_ENDGAME, "endgame", 0, 2, endgame, endgame, false);
  cmd(ARG_TOKEN_PEG, "peg", 0, 2, peg, peg, false);
  cmd(ARG_TOKEN_CHOOSE, "choose", 1, 4, choose, generic, false);
  cmd(ARG_TOKEN_CHALLENGE_DECIDE, "decidechallenge", 1, 5, challenge_decide,
      generic, false);
  cmd(ARG_TOKEN_CHOOSE_CUBE, "choosecube", 0, 1, choose_cube, generic, false);
  cmd(ARG_TOKEN_AUTOPLAY, "autoplay", 2, 2, autoplay, autoplay, false);
  cmd(ARG_TOKEN_CONVERT, "convert", 2, 5, convert, generic, false);
  cmd(ARG_TOKEN_CONTRIBUTE, "contribute", 0, 1, contribute, generic, false);
  cmd(ARG_TOKEN_LEAVE_GEN, "leavegen", 2, 2, leave_gen, generic, false);
  cmd(ARG_TOKEN_CENSUS, "census", 1, 3, census, generic, false);
  cmd(ARG_TOKEN_LEAVE_BLEND, "leaveblend", 4, 4, leave_blend, generic, false);
  cmd(ARG_TOKEN_PAT_GEN, "patgen", 1, 2, pat_gen, generic, false);
  cmd(ARG_TOKEN_PEG_FIT, "pegfit", 3, 5, peg_fit, generic, false);
  cmd(ARG_TOKEN_INFERENCE_TEMPERATURE_FIT, "inftempfit", 1, 2,
      inference_temperature_fit, generic, false);
  cmd(ARG_TOKEN_CREATE_DATA, "createdata", 2, 3, create_data, generic, false);
  cmd(ARG_TOKEN_NEXT, "next", 0, 0, next, generic, true);
  cmd(ARG_TOKEN_PREVIOUS, "previous", 0, 0, previous, generic, true);
  cmd(ARG_TOKEN_GOTO, "goto", 1, 1, goto, generic, false);
  cmd(ARG_TOKEN_NOTE, "note", 1, 1, note, generic, false);
  cmd(ARG_TOKEN_P1_NAME, "p1", 1, 1, set_player_one_name, generic, false);
  cmd(ARG_TOKEN_P2_NAME, "p2", 1, 1, set_player_two_name, generic, false);

  arg(ARG_TOKEN_DATA_PATH, "path", 1, 1);
  arg(ARG_TOKEN_DATA_RELEASE, "release", 1, 1);
  arg(ARG_TOKEN_BINGO_BONUS, "bb", 1, 1);
  arg(ARG_TOKEN_CHALLENGE_BONUS, "cb", 1, 1);
  arg(ARG_TOKEN_CUBE, "cube", 1, 1);
  arg(ARG_TOKEN_CUBE_PLAYER, "cubeplayer", 1, 1);
  arg(ARG_TOKEN_P1_CUBE_PLAYER, "cubeplayer1", 1, 1);
  arg(ARG_TOKEN_P2_CUBE_PLAYER, "cubeplayer2", 1, 1);
  arg(ARG_TOKEN_CUBE_STYLES, "cubestyles", 1, 1);
  arg(ARG_TOKEN_GCG_SCORES, "gcgscores", 1, 1);
  arg(ARG_TOKEN_BOARD_LAYOUT, "bdn", 1, 1);
  arg(ARG_TOKEN_GAME_VARIANT, "var", 1, 1);
  arg(ARG_TOKEN_LETTER_DISTRIBUTION, "ld", 1, 1);
  arg(ARG_TOKEN_LEXICON, "lex", 1, 1);
  arg(ARG_TOKEN_USE_WMP, "wmp", 1, 1);
  arg(ARG_TOKEN_LEAVES, "leaves", 1, 1);
  arg(ARG_TOKEN_PAT, "pat", 1, 1);
  arg(ARG_TOKEN_PAT_CLASSES, "patclasses", 1, 1);
  arg(ARG_TOKEN_PAT_CANDIDATES, "patcand", 1, 1);
  arg(ARG_TOKEN_PAT_ROLLOUT, "patrollout", 1, 1);
  arg(ARG_TOKEN_PAT_ROLLOUT_CLASSES, "patrolloutclasses", 1, 1);
  arg(ARG_TOKEN_PAT_ROLLOUT_FAST, "patrolloutfast", 1, 1);
  arg(ARG_TOKEN_PEG_ADJUST, "pegadjust", 1, 1);
  arg(ARG_TOKEN_POOL_SHIFT, "poolshift", 1, 1);
  arg(ARG_TOKEN_P1_LEXICON, "l1", 1, 1);
  arg(ARG_TOKEN_P1_USE_WMP, "w1", 1, 1);
  arg(ARG_TOKEN_P1_LEAVES, "k1", 1, 1);
  arg(ARG_TOKEN_P1_PAT, "pat1", 1, 1);
  arg(ARG_TOKEN_P1_PAT_CLASSES, "patclasses1", 1, 1);
  arg(ARG_TOKEN_P1_PAT_CANDIDATES, "patcand1", 1, 1);
  arg(ARG_TOKEN_P1_PAT_ROLLOUT, "patrollout1", 1, 1);
  arg(ARG_TOKEN_P1_PAT_ROLLOUT_CLASSES, "patrolloutclasses1", 1, 1);
  arg(ARG_TOKEN_P1_PAT_ROLLOUT_FAST, "patrolloutfast1", 1, 1);
  arg(ARG_TOKEN_P1_PEG_ADJUST, "pegadjust1", 1, 1);
  arg(ARG_TOKEN_P1_POOL_SHIFT, "poolshift1", 1, 1);
  arg(ARG_TOKEN_P1_MOVE_SORT_TYPE, "s1", 1, 1);
  arg(ARG_TOKEN_P1_MOVE_RECORD_TYPE, "r1", 1, 1);
  arg(ARG_TOKEN_P2_LEXICON, "l2", 1, 1);
  arg(ARG_TOKEN_P2_USE_WMP, "w2", 1, 1);
  arg(ARG_TOKEN_P2_LEAVES, "k2", 1, 1);
  arg(ARG_TOKEN_P2_PAT, "pat2", 1, 1);
  arg(ARG_TOKEN_P2_PAT_CLASSES, "patclasses2", 1, 1);
  arg(ARG_TOKEN_P2_PAT_CANDIDATES, "patcand2", 1, 1);
  arg(ARG_TOKEN_P2_PAT_ROLLOUT, "patrollout2", 1, 1);
  arg(ARG_TOKEN_P2_PAT_ROLLOUT_CLASSES, "patrolloutclasses2", 1, 1);
  arg(ARG_TOKEN_P2_PAT_ROLLOUT_FAST, "patrolloutfast2", 1, 1);
  arg(ARG_TOKEN_P2_PEG_ADJUST, "pegadjust2", 1, 1);
  arg(ARG_TOKEN_P2_POOL_SHIFT, "poolshift2", 1, 1);
  arg(ARG_TOKEN_P2_MOVE_SORT_TYPE, "s2", 1, 1);
  arg(ARG_TOKEN_P2_MOVE_RECORD_TYPE, "r2", 1, 1);
  arg(ARG_TOKEN_WIN_PCT, "winpct", 1, 1);
  arg(ARG_TOKEN_PLIES, "plies", 1, 1);
  arg(ARG_TOKEN_SHPLIES, "shplies", 1, 1);
  arg(ARG_TOKEN_SHOW_BU, "showbu", 1, 1);
  arg(ARG_TOKEN_ENDGAME_PLIES, "eplies", 1, 1);
  arg(ARG_TOKEN_ENDGAME_TOP_K, "etopk", 1, 1);
  arg(ARG_TOKEN_ENDGAME_TIME_LIMIT, "etlim", 1, 1);
  arg(ARG_TOKEN_ENDGAME_BEST_REPLY, "ebestreply", 1, 1);
  arg(ARG_TOKEN_PEG_TOP_K, "pegtopk", 1, 1);
  arg(ARG_TOKEN_PEG_TIME_LIMIT, "pegtlim", 1, 1);
  arg(ARG_TOKEN_PEG_PLIES, "pegplies", 1, 1);
  arg(ARG_TOKEN_PEG_STRIDE, "pegstride", 1, 1);
  arg(ARG_TOKEN_PEG_NOPRUNE, "pnoprune", 1, 1);
  arg(ARG_TOKEN_PEG_PESSIMISTIC, "pegpess", 1, 1);
  arg(ARG_TOKEN_PEG_SPREAD, "pegspread", 1, 1);
  arg(ARG_TOKEN_PEG_NESTED, "pegnested", 1, 1);
  arg(ARG_TOKEN_PEG_OUTCOMES, "pegoutcomes", 1, 1);
  arg(ARG_TOKEN_PEG_JSON, "pegjson", 1, 1);
  arg(ARG_TOKEN_PEG_OUT_WIDTH, "pegoutwidth", 1, 1);
  arg(ARG_TOKEN_PEG_OUT_LINES, "pegoutlines", 1, 1);
  arg(ARG_TOKEN_NUMBER_OF_PLAYS, "numplays", 1, 1);
  arg(ARG_TOKEN_MAX_NUMBER_OF_DISPLAY_PLAYS, "maxnumdplays", 1, 1);
  arg(ARG_TOKEN_NUMBER_OF_SMALL_PLAYS, "numsmallplays", 1, 1);
  arg(ARG_TOKEN_MAX_ITERATIONS, "iterations", 1, 1);
  arg(ARG_TOKEN_MOVEGEN_LIMIT, "movegenlimit", 1, 1);
  arg(ARG_TOKEN_MIN_PLAY_ITERATIONS, "minplayiterations", 1, 1);
  arg(ARG_TOKEN_STOP_COND_PCT, "scondition", 1, 1);
  arg(ARG_TOKEN_INFERENCE_TEMP, "inftemp", 1, 1);
  arg(ARG_TOKEN_P1_INFERENCE_TEMP, "inftemp1", 1, 1);
  arg(ARG_TOKEN_P2_INFERENCE_TEMP, "inftemp2", 1, 1);
  arg(ARG_TOKEN_INFERENCE_TEMPERATURES, "inftemps", 1, 1);
  arg(ARG_TOKEN_P1_INFERENCE_TEMPERATURES, "inftemps1", 1, 1);
  arg(ARG_TOKEN_P2_INFERENCE_TEMPERATURES, "inftemps2", 1, 1);
  arg(ARG_TOKEN_INFERENCE_MARGIN, "imargin", 1, 1);
  arg(ARG_TOKEN_INFERENCE_CARRY, "icarry", 1, 1);
  arg(ARG_TOKEN_INFERENCE_CUBE, "icube", 1, 1);
  arg(ARG_TOKEN_P1_INFERENCE_CUBE, "icube1", 1, 1);
  arg(ARG_TOKEN_P2_INFERENCE_CUBE, "icube2", 1, 1);
  arg(ARG_TOKEN_INFERENCE_BELIEF, "ibelief", 1, 1);
  arg(ARG_TOKEN_INFERENCE_STEER, "isteer", 1, 1);
  arg(ARG_TOKEN_INFERENCE_STEER_RACKS, "isteerracks", 1, 1);
  arg(ARG_TOKEN_INFERENCE_STEER_ROLLOUTS, "isteerrollouts", 1, 1);
  arg(ARG_TOKEN_INFERENCE_STEER_BAG, "isteerbag", 1, 1);
  arg(ARG_TOKEN_MOVEGEN_MARGIN, "mmargin", 1, 1);
  arg(ARG_TOKEN_USE_GAME_PAIRS, "gp", 1, 1);
  arg(ARG_TOKEN_USE_SMALL_PLAYS, "sp", 1, 1);
  arg(ARG_TOKEN_SIM_WITH_INFERENCE, "sinfer", 1, 1);
  arg(ARG_TOKEN_SIM_MARGIN_FORECAST, "smargin", 1, 1);
  arg(ARG_TOKEN_SIM_BAG_CYCLE, "sbagcycle", 1, 1);
  arg(ARG_TOKEN_SIM_TIME_LIMIT_INCLUDES_INFERENCE, "tliminfer", 1, 1);
  arg(ARG_TOKEN_SIM_CENSUS_ROLLOUT, "scensus", 1, 1);
  arg(ARG_TOKEN_LAMC, "lamc", 1, 1);
  arg(ARG_TOKEN_LAMC_POOL, "lamcpool", 1, 1);
  arg(ARG_TOKEN_LAMC_KEEP, "lamckeep", 1, 1);
  arg(ARG_TOKEN_LAMC_SEED_PLAYS, "lamcseed", 1, 1);
  arg(ARG_TOKEN_LAMC_SHALLOW, "lamcshallow", 1, 1);
  arg(ARG_TOKEN_LAMC_ROUNDS, "lamcrounds", 1, 1);
  arg(ARG_TOKEN_LAMC_STABLE, "lamcstable", 1, 1);
  arg(ARG_TOKEN_LAMC_EXPLORE, "lamcexplore", 1, 1);
  arg(ARG_TOKEN_LAMC_UNIVERSE, "lamcuniverse", 1, 1);
  arg(ARG_TOKEN_LAMC_EVALUATED, "lamcevaluated", 1, 1);
  arg(ARG_TOKEN_LAMC_FINALISTS, "lamcfinal", 1, 1);
  arg(ARG_TOKEN_LAMC_FEATURES, "lamcfeatures", 1, 1);
  arg(ARG_TOKEN_LAMC_LENGTH, "lamclength", 1, 1);
  arg(ARG_TOKEN_LAMC_BETA, "lamcbeta", 1, 1);
  arg(ARG_TOKEN_LAMC_MAX_BAG, "lamcmaxbag", 1, 1);
  arg(ARG_TOKEN_LAMC_STATIC_FINALISTS, "lamcfinalstatic", 1, 1);
  arg(ARG_TOKEN_LAMC_REFINE, "lamcrefine", 1, 1);
  arg(ARG_TOKEN_LAMC_TWINS, "lamctwins", 1, 1);
  arg(ARG_TOKEN_USE_HEAT_MAP, "useheatmap", 1, 1);
  arg(ARG_TOKEN_HUMAN_READABLE, "hr", 1, 1);
  arg(ARG_TOKEN_SHOW_MISTAKES, "mistakes", 1, 1);
  arg(ARG_TOKEN_ANALYZE_PEG_MAX_BAG, "apegmaxbag", 1, 1);
  arg(ARG_TOKEN_ANALYZE_ENDGAME_SPREAD, "aegspread", 1, 1);
  arg(ARG_TOKEN_ANALYZE_RLAMC_MAX_BAG, "arlamcbag", 1, 1);
  arg(ARG_TOKEN_WRITE_BUFFER_SIZE, "wb", 1, 1);
  arg(ARG_TOKEN_RANDOM_SEED, "seed", 1, 1);
  arg(ARG_TOKEN_NUMBER_OF_THREADS, "threads", 1, 1);
  arg(ARG_TOKEN_PRINT_INTERVAL, "pfrequency", 1, 1);
  arg(ARG_TOKEN_EXEC_MODE, "mode", 1, 1);
  arg(ARG_TOKEN_TT_FRACTION_OF_MEM, "ttfraction", 1, 1);
  arg(ARG_TOKEN_TIME_LIMIT, "tlim", 1, 1);
  arg(ARG_TOKEN_SAMPLING_RULE, "sr", 1, 1);
  arg(ARG_TOKEN_THRESHOLD, "threshold", 1, 1);
  arg(ARG_TOKEN_CUTOFF, "cutoff", 1, 1);
  arg(ARG_TOKEN_CERTAIN_MARGIN, "certainmargin", 1, 1);
  arg(ARG_TOKEN_P1_CERTAIN_MARGIN, "certainmargin1", 1, 1);
  arg(ARG_TOKEN_P2_CERTAIN_MARGIN, "certainmargin2", 1, 1);
  arg(ARG_TOKEN_PRUNE_MARGIN, "prunemargin", 1, 1);
  arg(ARG_TOKEN_P1_PRUNE_MARGIN, "prunemargin1", 1, 1);
  arg(ARG_TOKEN_P2_PRUNE_MARGIN, "prunemargin2", 1, 1);
  arg(ARG_TOKEN_PRUNE_SAMPLES, "prunesamples", 1, 1);
  arg(ARG_TOKEN_P1_PRUNE_SAMPLES, "prunesamples1", 1, 1);
  arg(ARG_TOKEN_P2_PRUNE_SAMPLES, "prunesamples2", 1, 1);
  arg(ARG_TOKEN_UTILITY_W_WINPCT, "uwin", 1, 1);
  arg(ARG_TOKEN_UTILITY_W_SPREAD, "uspread", 1, 1);
  arg(ARG_TOKEN_UTILITY_SPREAD_SCALE, "uspreadscale", 1, 1);
  arg(ARG_TOKEN_P1_UTILITY_W_WINPCT, "uwin1", 1, 1);
  arg(ARG_TOKEN_P2_UTILITY_W_WINPCT, "uwin2", 1, 1);
  arg(ARG_TOKEN_P1_UTILITY_W_SPREAD, "uspread1", 1, 1);
  arg(ARG_TOKEN_P2_UTILITY_W_SPREAD, "uspread2", 1, 1);
  arg(ARG_TOKEN_P1_UTILITY_SPREAD_SCALE, "uspreadscale1", 1, 1);
  arg(ARG_TOKEN_P2_UTILITY_SPREAD_SCALE, "uspreadscale2", 1, 1);
  arg(ARG_TOKEN_P1_SIM_PLIES, "pl1", 1, 1);
  arg(ARG_TOKEN_P2_SIM_PLIES, "pl2", 1, 1);
  arg(ARG_TOKEN_P1_NUM_PLAYS, "np1", 1, 1);
  arg(ARG_TOKEN_P2_NUM_PLAYS, "np2", 1, 1);
  arg(ARG_TOKEN_P1_STOP_COND_PCT, "sc1", 1, 1);
  arg(ARG_TOKEN_P2_STOP_COND_PCT, "sc2", 1, 1);
  arg(ARG_TOKEN_P1_MAX_ITERATIONS, "i1", 1, 1);
  arg(ARG_TOKEN_P2_MAX_ITERATIONS, "i2", 1, 1);
  arg(ARG_TOKEN_P1_MIN_PLAY_ITERATIONS, "mi1", 1, 1);
  arg(ARG_TOKEN_P2_MIN_PLAY_ITERATIONS, "mi2", 1, 1);
  arg(ARG_TOKEN_PAT_LABEL_PLIES, "patplies", 1, 1);
  arg(ARG_TOKEN_P1_SIM_WITH_INFERENCE, "si1", 1, 1);
  arg(ARG_TOKEN_P2_SIM_WITH_INFERENCE, "si2", 1, 1);
  arg(ARG_TOKEN_P1_SIM_MARGIN_FORECAST, "sm1", 1, 1);
  arg(ARG_TOKEN_P2_SIM_MARGIN_FORECAST, "sm2", 1, 1);
  arg(ARG_TOKEN_P1_SIM_BAG_CYCLE, "sbc1", 1, 1);
  arg(ARG_TOKEN_P2_SIM_BAG_CYCLE, "sbc2", 1, 1);
  arg(ARG_TOKEN_P1_LAMC, "lamc1", 1, 1);
  arg(ARG_TOKEN_P2_LAMC, "lamc2", 1, 1);
  arg(ARG_TOKEN_RLAMC, "rlamc", 1, 1);
  arg(ARG_TOKEN_P1_RLAMC, "rlamc1", 1, 1);
  arg(ARG_TOKEN_P2_RLAMC, "rlamc2", 1, 1);
  arg(ARG_TOKEN_RLAMC_DEPTH, "rlamcdepth", 1, 1);
  arg(ARG_TOKEN_RLAMC_PLIES, "rlamcplies", 1, 1);
  arg(ARG_TOKEN_RLAMC_PEG, "rlamcpeg", 1, 1);
  arg(ARG_TOKEN_RLAMC_CACHE, "rlamccache", 1, 1);
  arg(ARG_TOKEN_RLAMC_SAMPLES, "rlamcsamples", 1, 1);
  arg(ARG_TOKEN_RLAMC_HORIZON, "rlamchorizon", 1, 1);
  arg(ARG_TOKEN_RLAMC_FINISH, "rlamcfinish", 1, 1);
  arg(ARG_TOKEN_RLAMC_POOL, "rlamcpool", 1, 1);
  arg(ARG_TOKEN_RLAMC_ROUNDS, "rlamcrounds", 1, 1);
  arg(ARG_TOKEN_RLAMC_BINGO, "rlamcbingo", 1, 1);
  arg(ARG_TOKEN_RLAMC_BINGO_BAG, "rlamcbingobag", 1, 1);
  arg(ARG_TOKEN_RLAMC_SPLITS, "rlamcsplits", 1, 1);
  arg(ARG_TOKEN_RLAMC_SEARCH, "rlamcsearch", 1, 1);
  arg(ARG_TOKEN_RLAMC_K, "rlamck", 1, 1);
  arg(ARG_TOKEN_RLAMC_MARGIN, "rlamcmargin", 1, 1);
  arg(ARG_TOKEN_AUTOPLAY_STATIC_BAG, "apstaticbag", 1, 1);
  arg(ARG_TOKEN_SIM_FINISH, "sfinish", 1, 1);
  arg(ARG_TOKEN_P1_SIM_FINISH, "sfinish1", 1, 1);
  arg(ARG_TOKEN_P2_SIM_FINISH, "sfinish2", 1, 1);
  arg(ARG_TOKEN_P1_TIME_LIMIT, "tl1", 1, 1);
  arg(ARG_TOKEN_P2_TIME_LIMIT, "tl2", 1, 1);
  arg(ARG_TOKEN_MOVE_BUDGET, "movebudget", 1, 1);
  arg(ARG_TOKEN_P1_MOVE_BUDGET, "mb1", 1, 1);
  arg(ARG_TOKEN_P2_MOVE_BUDGET, "mb2", 1, 1);
  arg(ARG_TOKEN_BOOK, "book", 1, 1);
  arg(ARG_TOKEN_P1_BOOK, "book1", 1, 1);
  arg(ARG_TOKEN_P2_BOOK, "book2", 1, 1);
  arg(ARG_TOKEN_OPENING_BOOK, "obook", 1, 1);
  arg(ARG_TOKEN_SIM_USE_BOOK, "sbook", 1, 1);
  arg(ARG_TOKEN_P1_PLAY_CHOOSER_TIME, "pc1", 1, 1);
  arg(ARG_TOKEN_P2_PLAY_CHOOSER_TIME, "pc2", 1, 1);
#define PLAY_CHOOSER_SETTING_ARGS(token, name, kind, least, most)              \
  arg(ARG_TOKEN_##token, name, 1, 1);                                          \
  arg(ARG_TOKEN_P1_##token, name "1", 1, 1);                                   \
  arg(ARG_TOKEN_P2_##token, name "2", 1, 1);
  PLAY_CHOOSER_SETTINGS(PLAY_CHOOSER_SETTING_ARGS)
#undef PLAY_CHOOSER_SETTING_ARGS
  arg(ARG_TOKEN_OVERTIME_PENALTY_POINTS, "otpenalty", 1, 1);
  arg(ARG_TOKEN_OVERTIME_PERIOD, "otperiod", 1, 1);
  arg(ARG_TOKEN_P1_THRESHOLD, "th1", 1, 1);
  arg(ARG_TOKEN_P2_THRESHOLD, "th2", 1, 1);
  arg(ARG_TOKEN_P1_SAMPLING_RULE, "sa1", 1, 1);
  arg(ARG_TOKEN_P2_SAMPLING_RULE, "sa2", 1, 1);
  arg(ARG_TOKEN_P1_INFERENCE_MARGIN, "im1", 1, 1);
  arg(ARG_TOKEN_P2_INFERENCE_MARGIN, "im2", 1, 1);
  arg(ARG_TOKEN_P1_ENDGAME_PLIES, "eplies1", 1, 1);
  arg(ARG_TOKEN_P2_ENDGAME_PLIES, "eplies2", 1, 1);
  arg(ARG_TOKEN_P1_PEG_MAX_BAG, "pegbag1", 1, 1);
  arg(ARG_TOKEN_P2_PEG_MAX_BAG, "pegbag2", 1, 1);
  arg(ARG_TOKEN_P1_PEG_TOP_K, "pegtopk1", 1, 1);
  arg(ARG_TOKEN_P2_PEG_TOP_K, "pegtopk2", 1, 1);
  arg(ARG_TOKEN_P1_PEG_STRIDE, "pegstride1", 1, 1);
  arg(ARG_TOKEN_P2_PEG_STRIDE, "pegstride2", 1, 1);
  arg(ARG_TOKEN_P1_PEG_PESSIMISTIC, "pegpess1", 1, 1);
  arg(ARG_TOKEN_P2_PEG_PESSIMISTIC, "pegpess2", 1, 1);
  arg(ARG_TOKEN_P1_PEG_NESTED, "pegnested1", 1, 1);
  arg(ARG_TOKEN_P2_PEG_NESTED, "pegnested2", 1, 1);
  arg(ARG_TOKEN_PEG_NESTED_CAND_CAPS, "pegncaps", 1, 1);
  arg(ARG_TOKEN_PEG_NESTED_DEPTH, "pegndepth", 1, 1);
  arg(ARG_TOKEN_PEG_NESTED_STRIDES, "pegnstrides", 1, 1);
  arg(ARG_TOKEN_MULTI_THREADING_MODE, "mtmode", 1, 1);
  arg(ARG_TOKEN_PRINT_BOARDS, "printboards", 1, 1);
  arg(ARG_TOKEN_BOARD_COLOR, "boardcolor", 1, 1);
  arg(ARG_TOKEN_BOARD_TILE_GLYPHS, "boardtiles", 1, 1);
  arg(ARG_TOKEN_BOARD_BORDER, "boardborder", 1, 1);
  arg(ARG_TOKEN_BOARD_COLUMN_LABEL, "boardcolumns", 1, 1);
  arg(ARG_TOKEN_ON_TURN_MARKER, "onturnmarker", 1, 1);
  arg(ARG_TOKEN_ON_TURN_COLOR, "onturncolor", 1, 1);
  arg(ARG_TOKEN_ON_TURN_SCORE_STYLE, "onturnscore", 1, 1);
  arg(ARG_TOKEN_PRETTY, "pretty", 1, 1);
  arg(ARG_TOKEN_PRINT_ON_FINISH, "printonfinish", 1, 1);
  arg(ARG_TOKEN_SHOW_PROMPT, "shprompt", 1, 1);
  arg(ARG_TOKEN_SAVE_SETTINGS, "savesettings", 1, 1);
  arg(ARG_TOKEN_SETTINGS_VERSION, "fileversion", 1, 1);
  arg(ARG_TOKEN_AUTOSAVE_GCG, "autosavegcg", 1, 1);
  arg(ARG_TOKEN_FG_REQUIRED, "fgrequired", 1, 1);
  arg(ARG_TOKEN_SHOW_GAME_WITH_MOVES, "shwithmoves", 1, 1);

#undef cmd
#undef arg

  // Set shortest disambiguous command hints
  Trie *trie = trie_create();
  for (size_t i = 0; i < NUMBER_OF_ARG_TOKENS; i++) {
    const char *name = config->pargs[i]->name;
    trie_add_word(trie, name);
    config->pargs[i]->shortest_unambiguous_name = string_duplicate(name);
  }
  for (size_t i = 0; i < NUMBER_OF_ARG_TOKENS; i++) {
    const char *name = config->pargs[i]->name;
    const size_t name_len = string_length(name);
    const int su_index = trie_get_shortest_unambiguous_index(trie, name);
    // When a name is a prefix of another (e.g. "pat" vs "pat1"/"pat2"),
    // the trie walks all the way to the end of the name and returns
    // name_len + 1. Capping keeps the full name as the unambiguous form
    // and avoids writing past the string's null terminator.
    if ((size_t)su_index < name_len) {
      config->pargs[i]->shortest_unambiguous_name[su_index] = '\0';
    }
  }
  trie_destroy(trie);

  config->exec_parg_token = NUMBER_OF_ARG_TOKENS;
  config->ld_changed = false;
  config->exec_mode = EXEC_MODE_ASYNC;
  config->bingo_bonus = DEFAULT_BINGO_BONUS;
  config->challenge_bonus = DEFAULT_CHALLENGE_BONUS;
  config->cube_limit = CUBE_LIMIT_OFF;
  config->cube_styles[0] = (CubeStyle){.type = CUBE_STYLE_MIXED};
  config->cube_styles[1] = (CubeStyle){.type = CUBE_STYLE_MIXED};
  config->compared_cube_styles =
      (CubeStyleList){.styles = {{.type = CUBE_STYLE_MIXED},
                                 {.type = CUBE_STYLE_NEVER_DOUBLES}},
                      .num_styles = 2};
  config->gcg_scores = GCG_SCORES_RECORDED;
  config->num_plays = CONFIG_DEFAULT_NUM_PLAYS;
  config->max_num_display_plays = 15;
  config->position_play_caps[0] = 0;
  config->position_play_caps[1] = 0;
  config->num_small_plays = DEFAULT_SMALL_MOVE_LIST_CAPACITY;
  config->plies = 5;
  config->shplies = CONFIG_DEFAULT_SHPLIES;
  config->show_bu = false;
  config->endgame_plies = 6;
  config->endgame_plies_set = false;
  config->analyze_endgame_spread = false;
  config->endgame_top_k = 1;
  config->endgame_best_reply_shortcuts = true;
  // -1 = no peg results yet; 0 stages = built-in schedule; 0 stride = solver
  // default; rational opponent; no only-solve / never-prune restrictions.
  config->peg_result.last_completed_stage = -1;
  config->peg_poll = peg_poll_create();
  cpthread_mutex_init(&config->peg_status_mutex);
  config->peg_num_stages = 0;
  config->peg_plies = CONFIG_DEFAULT_PEG_PLIES;
  config->leavegen_max_games = 0;
  config->leavegen_write_files = true;
  config->peg_scenario_stride = 0;
  config->peg_pessimistic = true;
  config->peg_rank_spread = false;
  config->peg_nested = true;
  config->peg_nested_cand_caps_set = false;
  config->peg_nested_depth_set = false;
  config->peg_nested_strides_set = false;
  config->peg_show_outcomes = true;
  config->peg_out_width = 200;
  config->peg_out_lines = 1;
  config->peg_last_set_str = NULL;
  config->peg_last_moves_str = NULL;
  config->inference_temperature =
      int_to_equity(CONFIG_DEFAULT_INFERENCE_TEMPERATURE);
  config->p1_inference_temperature =
      int_to_equity(CONFIG_DEFAULT_INFERENCE_TEMPERATURE);
  config->p2_inference_temperature =
      int_to_equity(CONFIG_DEFAULT_INFERENCE_TEMPERATURE);
  config->inference_cube_trust = CONFIG_DEFAULT_INFERENCE_CUBE_TRUST;
  config->player_inference_cube_trust[0] = CONFIG_DEFAULT_INFERENCE_CUBE_TRUST;
  config->player_inference_cube_trust[1] = CONFIG_DEFAULT_INFERENCE_CUBE_TRUST;
  config->eq_margin_inference = int_to_equity(CONFIG_DEFAULT_INFERENCE_MARGIN);
  config->inference_carry = true;
  // The belief networks infer wherever the tables are auto, in the lexica that
  // have them.
  config->inference_belief = config_args && config_args->auto_tables;
  config->inference_belief_auto = config->inference_belief;
  config->belief_sim = NULL;
  config->belief_sim_key = NULL;
  config->belief_sim_unavailable = NULL;
  config->belief_sim_untold = NULL;
  config->belief_report_on = false;
  config->inference_steer = true;
  config->inference_steer_racks = INFERENCE_STEER_DEFAULT_RACKS;
  config->inference_steer_rollouts = INFERENCE_STEER_DEFAULT_ROLLOUTS;
  config->inference_steer_max_bag = INFERENCE_STEER_DEFAULT_MAX_BAG;
  config_steer_both_players(config);
  config->eq_margin_movegen = int_to_equity(CONFIG_DEFAULT_EQ_MARGIN);
  config->min_play_iterations = CONFIG_DEFAULT_MIN_PLAY_ITERATIONS;
  config->max_iterations = CONFIG_DEFAULT_MAX_ITERATIONS;
  config->movegen_limit = 0;
  config->movegen_budget = 0;
  config->p1_movegen_budget = 0;
  config->p2_movegen_budget = 0;
  config->use_book = false;
  config->p1_use_book = false;
  config->p2_use_book = false;
  config->sim_use_book = true;
  config->stop_cond_pct = CONFIG_DEFAULT_STOP_COND_PCT;
  config->cutoff = convert_user_cutoff_to_cutoff(CONFIG_DEFAULT_USER_CUTOFF);
  config->utility_w_winpct = CONFIG_DEFAULT_UTILITY_W_WINPCT;
  config->utility_w_spread = CONFIG_DEFAULT_UTILITY_W_SPREAD;
  config->utility_spread_scale = CONFIG_DEFAULT_UTILITY_SPREAD_SCALE;
  config->time_limit_seconds = CONFIG_DEFAULT_TIME_LIMIT_SECONDS;
  config->min_play_iterations_set = false;
  config->time_limit_set = false;
  config->p1_min_play_iterations_set = false;
  config->p2_min_play_iterations_set = false;
  config->p1_time_limit_set = false;
  config->p2_time_limit_set = false;
  config->lamc_max_evaluated_set = false;
  config->lamc_max_rounds_set = false;
  config->lamc_num_finalists_set = false;
  config->endgame_time_limit_seconds = 0;
  config->peg_time_limit_seconds = 0;
  config->num_threads = get_num_cores();
  config->print_interval = 0;
  config->seed = ctime_get_current_time();
  config->sampling_rule = BAI_SAMPLING_RULE_TOP_TWO_IDS;
  config->threshold = BAI_THRESHOLD_GK16;
  config->use_game_pairs = false;
  config->use_small_plays = false;
  config->human_readable = true;
  config->peg_json = false;
  config->peg_checkpoint = NULL;
  config->peg_outcomes_board = NULL;
  config->peg_outcomes_ld = NULL;
  config->show_mistakes = false;
  // A complete 3-ply solve at 1 in the bag took a median 16 s on 10 threads
  // in ten positions, though one saved game ran past 15 minutes; at 2 to 4 in
  // the bag even 2 plies ran past 5 minutes in 13 of 30, so analyze solves
  // only 1-in-bag turns with PEG unless told otherwise.
  config->analyze_peg_max_bag = 1;
  config->analyze_rlamc_max_bag = CONFIG_DEFAULT_ANALYZE_RLAMC_MAX_BAG;
  config->sim_with_inference = true;
  config->pat_label_plies = 1;
  config->sim_margin_forecast = false;
  config->sim_bag_cycle = true;
  config->sim_time_limit_includes_inference = false;
  config->p1_sim_plies = 0;
  config->p2_sim_plies = 0;
  config->p1_num_plays = config->num_plays;
  config->p2_num_plays = config->num_plays;
  config->p1_stop_cond_pct = config->stop_cond_pct;
  config->p2_stop_cond_pct = config->stop_cond_pct;
  config->p1_max_iterations = config->max_iterations;
  config->p2_max_iterations = config->max_iterations;
  config->p1_min_play_iterations = config->min_play_iterations;
  config->p2_min_play_iterations = config->min_play_iterations;
  config->p1_sim_with_inference = config->sim_with_inference;
  config->p2_sim_with_inference = config->sim_with_inference;
  config->p1_sim_margin_forecast = config->sim_margin_forecast;
  config->p2_sim_margin_forecast = config->sim_margin_forecast;
  config->p1_sim_bag_cycle = config->sim_bag_cycle;
  config->p2_sim_bag_cycle = config->sim_bag_cycle;
  config_set_lamc_defaults(config);
  config->p1_time_limit_seconds = config->time_limit_seconds;
  config->p2_time_limit_seconds = config->time_limit_seconds;
  config->p1_play_chooser_time_ms = -1.0;
  config->p2_play_chooser_time_ms = -1.0;
  config->play_chooser_settings[0] = (PlayChooserSettings){0};
  config->play_chooser_settings[1] = (PlayChooserSettings){0};
  config->overtime_penalty_points = 10;
  config->overtime_period_ms = 60000.0;
  config->p1_threshold = config->threshold;
  config->p2_threshold = config->threshold;
  config->prune_options = bai_prune_options_default();
  config->player_prune_options[0] = config->prune_options;
  config->player_prune_options[1] = config->prune_options;
  config->p1_sampling_rule = config->sampling_rule;
  config->p2_sampling_rule = config->sampling_rule;
  config->p1_utility_w_winpct = config->utility_w_winpct;
  config->p2_utility_w_winpct = config->utility_w_winpct;
  config->p1_utility_w_spread = config->utility_w_spread;
  config->p2_utility_w_spread = config->utility_w_spread;
  config->p1_utility_spread_scale = config->utility_spread_scale;
  config->p2_utility_spread_scale = config->utility_spread_scale;
  config->p1_eq_margin_inference = config->eq_margin_inference;
  config->p2_eq_margin_inference = config->eq_margin_inference;
  autoplay_solver_settings_set_defaults(&config->solver_settings[0]);
  autoplay_solver_settings_set_defaults(&config->solver_settings[1]);
  config->multi_threading_mode = MULTI_THREADING_MODE_PER_GAME_PARALLELISM;
  config->use_heat_map = false;
  config->print_boards = false;
  config->print_on_finish = false;
  config->show_game_with_moves = true;
  config->show_prompt = true;
  config->save_settings = true;
  config->autosave_gcg = true;
  config->fg_required = true;
  config->game_variant = DEFAULT_GAME_VARIANT;
  config->ld = NULL;
  config->players_data = players_data_create(default_use_wmp);
  // The command line program and the library's magpie_create() use each
  // table when this machine has room for it, and each lexicon's pre-endgame
  // adjustments where the data has them; tests, browser games and
  // contribute's task configurations state what they use.
  const bool auto_tables = config_args && config_args->auto_tables;
  config->auto_tables = auto_tables;
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    config->table_auto[PLAYERS_DATA_TYPE_WMP][player_idx] = auto_tables;
    config->table_auto[PLAYERS_DATA_TYPE_PAT][player_idx] =
        config_lexicon_data_starts_auto(config, PLAYERS_DATA_TYPE_PAT);
    config->table_auto[PLAYERS_DATA_TYPE_PEG_ADJUST][player_idx] =
        config_lexicon_data_starts_auto(config, PLAYERS_DATA_TYPE_PEG_ADJUST);
    config->table_auto[PLAYERS_DATA_TYPE_INFERENCE_TEMPERATURES][player_idx] =
        config_lexicon_data_starts_auto(
            config, PLAYERS_DATA_TYPE_INFERENCE_TEMPERATURES);
    if (auto_tables) {
      players_data_set_use_when_available(
          config->players_data, PLAYERS_DATA_TYPE_WMP, player_idx, true);
    }
  }
  // The census steers sims' rollouts when this machine has the memory for
  // it, wherever the tables are auto.
  config->sim_census_rollout = auto_tables;
  config->sim_census_rollout_auto = auto_tables;
  config->pool_shift_starts_auto = config_args && config_args->auto_pool_shift;
  config->pool_shift_auto[0] = config->pool_shift_starts_auto;
  config->pool_shift_auto[1] = config->pool_shift_starts_auto;
  config->pool_shift_auto_waits = false;
  config->pool_shift_reports[0] = NULL;
  config->pool_shift_reports[1] = NULL;
  config->auto_table_report = NULL;
  memset(config->table_left_out, 0, sizeof(config->table_left_out));
  config->thread_control = thread_control_create();
  config->game = NULL;
  config->game_backup = NULL;
  config->move_list = NULL;
  config->added_moves = NULL;
  config->added_moves_new = NULL;
  config->num_added_moves = 0;
  config->added_moves_capacity = 0;
  config->sim_adjustments = NULL;
  config->num_sim_adjustments = 0;
  config->game_history = game_history_create();
  config->game_history_backup = NULL;
  config->endgame_ctx = NULL;
  config->endgame_tt_bingo_bonus = config->bingo_bonus;
  config->sim_results = sim_results_create(config->cutoff);
  config->inference_results = inference_results_create(NULL);
  config->inference_carry_tables = inference_carry_create();
  config->endgame_results = endgame_results_create();
  config->autoplay_results = autoplay_results_create();
  config->conversion_results = conversion_results_create();
  config->tt_fraction_of_mem = DEFAULT_TT_FRACTION;
  config->game_string_options = game_string_options_create_pretty();
  game_string_options_fit_output(config->game_string_options);
  config->gcg_result = (GetGCGResult){0};

  autoplay_results_set_players_data(config->autoplay_results,
                                    config->players_data);
  return config;
}

void config_destroy(Config *config) {
  if (!config) {
    return;
  }
  for (int i = 0; i < NUMBER_OF_ARG_TOKENS; i++) {
    parsed_arg_destroy(config->pargs[i]);
  }
  win_pct_destroy(config->win_pcts);
  free(config->win_pct_explicit_name);
  opening_book_destroy(config->opening_book);
  board_layout_destroy(config->board_layout);
  ld_destroy(config->ld);
  config_destroy_exact_leave_values(config);
  players_data_destroy(config->players_data);
  thread_control_destroy(config->thread_control);
  game_destroy(config->game);
  game_destroy(config->game_backup);
  game_history_destroy(config->game_history);
  game_history_destroy(config->game_history_backup);
  endgame_ctx_destroy(config->endgame_ctx);
  move_list_destroy(config->move_list);
  free(config->added_moves);
  free(config->added_moves_new);
  free(config->sim_adjustments);
  sim_results_destroy(config->sim_results);
  inference_results_destroy(config->inference_results);
  inference_carry_destroy(config->inference_carry_tables);
  belief_sim_destroy(config->belief_sim);
  free(config->belief_sim_key);
  free(config->belief_sim_unavailable);
  free(config->belief_sim_untold);
  endgame_results_destroy(config->endgame_results);
  peg_checkpoint_destroy(config->peg_checkpoint);
  board_destroy(config->peg_outcomes_board);
  ld_destroy(config->peg_outcomes_ld);
  peg_result_destroy(&config->peg_result);
  peg_poll_destroy(config->peg_poll);
  free(config->peg_last_set_str);
  free(config->auto_table_report);
  free(config->pool_shift_reports[0]);
  free(config->pool_shift_reports[1]);
  for (int type = 0; type < NUMBER_OF_DATA; type++) {
    for (int player_idx = 0; player_idx < 2; player_idx++) {
      free(config->table_left_out[type][player_idx]);
    }
  }
  free(config->peg_last_moves_str);
  for (int type = 0; type < NUMBER_OF_DATA; type++) {
    for (int player_index = 0; player_index < 2; player_index++) {
      free(config->contribute_loaded_identities[type][player_index]);
    }
  }
  free(config->contribute_ld_identity);
  free(config->contribute_layout_identity);
  autoplay_results_destroy(config->autoplay_results);
  conversion_results_destroy(config->conversion_results);
  game_string_options_destroy(config->game_string_options);
  free(config->gcg_result.gcg_string);
  free(config->gcg_result.basename_or_filepath);
  free(config->settings_filename);
  free(config->data_paths);
  free(config);
}

void config_add_string_setting_to_string_builder(const Config *config,
                                                 StringBuilder *sb,
                                                 arg_token_t arg_token,
                                                 const char *value) {
  if (value) {
    string_builder_add_formatted_string(sb, " -%s %s",
                                        config->pargs[arg_token]->name, value);
  }
}

static void config_add_cube_style_setting(const Config *config,
                                          StringBuilder *sb,
                                          const arg_token_t arg_token,
                                          const CubeStyle *style) {
  StringBuilder *style_sb = string_builder_create();
  string_builder_add_cube_style(style_sb, style);
  config_add_string_setting_to_string_builder(config, sb, arg_token,
                                              string_builder_peek(style_sb));
  string_builder_destroy(style_sb);
}

void config_add_int_setting_to_string_builder(const Config *config,
                                              StringBuilder *sb,
                                              arg_token_t arg_token,
                                              int value) {
  string_builder_add_formatted_string(sb, " -%s %d",
                                      config->pargs[arg_token]->name, value);
}

void config_add_uint64_setting_to_string_builder(const Config *config,
                                                 StringBuilder *sb,
                                                 arg_token_t arg_token,
                                                 uint64_t value) {
  string_builder_add_formatted_string(sb, " -%s %" PRIu64,
                                      config->pargs[arg_token]->name, value);
}

void config_add_double_setting_to_string_builder(const Config *config,
                                                 StringBuilder *sb,
                                                 arg_token_t arg_token,
                                                 double value) {
  string_builder_add_formatted_string(sb, " -%s %.15f",
                                      config->pargs[arg_token]->name, value);
}

// A player's pool shift as set: auto, exact or a weight, never what auto came
// to. A settings file leaves out what the player started on. The full settings
// leave out only a weight of 0 that it started on, since what an unset option
// means depends on who reads it: auto for the command line program, and 0
// elsewhere.
static void config_add_pool_shift_setting_to_string_builder(
    const Config *config, StringBuilder *sb, arg_token_t arg_token,
    int player_index, bool saved_only) {
  const int weight_milli = config->pool_shift_weights[player_index];
  if (config->pool_shift_auto[player_index]) {
    if (!saved_only || !config->pool_shift_starts_auto) {
      string_builder_add_formatted_string(sb, " -%s auto",
                                          config->pargs[arg_token]->name);
    }
  } else if (weight_milli == POOL_SHIFT_EXACT_WEIGHT_MILLI) {
    string_builder_add_formatted_string(sb, " -%s exact",
                                        config->pargs[arg_token]->name);
  } else if (weight_milli != 0 || config->pool_shift_starts_auto) {
    string_builder_add_formatted_string(
        sb, " -%s %d.%03d", config->pargs[arg_token]->name, weight_milli / 1000,
        weight_milli % 1000);
  }
}

void config_add_bool_setting_to_string_builder(const Config *config,
                                               StringBuilder *sb,
                                               arg_token_t arg_token,
                                               bool value) {
  string_builder_add_formatted_string(
      sb, " -%s %s", config->pargs[arg_token]->name, value ? "true" : "false");
}

static void config_add_int_list_setting_to_string_builder(const Config *config,
                                                          StringBuilder *sb,
                                                          arg_token_t arg_token,
                                                          const int *values,
                                                          int count) {
  string_builder_add_formatted_string(sb, " -%s ",
                                      config->pargs[arg_token]->name);
  for (int i = 0; i < count; i++) {
    string_builder_add_formatted_string(sb, i > 0 ? ",%d" : "%d", values[i]);
  }
}

// A table option as set: auto, or true or false -- never what the last load
// used, which on another machine, or with more memory, could differ.
static void config_add_table_setting_to_string_builder(const Config *config,
                                                       StringBuilder *sb,
                                                       arg_token_t arg_token,
                                                       players_data_t type,
                                                       int player_index) {
  if (config->table_auto[type][player_index]) {
    string_builder_add_formatted_string(sb, " -%s auto",
                                        config->pargs[arg_token]->name);
    return;
  }
  config_add_bool_setting_to_string_builder(
      config, sb, arg_token,
      players_data_get_use_when_available(config->players_data, type,
                                          player_index));
}

// A player's PAT weights or pre-endgame adjustments as set: auto, a name, or
// none. The full settings always say which, since what an unset option
// means depends on who reads it: the adjustments are auto for the command
// line program and the library, and none elsewhere. A settings file keeps a
// choice only, which is a name or whatever else an unset option would not
// give, so that a player left on auto goes on following its lexicon.
static void config_add_lexicon_data_setting_to_string_builder(
    const Config *config, StringBuilder *sb, arg_token_t arg_token,
    players_data_t type, int player_index, bool saved_only) {
  const bool is_auto = config->table_auto[type][player_index];
  const char *value = NULL;
  if (!is_auto) {
    value =
        players_data_get_data_name(config->players_data, type, player_index);
  }
  if (saved_only && !value &&
      is_auto == config_lexicon_data_starts_auto(config, type)) {
    return;
  }
  if (!value) {
    value = is_auto ? "auto" : "none";
  }
  config_add_string_setting_to_string_builder(config, sb, arg_token, value);
}

// The settings a settings file keeps: those that hold for a whole game or
// session -- the rules, the lexica and the data that goes with them (leaves,
// PAT weights, pre-endgame adjustments), and how things are displayed.
// Settings a command or an analysis tunes (plies, endgame plies, iterations,
// threads, seeds, the wordmap and the info tables, ...) start from their
// defaults on every run.
static const arg_token_t config_saved_settings[] = {
    ARG_TOKEN_BINGO_BONUS,
    ARG_TOKEN_CHALLENGE_BONUS,
    ARG_TOKEN_CUBE,
    ARG_TOKEN_BOARD_LAYOUT,
    ARG_TOKEN_GAME_VARIANT,
    ARG_TOKEN_LETTER_DISTRIBUTION,
    ARG_TOKEN_LEXICON,
    ARG_TOKEN_P1_LEXICON,
    ARG_TOKEN_P2_LEXICON,
    ARG_TOKEN_LEAVES,
    ARG_TOKEN_P1_LEAVES,
    ARG_TOKEN_P2_LEAVES,
    ARG_TOKEN_PAT,
    ARG_TOKEN_P1_PAT,
    ARG_TOKEN_P2_PAT,
    ARG_TOKEN_PEG_ADJUST,
    ARG_TOKEN_P1_PEG_ADJUST,
    ARG_TOKEN_P2_PEG_ADJUST,
    ARG_TOKEN_INFERENCE_TEMPERATURES,
    ARG_TOKEN_P1_INFERENCE_TEMPERATURES,
    ARG_TOKEN_P2_INFERENCE_TEMPERATURES,
    ARG_TOKEN_P1_POOL_SHIFT,
    ARG_TOKEN_P2_POOL_SHIFT,
#define PLAY_CHOOSER_SETTING_SAVED(token, name, kind, least, most)             \
  ARG_TOKEN_P1_##token, ARG_TOKEN_P2_##token,
    PLAY_CHOOSER_SETTINGS(PLAY_CHOOSER_SETTING_SAVED)
#undef PLAY_CHOOSER_SETTING_SAVED
        ARG_TOKEN_WIN_PCT,
    ARG_TOKEN_SHPLIES,
    ARG_TOKEN_SHOW_BU,
    ARG_TOKEN_PEG_OUT_WIDTH,
    ARG_TOKEN_PEG_OUT_LINES,
    ARG_TOKEN_MAX_NUMBER_OF_DISPLAY_PLAYS,
    ARG_TOKEN_HUMAN_READABLE,
    ARG_TOKEN_PRINT_BOARDS,
    ARG_TOKEN_BOARD_COLOR,
    ARG_TOKEN_BOARD_TILE_GLYPHS,
    ARG_TOKEN_BOARD_BORDER,
    ARG_TOKEN_BOARD_COLUMN_LABEL,
    ARG_TOKEN_ON_TURN_MARKER,
    ARG_TOKEN_ON_TURN_COLOR,
    ARG_TOKEN_ON_TURN_SCORE_STYLE,
    ARG_TOKEN_PRETTY,
    ARG_TOKEN_PRINT_ON_FINISH,
    ARG_TOKEN_SHOW_GAME_WITH_MOVES,
    ARG_TOKEN_SHOW_PROMPT,
    ARG_TOKEN_AUTOSAVE_GCG,
    ARG_TOKEN_FG_REQUIRED,
    ARG_TOKEN_SETTINGS_VERSION,
};

// Adds one player's value of a PlayChooser setting. The option for both players
// is left out: the two players' own say all it does.
static void config_add_play_chooser_setting_to_string_builder(
    const Config *config, StringBuilder *sb, arg_token_t arg_token) {
  const int offset = (int)arg_token - ARG_TOKEN_PC_RLAMC;
  const int player_index = offset % PLAY_CHOOSER_FORMS_PER_SETTING - 1;
  if (player_index < 0) {
    return;
  }
  const play_chooser_setting_t setting =
      (play_chooser_setting_t)(offset / PLAY_CHOOSER_FORMS_PER_SETTING);
  const PlayChooserSettings *settings =
      &config->play_chooser_settings[player_index];
  if (play_chooser_settings_is_auto(settings, setting)) {
    string_builder_add_formatted_string(sb, " -%s auto",
                                        config->pargs[arg_token]->name);
    return;
  }
  switch (play_chooser_setting_infos[setting].kind) {
  case PLAY_CHOOSER_SETTING_KIND_SWITCH:
    config_add_bool_setting_to_string_builder(
        config, sb, arg_token,
        play_chooser_settings_get_switch(settings, setting, false));
    break;
  case PLAY_CHOOSER_SETTING_KIND_INT:
    config_add_int_setting_to_string_builder(
        config, sb, arg_token,
        play_chooser_settings_get_int(settings, setting));
    break;
  case PLAY_CHOOSER_SETTING_KIND_DOUBLE:
    config_add_double_setting_to_string_builder(config, sb, arg_token,
                                                settings->values[setting]);
    break;
  }
}

static bool config_setting_is_saved(arg_token_t arg_token) {
  const int num_saved =
      (int)(sizeof(config_saved_settings) / sizeof(config_saved_settings[0]));
  for (int saved_idx = 0; saved_idx < num_saved; saved_idx++) {
    if (config_saved_settings[saved_idx] == arg_token) {
      return true;
    }
  }
  return false;
}

static void config_add_settings_to_string_builder_internal(const Config *config,
                                                           StringBuilder *sb,
                                                           bool saved_only) {
  string_builder_add_string(sb, config->pargs[ARG_TOKEN_SET]->name);
  for (arg_token_t arg_token = 0; arg_token < NUMBER_OF_ARG_TOKENS;
       arg_token++) {
    if (saved_only && !config_setting_is_saved(arg_token)) {
      continue;
    }
    switch (arg_token) {
    // LAMC is experimental: its settings are not saved.
    case ARG_TOKEN_LAMC:
    case ARG_TOKEN_LAMC_POOL:
    case ARG_TOKEN_LAMC_KEEP:
    case ARG_TOKEN_LAMC_SEED_PLAYS:
    case ARG_TOKEN_LAMC_SHALLOW:
    case ARG_TOKEN_LAMC_ROUNDS:
    case ARG_TOKEN_LAMC_STABLE:
    case ARG_TOKEN_LAMC_EXPLORE:
    case ARG_TOKEN_LAMC_UNIVERSE:
    case ARG_TOKEN_LAMC_EVALUATED:
    case ARG_TOKEN_LAMC_FINALISTS:
    case ARG_TOKEN_LAMC_FEATURES:
    case ARG_TOKEN_LAMC_LENGTH:
    case ARG_TOKEN_LAMC_BETA:
    case ARG_TOKEN_LAMC_MAX_BAG:
    case ARG_TOKEN_LAMC_STATIC_FINALISTS:
    case ARG_TOKEN_LAMC_REFINE:
    case ARG_TOKEN_LAMC_TWINS:
    case ARG_TOKEN_P1_LAMC:
    case ARG_TOKEN_P2_LAMC:
    case ARG_TOKEN_RLAMC:
    case ARG_TOKEN_P1_RLAMC:
    case ARG_TOKEN_P2_RLAMC:
    case ARG_TOKEN_RLAMC_DEPTH:
    case ARG_TOKEN_RLAMC_PLIES:
    case ARG_TOKEN_RLAMC_PEG:
    case ARG_TOKEN_RLAMC_CACHE:
    case ARG_TOKEN_RLAMC_SAMPLES:
    case ARG_TOKEN_RLAMC_HORIZON:
    case ARG_TOKEN_RLAMC_FINISH:
    case ARG_TOKEN_RLAMC_POOL:
    case ARG_TOKEN_RLAMC_ROUNDS:
    case ARG_TOKEN_RLAMC_BINGO:
    case ARG_TOKEN_RLAMC_BINGO_BAG:
    case ARG_TOKEN_RLAMC_SPLITS:
    case ARG_TOKEN_RLAMC_SEARCH:
    case ARG_TOKEN_RLAMC_K:
    case ARG_TOKEN_RLAMC_MARGIN:
    case ARG_TOKEN_AUTOPLAY_STATIC_BAG:
    case ARG_TOKEN_SIM_FINISH:
    case ARG_TOKEN_P1_SIM_FINISH:
    case ARG_TOKEN_P2_SIM_FINISH:
    case ARG_TOKEN_HELP:
    case ARG_TOKEN_VERSION:
    case ARG_TOKEN_BUILDERS:
    case ARG_TOKEN_DATA:
    case ARG_TOKEN_DATA_RELEASE:
    case ARG_TOKEN_SET:
    case ARG_TOKEN_CGP:
    case ARG_TOKEN_MOVES:
    case ARG_TOKEN_RACK:
    case ARG_TOKEN_RANDOM_RACK:
    case ARG_TOKEN_GEN:
    case ARG_TOKEN_SIM:
    case ARG_TOKEN_RLAMC_SIM:
    case ARG_TOKEN_SNOPRUNE:
    case ARG_TOKEN_GEN_AND_SIM:
    case ARG_TOKEN_RACK_AND_GEN:
    case ARG_TOKEN_RACK_AND_GEN_AND_SIM:
    case ARG_TOKEN_INFER:
    case ARG_TOKEN_ENDGAME:
    case ARG_TOKEN_PEG:
    case ARG_TOKEN_PEG_NOPRUNE:
    case ARG_TOKEN_PEG_JSON:
    case ARG_TOKEN_PEG_OUTCOMES:
    case ARG_TOKEN_CHOOSE:
    case ARG_TOKEN_CHALLENGE_DECIDE:
    case ARG_TOKEN_CHOOSE_CUBE:
    case ARG_TOKEN_AUTOPLAY:
    case ARG_TOKEN_CONTRIBUTE:
    case ARG_TOKEN_CONVERT:
    case ARG_TOKEN_LEAVE_GEN:
    case ARG_TOKEN_CENSUS:
    case ARG_TOKEN_LEAVE_BLEND:
    case ARG_TOKEN_PAT_GEN:
    case ARG_TOKEN_PEG_FIT:
    case ARG_TOKEN_INFERENCE_TEMPERATURE_FIT:
    case ARG_TOKEN_CREATE_DATA:
    case ARG_TOKEN_ANALYZE:
    case ARG_TOKEN_LOAD:
    case ARG_TOKEN_NEW_GAME:
    case ARG_TOKEN_EXPORT:
    case ARG_TOKEN_CNOTE:
    case ARG_TOKEN_COMMIT:
    case ARG_TOKEN_TOP_COMMIT:
    case ARG_TOKEN_CHALLENGE:
    case ARG_TOKEN_UNCHALLENGE:
    case ARG_TOKEN_OVERTIME:
    case ARG_TOKEN_DOUBLE:
    case ARG_TOKEN_ACCEPT:
    case ARG_TOKEN_DECLINE:
    case ARG_TOKEN_SWITCH_NAMES:
    case ARG_TOKEN_SHOW_GAME:
    case ARG_TOKEN_SHOW_MOVES:
    case ARG_TOKEN_SHOW_INFERENCE:
    case ARG_TOKEN_SHOW_ENDGAME:
    case ARG_TOKEN_SHOW_PEG:
    case ARG_TOKEN_SHOW_HEAT_MAP:
    case ARG_TOKEN_THREATS:
    case ARG_TOKEN_NEXT:
    case ARG_TOKEN_PREVIOUS:
    case ARG_TOKEN_GOTO:
    case ARG_TOKEN_NOTE:
    case ARG_TOKEN_P1_NAME:
    case ARG_TOKEN_P2_NAME:
      break;
    case ARG_TOKEN_MULTI_THREADING_MODE:
      string_builder_add_formatted_string(sb, " -%s ",
                                          config->pargs[arg_token]->name);
      if (config->multi_threading_mode ==
          MULTI_THREADING_MODE_INTRA_GAME_PARALLELISM) {
        string_builder_add_string(
            sb, MULTI_THREADING_MODE_INTRA_GAME_PARALLELISM_STRING);
      } else {
        string_builder_add_string(
            sb, MULTI_THREADING_MODE_PER_GAME_PARALLELISM_STRING);
      }
      break;
    case ARG_TOKEN_DATA_PATH:
      config_add_string_setting_to_string_builder(config, sb, arg_token,
                                                  config->data_paths);
      break;
    case ARG_TOKEN_BINGO_BONUS:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->bingo_bonus);
      break;
    case ARG_TOKEN_CHALLENGE_BONUS:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->challenge_bonus);
      break;
    case ARG_TOKEN_CUBE:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->cube_limit);
      break;
    case ARG_TOKEN_CUBE_PLAYER:
      // One word for both, or none where they differ.
      if (cube_styles_are_equal(&config->cube_styles[0],
                                &config->cube_styles[1])) {
        config_add_cube_style_setting(config, sb, arg_token,
                                      &config->cube_styles[0]);
      }
      break;
    case ARG_TOKEN_P1_CUBE_PLAYER:
      config_add_cube_style_setting(config, sb, arg_token,
                                    &config->cube_styles[0]);
      break;
    case ARG_TOKEN_P2_CUBE_PLAYER:
      config_add_cube_style_setting(config, sb, arg_token,
                                    &config->cube_styles[1]);
      break;
    case ARG_TOKEN_CUBE_STYLES: {
      StringBuilder *styles_sb = string_builder_create();
      string_builder_add_cube_style_list(styles_sb,
                                         &config->compared_cube_styles);
      config_add_string_setting_to_string_builder(
          config, sb, arg_token, string_builder_peek(styles_sb));
      string_builder_destroy(styles_sb);
      break;
    }
    case ARG_TOKEN_GCG_SCORES:
      config_add_string_setting_to_string_builder(
          config, sb, arg_token,
          config->gcg_scores == GCG_SCORES_STRICT ? GCG_SCORES_STRICT_STRING
                                                  : GCG_SCORES_RECORDED_STRING);
      break;
    case ARG_TOKEN_BOARD_LAYOUT:
      config_add_string_setting_to_string_builder(
          config, sb, arg_token, board_layout_get_name(config->board_layout));
      break;
    case ARG_TOKEN_GAME_VARIANT:
      string_builder_add_formatted_string(sb, " -%s ",
                                          config->pargs[arg_token]->name);
      string_builder_add_game_variant(sb, config->game_variant);

      break;
    case ARG_TOKEN_LETTER_DISTRIBUTION:
      if (config->ld) {
        config_add_string_setting_to_string_builder(config, sb, arg_token,
                                                    ld_get_name(config->ld));
      }
      break;
    case ARG_TOKEN_LEXICON:
    case ARG_TOKEN_USE_WMP:
    case ARG_TOKEN_LEAVES:
    case ARG_TOKEN_PAT:
    case ARG_TOKEN_PAT_CLASSES:
    case ARG_TOKEN_PAT_CANDIDATES:
    case ARG_TOKEN_PAT_ROLLOUT:
    case ARG_TOKEN_PAT_ROLLOUT_CLASSES:
    case ARG_TOKEN_PAT_ROLLOUT_FAST:
    case ARG_TOKEN_PEG_ADJUST:
    case ARG_TOKEN_INFERENCE_TEMPERATURES:
    case ARG_TOKEN_POOL_SHIFT:
      // Set these values on a per-player basis
      break;
    case ARG_TOKEN_P1_LEXICON:
      config_add_string_setting_to_string_builder(
          config, sb, arg_token,
          players_data_get_data_name(config->players_data,
                                     PLAYERS_DATA_TYPE_KWG, 0));
      break;
    case ARG_TOKEN_P1_USE_WMP:
      config_add_table_setting_to_string_builder(config, sb, arg_token,
                                                 PLAYERS_DATA_TYPE_WMP, 0);
      break;
    case ARG_TOKEN_P1_LEAVES:
      config_add_string_setting_to_string_builder(
          config, sb, arg_token,
          players_data_get_data_name(config->players_data,
                                     PLAYERS_DATA_TYPE_KLV, 0));
      break;
    case ARG_TOKEN_P1_PAT:
      config_add_lexicon_data_setting_to_string_builder(
          config, sb, arg_token, PLAYERS_DATA_TYPE_PAT, 0, saved_only);
      break;
    case ARG_TOKEN_P1_PEG_ADJUST:
      config_add_lexicon_data_setting_to_string_builder(
          config, sb, arg_token, PLAYERS_DATA_TYPE_PEG_ADJUST, 0, saved_only);
      break;
    case ARG_TOKEN_P1_INFERENCE_TEMPERATURES:
      config_add_lexicon_data_setting_to_string_builder(
          config, sb, arg_token, PLAYERS_DATA_TYPE_INFERENCE_TEMPERATURES, 0,
          saved_only);
      break;
    case ARG_TOKEN_P1_POOL_SHIFT:
      config_add_pool_shift_setting_to_string_builder(config, sb, arg_token, 0,
                                                      saved_only);
      break;
    case ARG_TOKEN_P1_PAT_CLASSES: {
      // Omitted when every class applies; that is the default.
      const uint32_t mask =
          players_data_get_pat_disabled_classes_mask(config->players_data, 0);
      if (mask != 0) {
        char *classes_str =
            pat_classes_mask_to_string(PAT_CLASS_MASK_ALL & ~mask);
        config_add_string_setting_to_string_builder(config, sb, arg_token,
                                                    classes_str);
        free(classes_str);
      }
      break;
    }
    case ARG_TOKEN_P1_PAT_CANDIDATES:
      config_add_bool_setting_to_string_builder(
          config, sb, arg_token,
          !players_data_get_pat_candidates_disabled(config->players_data, 0));
      break;
    case ARG_TOKEN_P1_PAT_ROLLOUT:
      config_add_bool_setting_to_string_builder(
          config, sb, arg_token,
          !players_data_get_pat_rollout_disabled(config->players_data, 0));
      break;
    case ARG_TOKEN_P1_PAT_ROLLOUT_FAST:
      config_add_bool_setting_to_string_builder(
          config, sb, arg_token,
          !players_data_get_pat_rollout_exact(config->players_data, 0));
      break;
    case ARG_TOKEN_P1_PAT_ROLLOUT_CLASSES: {
      char *classes_str = pat_classes_mask_to_string(
          PAT_CLASS_MASK_ALL &
          ~players_data_get_pat_rollout_disabled_classes_mask(
              config->players_data, 0));
      config_add_string_setting_to_string_builder(config, sb, arg_token,
                                                  classes_str);
      free(classes_str);
      break;
    }
    case ARG_TOKEN_P1_MOVE_SORT_TYPE:
      string_builder_add_formatted_string(sb, " -%s ",
                                          config->pargs[arg_token]->name);
      string_builder_add_move_sort_type(
          sb, players_data_get_move_sort_type(config->players_data, 0));
      break;
    case ARG_TOKEN_P1_MOVE_RECORD_TYPE:
      string_builder_add_formatted_string(sb, " -%s ",
                                          config->pargs[arg_token]->name);
      string_builder_add_move_record_type(
          sb, players_data_get_move_record_type(config->players_data, 0));
      break;
    case ARG_TOKEN_P2_LEXICON:
      config_add_string_setting_to_string_builder(
          config, sb, arg_token,
          players_data_get_data_name(config->players_data,
                                     PLAYERS_DATA_TYPE_KWG, 1));
      break;
    case ARG_TOKEN_P2_USE_WMP:
      config_add_table_setting_to_string_builder(config, sb, arg_token,
                                                 PLAYERS_DATA_TYPE_WMP, 1);
      break;
    case ARG_TOKEN_P2_LEAVES:
      config_add_string_setting_to_string_builder(
          config, sb, arg_token,
          players_data_get_data_name(config->players_data,
                                     PLAYERS_DATA_TYPE_KLV, 1));
      break;
    case ARG_TOKEN_P2_PAT:
      config_add_lexicon_data_setting_to_string_builder(
          config, sb, arg_token, PLAYERS_DATA_TYPE_PAT, 1, saved_only);
      break;
    case ARG_TOKEN_P2_PEG_ADJUST:
      config_add_lexicon_data_setting_to_string_builder(
          config, sb, arg_token, PLAYERS_DATA_TYPE_PEG_ADJUST, 1, saved_only);
      break;
    case ARG_TOKEN_P2_INFERENCE_TEMPERATURES:
      config_add_lexicon_data_setting_to_string_builder(
          config, sb, arg_token, PLAYERS_DATA_TYPE_INFERENCE_TEMPERATURES, 1,
          saved_only);
      break;
    case ARG_TOKEN_P2_POOL_SHIFT:
      config_add_pool_shift_setting_to_string_builder(config, sb, arg_token, 1,
                                                      saved_only);
      break;
    case ARG_TOKEN_P2_PAT_CLASSES: {
      // Omitted when every class applies; that is the default.
      const uint32_t mask =
          players_data_get_pat_disabled_classes_mask(config->players_data, 1);
      if (mask != 0) {
        char *classes_str =
            pat_classes_mask_to_string(PAT_CLASS_MASK_ALL & ~mask);
        config_add_string_setting_to_string_builder(config, sb, arg_token,
                                                    classes_str);
        free(classes_str);
      }
      break;
    }
    case ARG_TOKEN_P2_PAT_CANDIDATES:
      config_add_bool_setting_to_string_builder(
          config, sb, arg_token,
          !players_data_get_pat_candidates_disabled(config->players_data, 1));
      break;
    case ARG_TOKEN_P2_PAT_ROLLOUT:
      config_add_bool_setting_to_string_builder(
          config, sb, arg_token,
          !players_data_get_pat_rollout_disabled(config->players_data, 1));
      break;
    case ARG_TOKEN_P2_PAT_ROLLOUT_FAST:
      config_add_bool_setting_to_string_builder(
          config, sb, arg_token,
          !players_data_get_pat_rollout_exact(config->players_data, 1));
      break;
    case ARG_TOKEN_P2_PAT_ROLLOUT_CLASSES: {
      char *classes_str = pat_classes_mask_to_string(
          PAT_CLASS_MASK_ALL &
          ~players_data_get_pat_rollout_disabled_classes_mask(
              config->players_data, 1));
      config_add_string_setting_to_string_builder(config, sb, arg_token,
                                                  classes_str);
      free(classes_str);
      break;
    }
    case ARG_TOKEN_P2_MOVE_SORT_TYPE:
      string_builder_add_formatted_string(sb, " -%s ",
                                          config->pargs[arg_token]->name);
      string_builder_add_move_sort_type(
          sb, players_data_get_move_sort_type(config->players_data, 1));
      break;
    case ARG_TOKEN_P2_MOVE_RECORD_TYPE:
      string_builder_add_formatted_string(sb, " -%s ",
                                          config->pargs[arg_token]->name);
      string_builder_add_move_record_type(
          sb, players_data_get_move_record_type(config->players_data, 1));
      break;
    case ARG_TOKEN_WIN_PCT:
      // Only a table named with -winpct is saved; the per-distribution
      // default follows the lexicon.
      if (config->win_pct_explicit_name) {
        config_add_string_setting_to_string_builder(
            config, sb, arg_token, config->win_pct_explicit_name);
      }
      break;
    case ARG_TOKEN_PLIES:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->plies);
      break;
    case ARG_TOKEN_P1_SIM_PLIES:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->p1_sim_plies);
      break;
    case ARG_TOKEN_P2_SIM_PLIES:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->p2_sim_plies);
      break;
    case ARG_TOKEN_SHPLIES:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->shplies);
      break;
    case ARG_TOKEN_SHOW_BU:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->show_bu);
      break;
    case ARG_TOKEN_ENDGAME_PLIES:
      // Written only once given, so analyze keeps its own depth until then.
      if (config->endgame_plies_set) {
        config_add_int_setting_to_string_builder(config, sb, arg_token,
                                                 config->endgame_plies);
      }
      break;
    case ARG_TOKEN_PEG_TOP_K:
      // Serialize the raw -pegtopk value (e.g. "32,16,8,4,2") if set, so the
      // halving schedule round-trips like -pegstride / -pegpess. -pnoprune
      // stays unserialized: it is a transient per-run move list, like the
      // simmer's -snoprune. The peg command's own move-list positional
      // argument is per-invocation and never persisted at all.
      config_add_string_setting_to_string_builder(
          config, sb, arg_token,
          config_get_parg_value(config, ARG_TOKEN_PEG_TOP_K, 0));
      break;
    case ARG_TOKEN_PEG_STRIDE:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->peg_scenario_stride);
      break;
    case ARG_TOKEN_PEG_OUT_WIDTH:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->peg_out_width);
      break;
    case ARG_TOKEN_PEG_OUT_LINES:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->peg_out_lines);
      break;
    case ARG_TOKEN_PEG_PESSIMISTIC:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->peg_pessimistic);
      break;
    case ARG_TOKEN_PEG_SPREAD:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->peg_rank_spread);
      break;
    case ARG_TOKEN_PEG_NESTED:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->peg_nested);
      break;
    case ARG_TOKEN_ENDGAME_TOP_K:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->endgame_top_k);
      break;
    case ARG_TOKEN_ENDGAME_BEST_REPLY:
      config_add_bool_setting_to_string_builder(
          config, sb, arg_token, config->endgame_best_reply_shortcuts);
      break;
    case ARG_TOKEN_ENDGAME_TIME_LIMIT:
      config_add_double_setting_to_string_builder(
          config, sb, arg_token, config->endgame_time_limit_seconds);
      break;
    case ARG_TOKEN_PEG_TIME_LIMIT:
      config_add_double_setting_to_string_builder(
          config, sb, arg_token, config->peg_time_limit_seconds);
      break;
    case ARG_TOKEN_PEG_PLIES:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->peg_plies);
      break;
    case ARG_TOKEN_NUMBER_OF_PLAYS:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->num_plays);
      break;
    case ARG_TOKEN_P1_NUM_PLAYS:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->p1_num_plays);
      break;
    case ARG_TOKEN_P2_NUM_PLAYS:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->p2_num_plays);
      break;
    case ARG_TOKEN_MAX_NUMBER_OF_DISPLAY_PLAYS:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->max_num_display_plays);
      break;
    case ARG_TOKEN_NUMBER_OF_SMALL_PLAYS:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->num_small_plays);
      break;
    case ARG_TOKEN_MAX_ITERATIONS:
      config_add_uint64_setting_to_string_builder(config, sb, arg_token,
                                                  config->max_iterations);
      break;
    case ARG_TOKEN_MOVEGEN_LIMIT:
      config_add_uint64_setting_to_string_builder(config, sb, arg_token,
                                                  config->movegen_limit);
      break;
    case ARG_TOKEN_P1_MAX_ITERATIONS:
      config_add_uint64_setting_to_string_builder(config, sb, arg_token,
                                                  config->p1_max_iterations);
      break;
    case ARG_TOKEN_P2_MAX_ITERATIONS:
      config_add_uint64_setting_to_string_builder(config, sb, arg_token,
                                                  config->p2_max_iterations);
      break;
    case ARG_TOKEN_STOP_COND_PCT:
      config_add_double_setting_to_string_builder(config, sb, arg_token,
                                                  config->stop_cond_pct);
      break;
    case ARG_TOKEN_P1_STOP_COND_PCT:
      if (config->p1_stop_cond_pct >= 100.0) {
        config_add_string_setting_to_string_builder(config, sb, arg_token,
                                                    "none");
      } else {
        config_add_double_setting_to_string_builder(config, sb, arg_token,
                                                    config->p1_stop_cond_pct);
      }
      break;
    case ARG_TOKEN_P2_STOP_COND_PCT:
      if (config->p2_stop_cond_pct >= 100.0) {
        config_add_string_setting_to_string_builder(config, sb, arg_token,
                                                    "none");
      } else {
        config_add_double_setting_to_string_builder(config, sb, arg_token,
                                                    config->p2_stop_cond_pct);
      }
      break;
    case ARG_TOKEN_INFERENCE_TEMP:
      if (config->inference_temperature !=
          int_to_equity(CONFIG_DEFAULT_INFERENCE_TEMPERATURE)) {
        config_add_double_setting_to_string_builder(
            config, sb, arg_token,
            equity_to_double(config->inference_temperature));
      }
      break;
    case ARG_TOKEN_P1_INFERENCE_TEMP:
      if (config->p1_inference_temperature != config->inference_temperature) {
        config_add_double_setting_to_string_builder(
            config, sb, arg_token,
            equity_to_double(config->p1_inference_temperature));
      }
      break;
    case ARG_TOKEN_P2_INFERENCE_TEMP:
      if (config->p2_inference_temperature != config->inference_temperature) {
        config_add_double_setting_to_string_builder(
            config, sb, arg_token,
            equity_to_double(config->p2_inference_temperature));
      }
      break;
    case ARG_TOKEN_INFERENCE_CUBE:
      if (config->inference_cube_trust != CONFIG_DEFAULT_INFERENCE_CUBE_TRUST) {
        config_add_double_setting_to_string_builder(
            config, sb, arg_token, config->inference_cube_trust);
      }
      break;
    case ARG_TOKEN_P1_INFERENCE_CUBE:
    case ARG_TOKEN_P2_INFERENCE_CUBE: {
      const double player_trust =
          config->player_inference_cube_trust
              [arg_token == ARG_TOKEN_P1_INFERENCE_CUBE ? 0 : 1];
      if (player_trust != config->inference_cube_trust) {
        config_add_double_setting_to_string_builder(config, sb, arg_token,
                                                    player_trust);
      }
      break;
    }
    case ARG_TOKEN_INFERENCE_CARRY:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->inference_carry);
      break;
    case ARG_TOKEN_INFERENCE_BELIEF:
      if (config->inference_belief_auto) {
        string_builder_add_formatted_string(sb, " -%s auto",
                                            config->pargs[arg_token]->name);
      } else {
        config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                  config->inference_belief);
      }
      break;
    case ARG_TOKEN_INFERENCE_STEER:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->inference_steer);
      break;
    case ARG_TOKEN_INFERENCE_STEER_RACKS:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->inference_steer_racks);
      break;
    case ARG_TOKEN_INFERENCE_STEER_ROLLOUTS:
      config_add_int_setting_to_string_builder(
          config, sb, arg_token, config->inference_steer_rollouts);
      break;
    case ARG_TOKEN_INFERENCE_STEER_BAG:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->inference_steer_max_bag);
      break;
    case ARG_TOKEN_INFERENCE_MARGIN:
      if (config->eq_margin_inference !=
          int_to_equity(CONFIG_DEFAULT_INFERENCE_MARGIN)) {
        config_add_double_setting_to_string_builder(
            config, sb, arg_token,
            equity_to_double(config->eq_margin_inference));
      }
      break;
    case ARG_TOKEN_P1_INFERENCE_MARGIN:
      if (config->p1_eq_margin_inference != config->eq_margin_inference) {
        config_add_double_setting_to_string_builder(
            config, sb, arg_token,
            equity_to_double(config->p1_eq_margin_inference));
      }
      break;
    case ARG_TOKEN_P2_INFERENCE_MARGIN:
      if (config->p2_eq_margin_inference != config->eq_margin_inference) {
        config_add_double_setting_to_string_builder(
            config, sb, arg_token,
            equity_to_double(config->p2_eq_margin_inference));
      }
      break;
    case ARG_TOKEN_P1_ENDGAME_PLIES:
    case ARG_TOKEN_P2_ENDGAME_PLIES:
      config_add_int_setting_to_string_builder(
          config, sb, arg_token,
          config->solver_settings[arg_token == ARG_TOKEN_P2_ENDGAME_PLIES]
              .endgame_plies);
      break;
    case ARG_TOKEN_P1_PEG_MAX_BAG:
    case ARG_TOKEN_P2_PEG_MAX_BAG:
      config_add_int_setting_to_string_builder(
          config, sb, arg_token,
          config->solver_settings[arg_token == ARG_TOKEN_P2_PEG_MAX_BAG]
              .peg_max_bag);
      break;
    case ARG_TOKEN_P1_PEG_TOP_K:
    case ARG_TOKEN_P2_PEG_TOP_K: {
      const AutoplaySolverSettings *settings =
          &config->solver_settings[arg_token == ARG_TOKEN_P2_PEG_TOP_K];
      config_add_int_list_setting_to_string_builder(config, sb, arg_token,
                                                    settings->peg_stage_top_k,
                                                    settings->peg_num_stages);
      break;
    }
    case ARG_TOKEN_P1_PEG_STRIDE:
    case ARG_TOKEN_P2_PEG_STRIDE:
      config_add_int_setting_to_string_builder(
          config, sb, arg_token,
          config->solver_settings[arg_token == ARG_TOKEN_P2_PEG_STRIDE]
              .peg_scenario_stride);
      break;
    case ARG_TOKEN_P1_PEG_PESSIMISTIC:
    case ARG_TOKEN_P2_PEG_PESSIMISTIC:
      config_add_bool_setting_to_string_builder(
          config, sb, arg_token,
          config->solver_settings[arg_token == ARG_TOKEN_P2_PEG_PESSIMISTIC]
              .peg_pessimistic);
      break;
    case ARG_TOKEN_P1_PEG_NESTED:
    case ARG_TOKEN_P2_PEG_NESTED:
      config_add_bool_setting_to_string_builder(
          config, sb, arg_token,
          config->solver_settings[arg_token == ARG_TOKEN_P2_PEG_NESTED]
              .peg_nested);
      break;
    // The nested knobs are one option for both players; player 1's values
    // stand for both, as the option sets both.
    // Written only once given, so peg and analyze keep choosing their own
    // schedule until then.
    case ARG_TOKEN_PEG_NESTED_CAND_CAPS:
      if (config->peg_nested_cand_caps_set) {
        config_add_int_list_setting_to_string_builder(
            config, sb, arg_token,
            config->solver_settings[0].peg_nested_cand_caps,
            config->solver_settings[0].peg_nested_num_cand_caps);
      }
      break;
    case ARG_TOKEN_PEG_NESTED_DEPTH:
      if (config->peg_nested_depth_set) {
        config_add_int_setting_to_string_builder(
            config, sb, arg_token,
            config->solver_settings[0].peg_nested_max_depth);
      }
      break;
    case ARG_TOKEN_PEG_NESTED_STRIDES:
      if (config->peg_nested_strides_set) {
        config_add_int_list_setting_to_string_builder(
            config, sb, arg_token,
            &config->solver_settings[0].peg_nested_strides[1], PEG_MAX_BAG);
      }
      break;
    case ARG_TOKEN_MOVEGEN_MARGIN:
      if (config->eq_margin_movegen != 0) {
        config_add_double_setting_to_string_builder(
            config, sb, arg_token, equity_to_double(config->eq_margin_movegen));
      }
      break;
    case ARG_TOKEN_MIN_PLAY_ITERATIONS:
      config_add_uint64_setting_to_string_builder(config, sb, arg_token,
                                                  config->min_play_iterations);
      break;
    case ARG_TOKEN_P1_MIN_PLAY_ITERATIONS:
      config_add_uint64_setting_to_string_builder(
          config, sb, arg_token, config->p1_min_play_iterations);
      break;
    case ARG_TOKEN_P2_MIN_PLAY_ITERATIONS:
      config_add_uint64_setting_to_string_builder(
          config, sb, arg_token, config->p2_min_play_iterations);
      break;
    case ARG_TOKEN_USE_GAME_PAIRS:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->use_game_pairs);
      break;
    case ARG_TOKEN_USE_SMALL_PLAYS:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->use_small_plays);
      break;
    case ARG_TOKEN_SIM_WITH_INFERENCE:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->sim_with_inference);
      break;
    case ARG_TOKEN_PAT_LABEL_PLIES:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->pat_label_plies);
      break;
    case ARG_TOKEN_P1_SIM_WITH_INFERENCE:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->p1_sim_with_inference);
      break;
    case ARG_TOKEN_P2_SIM_WITH_INFERENCE:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->p2_sim_with_inference);
      break;
    case ARG_TOKEN_SIM_MARGIN_FORECAST:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->sim_margin_forecast);
      break;
    case ARG_TOKEN_P1_SIM_MARGIN_FORECAST:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->p1_sim_margin_forecast);
      break;
    case ARG_TOKEN_P2_SIM_MARGIN_FORECAST:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->p2_sim_margin_forecast);
      break;
    case ARG_TOKEN_SIM_BAG_CYCLE:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->sim_bag_cycle);
      break;
    case ARG_TOKEN_SIM_TIME_LIMIT_INCLUDES_INFERENCE:
      config_add_bool_setting_to_string_builder(
          config, sb, arg_token, config->sim_time_limit_includes_inference);
      break;
    case ARG_TOKEN_SIM_CENSUS_ROLLOUT:
      // Auto as auto, as the table options are saved: what it decides
      // depends on the machine.
      if (config->sim_census_rollout_auto) {
        string_builder_add_formatted_string(sb, " -%s auto",
                                            config->pargs[arg_token]->name);
      } else {
        config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                  config->sim_census_rollout);
      }
      break;
    case ARG_TOKEN_P1_SIM_BAG_CYCLE:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->p1_sim_bag_cycle);
      break;
    case ARG_TOKEN_P2_SIM_BAG_CYCLE:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->p2_sim_bag_cycle);
      break;
    case ARG_TOKEN_USE_HEAT_MAP:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->use_heat_map);
      break;
    case ARG_TOKEN_WRITE_BUFFER_SIZE:
      config_add_uint64_setting_to_string_builder(
          config, sb, arg_token,
          (uint64_t)autoplay_results_get_write_buffer_size(
              config->autoplay_results));
      break;
    case ARG_TOKEN_HUMAN_READABLE:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->human_readable);
      break;
    case ARG_TOKEN_SHOW_MISTAKES:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->show_mistakes);
      break;
    case ARG_TOKEN_ANALYZE_PEG_MAX_BAG:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->analyze_peg_max_bag);
      break;
    case ARG_TOKEN_ANALYZE_ENDGAME_SPREAD:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->analyze_endgame_spread);
      break;
    case ARG_TOKEN_ANALYZE_RLAMC_MAX_BAG:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->analyze_rlamc_max_bag);
      break;
    case ARG_TOKEN_RANDOM_SEED:
      // Do not save the seed in the settings.
      // The seed should be explicitly set by the user if they want to
      // reproduce certain behaviors.
      break;
    case ARG_TOKEN_NUMBER_OF_THREADS:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->num_threads);
      break;
    case ARG_TOKEN_PRINT_INTERVAL:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->print_interval);
      break;
    case ARG_TOKEN_EXEC_MODE:
      string_builder_add_formatted_string(sb, " -%s ",
                                          config->pargs[arg_token]->name);
      string_builder_add_exec_mode_type(sb, config->exec_mode);
      break;
    case ARG_TOKEN_TT_FRACTION_OF_MEM:
      config_add_double_setting_to_string_builder(config, sb, arg_token,
                                                  config->tt_fraction_of_mem);
      break;
    case ARG_TOKEN_TIME_LIMIT:
      config_add_double_setting_to_string_builder(config, sb, arg_token,
                                                  config->time_limit_seconds);
      break;
    case ARG_TOKEN_P1_TIME_LIMIT:
      config_add_double_setting_to_string_builder(
          config, sb, arg_token, config->p1_time_limit_seconds);
      break;
    case ARG_TOKEN_P2_TIME_LIMIT:
      config_add_double_setting_to_string_builder(
          config, sb, arg_token, config->p2_time_limit_seconds);
      break;
    case ARG_TOKEN_MOVE_BUDGET:
      config_add_uint64_setting_to_string_builder(config, sb, arg_token,
                                                  config->movegen_budget);
      break;
    case ARG_TOKEN_P1_MOVE_BUDGET:
      config_add_uint64_setting_to_string_builder(config, sb, arg_token,
                                                  config->p1_movegen_budget);
      break;
    case ARG_TOKEN_P2_MOVE_BUDGET:
      config_add_uint64_setting_to_string_builder(config, sb, arg_token,
                                                  config->p2_movegen_budget);
      break;
    case ARG_TOKEN_BOOK:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->use_book);
      break;
    case ARG_TOKEN_P1_BOOK:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->p1_use_book);
      break;
    case ARG_TOKEN_P2_BOOK:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->p2_use_book);
      break;
    case ARG_TOKEN_OPENING_BOOK:
      config_add_string_setting_to_string_builder(
          config, sb, arg_token,
          config->opening_book != NULL
              ? opening_book_get_name(config->opening_book)
              : "false");
      break;
    case ARG_TOKEN_SIM_USE_BOOK:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->sim_use_book);
      break;
    case ARG_TOKEN_P1_PLAY_CHOOSER_TIME:
      config_add_double_setting_to_string_builder(
          config, sb, arg_token, config->p1_play_chooser_time_ms);
      break;
    case ARG_TOKEN_P2_PLAY_CHOOSER_TIME:
      config_add_double_setting_to_string_builder(
          config, sb, arg_token, config->p2_play_chooser_time_ms);
      break;
      PLAY_CHOOSER_SETTINGS(PLAY_CHOOSER_SETTING_CASES)
      config_add_play_chooser_setting_to_string_builder(config, sb, arg_token);
      break;
#undef PLAY_CHOOSER_SETTING_CASES
    case ARG_TOKEN_OVERTIME_PENALTY_POINTS:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               config->overtime_penalty_points);
      break;
    case ARG_TOKEN_OVERTIME_PERIOD:
      config_add_double_setting_to_string_builder(config, sb, arg_token,
                                                  config->overtime_period_ms);
      break;
    case ARG_TOKEN_SAMPLING_RULE:
      string_builder_add_formatted_string(sb, " -%s ",
                                          config->pargs[arg_token]->name);
      string_builder_add_sampling_rule(sb, config->sampling_rule);
      break;
    case ARG_TOKEN_P1_SAMPLING_RULE:
      string_builder_add_formatted_string(sb, " -%s ",
                                          config->pargs[arg_token]->name);
      string_builder_add_sampling_rule(sb, config->p1_sampling_rule);
      break;
    case ARG_TOKEN_P2_SAMPLING_RULE:
      string_builder_add_formatted_string(sb, " -%s ",
                                          config->pargs[arg_token]->name);
      string_builder_add_sampling_rule(sb, config->p2_sampling_rule);
      break;
    case ARG_TOKEN_THRESHOLD:
      string_builder_add_formatted_string(sb, " -%s ",
                                          config->pargs[arg_token]->name);
      string_builder_add_threshold(sb, config->threshold);
      break;
    case ARG_TOKEN_P1_THRESHOLD:
      string_builder_add_formatted_string(sb, " -%s ",
                                          config->pargs[arg_token]->name);
      string_builder_add_threshold(sb, config->p1_threshold);
      break;
    case ARG_TOKEN_P2_THRESHOLD:
      string_builder_add_formatted_string(sb, " -%s ",
                                          config->pargs[arg_token]->name);
      string_builder_add_threshold(sb, config->p2_threshold);
      break;
    case ARG_TOKEN_CUTOFF:
      config_add_double_setting_to_string_builder(
          config, sb, arg_token, convert_cutoff_to_user_cutoff(config->cutoff));
      break;
    case ARG_TOKEN_CERTAIN_MARGIN:
      config_add_double_setting_to_string_builder(
          config, sb, arg_token, 100.0 * config->prune_options.certain_margin);
      break;
    case ARG_TOKEN_P1_CERTAIN_MARGIN:
      config_add_double_setting_to_string_builder(
          config, sb, arg_token,
          100.0 * config->player_prune_options[0].certain_margin);
      break;
    case ARG_TOKEN_P2_CERTAIN_MARGIN:
      config_add_double_setting_to_string_builder(
          config, sb, arg_token,
          100.0 * config->player_prune_options[1].certain_margin);
      break;
    case ARG_TOKEN_PRUNE_MARGIN:
      config_add_double_setting_to_string_builder(
          config, sb, arg_token, 100.0 * config->prune_options.similar_margin);
      break;
    case ARG_TOKEN_P1_PRUNE_MARGIN:
      config_add_double_setting_to_string_builder(
          config, sb, arg_token,
          100.0 * config->player_prune_options[0].similar_margin);
      break;
    case ARG_TOKEN_P2_PRUNE_MARGIN:
      config_add_double_setting_to_string_builder(
          config, sb, arg_token,
          100.0 * config->player_prune_options[1].similar_margin);
      break;
    case ARG_TOKEN_PRUNE_SAMPLES:
      config_add_uint64_setting_to_string_builder(
          config, sb, arg_token, config->prune_options.similar_samples);
      break;
    case ARG_TOKEN_P1_PRUNE_SAMPLES:
      config_add_uint64_setting_to_string_builder(
          config, sb, arg_token,
          config->player_prune_options[0].similar_samples);
      break;
    case ARG_TOKEN_P2_PRUNE_SAMPLES:
      config_add_uint64_setting_to_string_builder(
          config, sb, arg_token,
          config->player_prune_options[1].similar_samples);
      break;
    case ARG_TOKEN_UTILITY_W_WINPCT:
      config_add_double_setting_to_string_builder(config, sb, arg_token,
                                                  config->utility_w_winpct);
      break;
    case ARG_TOKEN_UTILITY_W_SPREAD:
      config_add_double_setting_to_string_builder(config, sb, arg_token,
                                                  config->utility_w_spread);
      break;
    case ARG_TOKEN_UTILITY_SPREAD_SCALE:
      config_add_double_setting_to_string_builder(config, sb, arg_token,
                                                  config->utility_spread_scale);
      break;
    case ARG_TOKEN_P1_UTILITY_W_WINPCT:
      config_add_double_setting_to_string_builder(config, sb, arg_token,
                                                  config->p1_utility_w_winpct);
      break;
    case ARG_TOKEN_P2_UTILITY_W_WINPCT:
      config_add_double_setting_to_string_builder(config, sb, arg_token,
                                                  config->p2_utility_w_winpct);
      break;
    case ARG_TOKEN_P1_UTILITY_W_SPREAD:
      config_add_double_setting_to_string_builder(config, sb, arg_token,
                                                  config->p1_utility_w_spread);
      break;
    case ARG_TOKEN_P2_UTILITY_W_SPREAD:
      config_add_double_setting_to_string_builder(config, sb, arg_token,
                                                  config->p2_utility_w_spread);
      break;
    case ARG_TOKEN_P1_UTILITY_SPREAD_SCALE:
      config_add_double_setting_to_string_builder(
          config, sb, arg_token, config->p1_utility_spread_scale);
      break;
    case ARG_TOKEN_P2_UTILITY_SPREAD_SCALE:
      config_add_double_setting_to_string_builder(
          config, sb, arg_token, config->p2_utility_spread_scale);
      break;
    case ARG_TOKEN_PRINT_BOARDS:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->print_boards);
      break;
    case ARG_TOKEN_BOARD_COLOR:
      string_builder_add_formatted_string(sb, " -%s ",
                                          config->pargs[arg_token]->name);
      string_builder_add_game_string_board_color_type(
          sb, config->game_string_options->board_color);
      break;
    case ARG_TOKEN_BOARD_TILE_GLYPHS:
      string_builder_add_formatted_string(sb, " -%s ",
                                          config->pargs[arg_token]->name);
      string_builder_add_game_string_board_tile_glyphs_type(
          sb, config->game_string_options->board_tile_glyphs);
      break;
    case ARG_TOKEN_BOARD_BORDER:
      string_builder_add_formatted_string(sb, " -%s ",
                                          config->pargs[arg_token]->name);
      string_builder_add_game_string_board_border_type(
          sb, config->game_string_options->board_border);
      break;
    case ARG_TOKEN_BOARD_COLUMN_LABEL:
      string_builder_add_formatted_string(sb, " -%s ",
                                          config->pargs[arg_token]->name);
      string_builder_add_game_string_board_column_label_type(
          sb, config->game_string_options->board_column_label);
      break;
    case ARG_TOKEN_ON_TURN_MARKER:
      string_builder_add_formatted_string(sb, " -%s ",
                                          config->pargs[arg_token]->name);
      string_builder_add_game_string_on_turn_marker_type(
          sb, config->game_string_options->on_turn_marker);
      break;
    case ARG_TOKEN_ON_TURN_COLOR:
      string_builder_add_formatted_string(sb, " -%s ",
                                          config->pargs[arg_token]->name);
      string_builder_add_game_string_on_turn_color_type(
          sb, config->game_string_options->on_turn_color);
      break;
    case ARG_TOKEN_ON_TURN_SCORE_STYLE:
      string_builder_add_formatted_string(sb, " -%s ",
                                          config->pargs[arg_token]->name);
      string_builder_add_game_string_on_turn_score_style_type(
          sb, config->game_string_options->on_turn_score_style);
      break;
    case ARG_TOKEN_PRETTY:
      break;
    case ARG_TOKEN_PRINT_ON_FINISH:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->print_on_finish);
      break;
    case ARG_TOKEN_SHOW_GAME_WITH_MOVES:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->show_game_with_moves);
      break;
    case ARG_TOKEN_SHOW_PROMPT:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->show_prompt);
      break;
    case ARG_TOKEN_SAVE_SETTINGS:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->save_settings);
      break;
    case ARG_TOKEN_SETTINGS_VERSION:
      config_add_int_setting_to_string_builder(config, sb, arg_token,
                                               CONFIG_SETTINGS_VERSION);
      break;
    case ARG_TOKEN_AUTOSAVE_GCG:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->autosave_gcg);
      break;
    case ARG_TOKEN_FG_REQUIRED:
      config_add_bool_setting_to_string_builder(config, sb, arg_token,
                                                config->fg_required);
      break;
    case NUMBER_OF_ARG_TOKENS:
      log_fatal("encountered invalid arg token when saving settings");
      break;
    }
  }
}

void config_add_settings_to_string_builder(const Config *config,
                                           StringBuilder *sb) {
  config_add_settings_to_string_builder_internal(config, sb, false);
}

void config_add_saved_settings_to_string_builder(const Config *config,
                                                 StringBuilder *sb) {
  config_add_settings_to_string_builder_internal(config, sb, true);
}

bool config_command_turns_off_save_settings(Config *config, const char *cmd) {
  if (is_string_empty_or_whitespace(cmd)) {
    return false;
  }
  ErrorStack *error_stack = error_stack_create();
  StringSplitter *cmd_split_string = split_string_by_whitespace(cmd, true);
  string_splitter_trim_char(cmd_split_string, ';');
  config_load_parsed_args(config, cmd_split_string, cmd, error_stack);
  bool save_settings = true;
  if (error_stack_is_empty(error_stack)) {
    config_load_bool(config, ARG_TOKEN_SAVE_SETTINGS, &save_settings,
                     error_stack);
  }
  string_splitter_destroy(cmd_split_string);
  const bool turns_off = error_stack_is_empty(error_stack) && !save_settings;
  error_stack_destroy(error_stack);
  return turns_off;
}

// A setting whose default changed in `version`: a settings file older than
// that recorded the old default, which looks the same as a choice, so the
// loader drops the setting and the new default applies.
typedef struct StaleSetting {
  int version;
  arg_token_t arg_token;
} StaleSetting;

static const StaleSetting config_stale_settings[] = {
    {2, ARG_TOKEN_PEG_PESSIMISTIC},    {2, ARG_TOKEN_P1_USE_WMP},
    {2, ARG_TOKEN_P2_USE_WMP},         {2, ARG_TOKEN_PEG_NESTED_CAND_CAPS},
    {2, ARG_TOKEN_PEG_NESTED_DEPTH},   {2, ARG_TOKEN_PEG_NESTED_STRIDES},
    {2, ARG_TOKEN_ENDGAME_PLIES},      {2, ARG_TOKEN_PEG_OUT_WIDTH},
    {3, ARG_TOKEN_SIM_CENSUS_ROLLOUT},
};

// The arg token whose full name is `name` (without its dash), or
// NUMBER_OF_ARG_TOKENS.
static arg_token_t config_arg_token_from_full_name(const Config *config,
                                                   const char *name) {
  for (arg_token_t arg_token = 0; arg_token < NUMBER_OF_ARG_TOKENS;
       arg_token++) {
    if (strings_equal(config->pargs[arg_token]->name, name)) {
      return arg_token;
    }
  }
  return NUMBER_OF_ARG_TOKENS;
}

static bool config_setting_is_stale(arg_token_t arg_token, int file_version) {
  const int num_stale =
      (int)(sizeof(config_stale_settings) / sizeof(config_stale_settings[0]));
  for (int stale_idx = 0; stale_idx < num_stale; stale_idx++) {
    if (config_stale_settings[stale_idx].arg_token == arg_token &&
        config_stale_settings[stale_idx].version > file_version) {
      return true;
    }
  }
  return false;
}

// The settings that load together: a lexicon goes with its letter
// distribution, leaves, PAT weights and pre-endgame adjustments, and loading
// them stops at the first that fails, so they are tried in a scratch config
// before they are applied. A lexicon loaded apart from a saved 'pat none' or
// 'pegadjust none' would load its own weights or adjustments first.
static const arg_token_t config_lexicon_settings[] = {
    ARG_TOKEN_LETTER_DISTRIBUTION,
    ARG_TOKEN_LEXICON,
    ARG_TOKEN_P1_LEXICON,
    ARG_TOKEN_P2_LEXICON,
    ARG_TOKEN_LEAVES,
    ARG_TOKEN_P1_LEAVES,
    ARG_TOKEN_P2_LEAVES,
    ARG_TOKEN_PAT,
    ARG_TOKEN_P1_PAT,
    ARG_TOKEN_P2_PAT,
    ARG_TOKEN_PEG_ADJUST,
    ARG_TOKEN_P1_PEG_ADJUST,
    ARG_TOKEN_P2_PEG_ADJUST,
    ARG_TOKEN_INFERENCE_TEMPERATURES,
    ARG_TOKEN_P1_INFERENCE_TEMPERATURES,
    ARG_TOKEN_P2_INFERENCE_TEMPERATURES,
};

static bool config_setting_is_lexicon_setting(arg_token_t arg_token) {
  const int num_lexicon = (int)(sizeof(config_lexicon_settings) /
                                sizeof(config_lexicon_settings[0]));
  for (int lexicon_idx = 0; lexicon_idx < num_lexicon; lexicon_idx++) {
    if (config_lexicon_settings[lexicon_idx] == arg_token) {
      return true;
    }
  }
  return false;
}

// Whether a settings file item names a setting rather than giving a value,
// by the rule the command parser uses: a dash followed by anything but a
// digit, so that a negative number is a value.
static bool config_settings_item_is_name(const char *item) {
  return string_length(item) > 1 && item[0] == '-' &&
         !isdigit((unsigned char)item[1]);
}

// The -fileversion a settings file line records, or 1 when it records none.
static int config_settings_line_version(const Config *config,
                                        const StringSplitter *items) {
  const int num_items = string_splitter_get_number_of_items(items);
  const char *version_name = config->pargs[ARG_TOKEN_SETTINGS_VERSION]->name;
  int file_version = 1;
  for (int item_idx = 0; item_idx + 1 < num_items; item_idx++) {
    const char *item = string_splitter_get_item(items, item_idx);
    if (item[0] == '-' && strings_equal(item + 1, version_name)) {
      ErrorStack *error_stack = error_stack_create();
      file_version = string_to_int(
          string_splitter_get_item(items, item_idx + 1), error_stack);
      if (!error_stack_is_empty(error_stack)) {
        file_version = 1;
      }
      error_stack_destroy(error_stack);
    }
  }
  return file_version;
}

// Items [first_idx, end_idx) of `items`, joined by spaces.
static char *config_settings_join_items(const StringSplitter *items,
                                        int first_idx, int end_idx) {
  StringBuilder *sb = string_builder_create();
  for (int item_idx = first_idx; item_idx < end_idx; item_idx++) {
    if (item_idx > first_idx) {
      string_builder_add_char(sb, ' ');
    }
    string_builder_add_string(sb, string_splitter_get_item(items, item_idx));
  }
  return string_builder_dump_and_destroy(sb, NULL);
}

// Splits a settings file line into what to load: the lexicon settings
// together, as one string of settings (empty when the line has none), and
// each other setting on its own in `settings`, so that a value that fails to
// load loses only itself. A setting is a name and the values up to the next
// name. Settings the file does not keep, those whose defaults changed after
// the line's -fileversion, and -fileversion itself are dropped. Unknown names
// (only a current full name is known) and lines that are not set commands
// are dropped with a warning.
static void config_settings_line_split(Config *config, const char *line,
                                       StringBuilder *lexicon_settings,
                                       StringList *settings,
                                       StringList *warnings) {
  StringSplitter *items = split_string_by_whitespace(line, true);
  const int num_items = string_splitter_get_number_of_items(items);
  if (num_items == 0) {
    string_splitter_destroy(items);
    return;
  }
  ErrorStack *command_error_stack = error_stack_create();
  const arg_token_t command_token =
      get_token_from_string(config, string_splitter_get_item(items, 0),
                            /*prefer_command=*/true, command_error_stack);
  error_stack_destroy(command_error_stack);
  if (command_token != ARG_TOKEN_SET) {
    char *warning = get_formatted_string(
        "ignored a line that is not a set command: %s", line);
    string_list_add_string(warnings, warning);
    free(warning);
    string_splitter_destroy(items);
    return;
  }
  const int file_version = config_settings_line_version(config, items);
  int item_idx = 1;
  while (item_idx < num_items) {
    const char *name_item = string_splitter_get_item(items, item_idx);
    int end_idx = item_idx + 1;
    while (end_idx < num_items &&
           !config_settings_item_is_name(
               string_splitter_get_item(items, end_idx))) {
      end_idx++;
    }
    char *setting = config_settings_join_items(items, item_idx, end_idx);
    const arg_token_t arg_token =
        config_settings_item_is_name(name_item)
            ? config_arg_token_from_full_name(config, name_item + 1)
            : NUMBER_OF_ARG_TOKENS;
    if (arg_token == NUMBER_OF_ARG_TOKENS) {
      char *warning =
          config_settings_item_is_name(name_item)
              ? get_formatted_string("ignored unknown setting %s", setting)
              : get_formatted_string("ignored '%s', which follows no setting",
                                     setting);
      string_list_add_string(warnings, warning);
      free(warning);
    } else if (config_setting_is_saved(arg_token) &&
               !config_setting_is_stale(arg_token, file_version) &&
               arg_token != ARG_TOKEN_SETTINGS_VERSION) {
      if (config_setting_is_lexicon_setting(arg_token)) {
        if (string_builder_length(lexicon_settings) > 0) {
          string_builder_add_char(lexicon_settings, ' ');
        }
        string_builder_add_string(lexicon_settings, setting);
      } else {
        string_list_add_string(settings, setting);
      }
    }
    free(setting);
    item_idx = end_idx;
  }
  string_splitter_destroy(items);
}

// Loads `settings` into a scratch config with config's data paths, so that
// settings which can fail part way are checked before they are applied.
static void config_try_settings(const Config *config, const char *settings,
                                ErrorStack *error_stack) {
  const ConfigArgs args = {.data_paths = config->data_paths,
                           .settings_filename = config->settings_filename,
                           .use_wmp = false};
  Config *scratch = config_create(&args, error_stack);
  if (!scratch) {
    return;
  }
  scratch->save_settings = false;
  if (error_stack_is_empty(error_stack)) {
    char *cmd = get_formatted_string(
        "%s %s", config->pargs[ARG_TOKEN_SET]->name, settings);
    config_load_command(scratch, cmd, error_stack);
    free(cmd);
  }
  config_destroy(scratch);
}

// Applies `settings`, first trying them in a scratch config when
// `try_first`, or adds a warning naming them and why they failed.
static void config_apply_settings(Config *config, const char *settings,
                                  bool try_first, StringList *warnings) {
  ErrorStack *error_stack = error_stack_create();
  if (try_first) {
    config_try_settings(config, settings, error_stack);
  }
  if (error_stack_is_empty(error_stack)) {
    char *cmd = get_formatted_string(
        "%s %s", config->pargs[ARG_TOKEN_SET]->name, settings);
    config_load_command(config, cmd, error_stack);
    free(cmd);
  }
  if (!error_stack_is_empty(error_stack)) {
    // One line per warning: the errors, which are one per line, are joined.
    char *errors = error_stack_get_string_and_reset(error_stack);
    StringSplitter *error_lines = split_string_by_newline(errors, true);
    const int num_error_lines =
        string_splitter_get_number_of_items(error_lines);
    StringBuilder *warning_sb = string_builder_create();
    string_builder_add_formatted_string(warning_sb, "ignored %s: ", settings);
    for (int line_idx = 0; line_idx < num_error_lines; line_idx++) {
      if (line_idx > 0) {
        string_builder_add_string(warning_sb, "; ");
      }
      string_builder_add_string(
          warning_sb, string_splitter_get_item(error_lines, line_idx));
    }
    string_list_add_string(warnings, string_builder_peek(warning_sb));
    string_builder_destroy(warning_sb);
    string_splitter_destroy(error_lines);
    free(errors);
  }
  error_stack_destroy(error_stack);
}

// The settings are loaded one command at a time, the lexicon's before the pool
// shift's. A player set to auto therefore has no pool shift until the next
// command, which applies it as every command does. So a rack value table is
// not read, and nothing is said of it, for a player the file goes on to set to
// a weight, or when that command is one that auto plays without it, such as
// autoplay.
void config_load_settings(Config *config, const char *settings_string,
                          StringList *warnings) {
  config->pool_shift_auto_waits = true;
  StringSplitter *lines = split_string_by_newline(settings_string, true);
  const int num_lines = string_splitter_get_number_of_items(lines);
  for (int line_idx = 0; line_idx < num_lines; line_idx++) {
    StringBuilder *lexicon_settings = string_builder_create();
    StringList *settings = string_list_create();
    config_settings_line_split(config,
                               string_splitter_get_item(lines, line_idx),
                               lexicon_settings, settings, warnings);
    if (string_builder_length(lexicon_settings) > 0) {
      config_apply_settings(config, string_builder_peek(lexicon_settings), true,
                            warnings);
    }
    const int num_settings = string_list_get_count(settings);
    for (int setting_idx = 0; setting_idx < num_settings; setting_idx++) {
      config_apply_settings(config,
                            string_list_get_string(settings, setting_idx),
                            false, warnings);
    }
    string_list_destroy(settings);
    string_builder_destroy(lexicon_settings);
  }
  string_splitter_destroy(lines);
  config->pool_shift_auto_waits = false;
}

void save_config_settings(const Config *config, ErrorStack *error_stack) {
  if (!config_get_save_settings(config)) {
    return;
  }
  StringBuilder *sb = string_builder_create();
  config_add_saved_settings_to_string_builder(config, sb);
  write_string_to_file(config_get_settings_filename(config), "wb",
                       string_builder_peek(sb), error_stack);
  string_builder_destroy(sb);
}
