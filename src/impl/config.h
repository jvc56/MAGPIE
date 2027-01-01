#ifndef CONFIG_H
#define CONFIG_H

#include "../def/autoplay_defs.h"
#include "../def/config_defs.h"
#include "../def/convert_defs.h"
#include "../def/game_defs.h"
#include "../def/game_history_defs.h"
#include "../ent/autoplay_results.h"
#include "../ent/autoplay_solver_settings.h"
#include "../ent/board_layout.h"
#include "../ent/conversion_results.h"
#include "../ent/endgame_results.h"
#include "../ent/game.h"
#include "../ent/game_history.h"
#include "../ent/inference_carry.h"
#include "../ent/inference_results.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/opening_book.h"
#include "../ent/play_chooser_settings.h"
#include "../ent/players_data.h"
#include "../ent/rack.h"
#include "../ent/rlamc_args.h"
#include "../ent/sim_args.h"
#include "../ent/sim_results.h"
#include "../ent/thread_control.h"
#include "../ent/win_pct.h"
#include "../impl/simmer.h"
#include "../util/io_util.h"
#include "../util/json.h"
#include "../util/string_util.h"
#include "autoplay.h"
#include "belief_sim.h"
#include "endgame.h"
#include "peg.h"
#include "play_chooser.h"
#include "task_watch.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct Config Config;

typedef struct ConfigArgs {
  const char *data_paths;
  const char *settings_filename;
  bool use_wmp;
  // Build a lexicon's missing wordmap on its first use rather than failing to
  // load it (see config_wordmap_for_first_use). The magpie executable does
  // for data that `data fetch` put in place, which has no wordmaps; library
  // users, tests and contribute's task configurations, which build the
  // wordmaps their jobs pin themselves, do not.
  bool build_missing_wordmaps;
  // The disk tables built on first use may take together before the least
  // recently used are deleted, for a test to reach; 0 is the usual limit.
  int64_t auto_table_cap_bytes;
  // -wmp defaults to auto: the wordmap is used when this machine has the
  // disk and memory for it. The
  // magpie executable and the library's magpie_create() do; tests, browser
  // games and contribute's task configurations state what they use, with
  // use_wmp for the wordmap. So does -scensus, which steers sims' rollouts when
  // this machine has the memory and the rollouts pay for the census's build,
  // and so does -pegadjust, which gives each player its lexicon's own
  // pre-endgame adjustments where the data has them.
  bool auto_tables;
  // -poolshift defaults to auto, the exact leave values where the leaves have
  // a rack value table. The magpie executable does; the library, tests,
  // browser games and contribute's task configurations start without the pool
  // shift and state what they use.
  bool auto_pool_shift;
} ConfigArgs;

// Constructors and Destructors
// This build's version, for the contribution client's version negotiation.
const char *config_get_magpie_version(void);

// One player's simulation settings, for tests of the contribute path.
// A player's autoplay endgame and pre-endgame solving settings.
const AutoplaySolverSettings *
config_get_player_solver_settings(const Config *config, int player_index);
int config_get_player_sim_plies(const Config *config, int player_index);
bool config_get_player_sim_margin_forecast(const Config *config,
                                           int player_index);
bool config_get_sim_margin_forecast(const Config *config);
bool config_get_player_sim_bag_cycle(const Config *config, int player_index);
bool config_get_sim_bag_cycle(const Config *config);
bool config_get_player_sim_finish(const Config *config, int player_index);
bool config_get_sim_finish(const Config *config);
const PlayChooserSettings *
config_get_play_chooser_settings(const Config *config, int player_index);
// Sets up a PlayChooser for player_index as autoplay does, on the config's
// threads and as the only one running. The caller sets what depends on the
// game: the clock or fixed time, the overtime period, the challenges and the
// seed.
void config_fill_player_play_chooser_strategy(const Config *config,
                                              int player_index,
                                              PlayChooserStrategy *strategy);
bool config_get_player_sim_lamc(const Config *config, int player_index);
bool config_get_sim_lamc(const Config *config);
bool config_get_player_sim_rlamc(const Config *config, int player_index);
bool config_get_sim_rlamc(const Config *config);
// The RLAMC settings of a sim (-rlamc and the -rlamc* options).
const RlamcArgs *config_get_rlamc_args(const Config *config);
int config_get_autoplay_static_bag(const Config *config);
// Whether the player opens each autoplay game with the opening book (-book1,
// -book2), the name of the book loaded (-obook), or NULL for none, and
// whether inferences carry over (-icarry).
bool config_get_player_use_book(const Config *config, int player_index);
const char *config_get_opening_book_name(const Config *config);
bool config_get_inference_carry(const Config *config);
// The tables the inferences of the game history carry over in (see
// inference_carry.h), kept between commands.
InferenceCarry *config_get_inference_carry_tables(const Config *config);
int config_get_player_num_plays(const Config *config, int player_index);
uint64_t config_get_player_max_iterations(const Config *config,
                                          int player_index);

// Applies one player object from a birdtest task request to player
// `player_index`, first resetting every per-player setting the request can
// leave null to MAGPIE's defaults. Exposed so the reset can be tested: it is
// what stops one task's settings leaking into the next.
void config_contribute_apply_player_settings(Config *config,
                                             const JsonValue *player,
                                             int player_index,
                                             ErrorStack *error_stack);

// Resets the run-wide settings no task request states -- bingo bonus, movegen
// margin, sim cutoff, multi-threading mode, small plays -- to MAGPIE's
// defaults, so a contributor's settings.txt or an earlier task cannot change
// what a task computes. Exposed so the reset can be tested.
void config_contribute_reset_shared_settings(Config *config);

// Applies the run-wide settings a task request states: the bingo bonus, and
// the simulation cutoff when states_cutoff. Both are required. Exposed for
// testing.
void config_contribute_apply_run_settings(Config *config,
                                          const JsonValue *request,
                                          bool states_cutoff,
                                          ErrorStack *error_stack);

// Applies a games or game_pairs request's autoplay_static_bag (-apstaticbag),
// which it must state, 0 to the largest -apstaticbag. Exposed for testing.
void config_contribute_apply_autoplay_static_bag(Config *config,
                                                 const JsonValue *request,
                                                 ErrorStack *error_stack);

// Applies a games or game_pairs request's opening books (`opening_book` per
// player, null or absent for none), loading the book the claim pins in
// `state`'s expected_data, or the `book` of a player's play_chooser if this
// contributor has it. Refuses two different books, and an `opening_book` the
// claim does not pin. Exposed for testing.
struct ContributeState;
void config_contribute_apply_opening_books(Config *config,
                                           const JsonValue *player1,
                                           const JsonValue *player2,
                                           struct ContributeState *state,
                                           ErrorStack *error_stack);

// Gives a games or game_pairs request's players the PAT weights, inference
// temperatures and pre-endgame adjustments they name, which the claim must pin
// in `state`'s expected_data, and drops any other. NULL players name none.
// Exposed for testing.
void config_contribute_load_player_tables(Config *config,
                                          const JsonValue *player1,
                                          const JsonValue *player2,
                                          const struct ContributeState *state,
                                          ErrorStack *error_stack);

// Applies a games or game_pairs request's threading_mode: igp when absent,
// and refuses a value other than "igp" or "pgp". Exposed for testing.
void config_contribute_apply_threading_mode(Config *config,
                                            const JsonValue *request,
                                            ErrorStack *error_stack);

// The multi-threading mode a task config is set to. Exposed for testing.
multi_threading_mode_t config_get_multi_threading_mode(const Config *config);

// Reads the job-wide names every task request carries -- the variant, the
// letter distribution and the board layout, plus leave generation's top-level
// lexicon -- and refuses a request that leaves out the variant, the
// distribution or the layout, or names any of them with something that is not
// a plain data name. The distribution and the layout are required rather than
// defaulted: both change what a task computes, and a default is this build's
// to choose. Exposed for testing.
bool config_contribute_validate_common(const JsonValue *request,
                                       const char **lexicon,
                                       const char **variant,
                                       const char **letter_distribution,
                                       const char **board_layout,
                                       ErrorStack *error_stack);

// Copies one player's simulation settings into the run-wide ones that
// impl_move_gen and impl_sim read. The opening-rack executor analyses through
// those entry points, which ignore the per-player settings a request applies.
// The first half of analysing one opening rack: the empty board, the rack
// drawn, and the moves to rank generated -- every play up to num_plays for a
// simulating player, whatever its recorder. With `candidates` (a JSON array
// of move strings, or NULL for none), exactly those moves instead, validated
// against the rack and the lexicon: no move generation. False, with the error
// pushed, on an unusable rack or candidate.
bool config_contribute_generate_for_rack(Config *config, const char *rack_str,
                                         uint64_t seed, bool simming,
                                         const JsonValue *candidates,
                                         ErrorStack *error_stack);

void config_contribute_use_player_settings_for_analysis(Config *config,
                                                        int player_index);

// Loads the variant, board layout, lexicon, letter distribution and leaves a
// task states, with each player's wordmap use set before
// the load reads those flags. Exposed so that ordering can be tested: set
// afterwards, each task's flags applied to the next task.
void config_contribute_load_lexicon_and_variant(
    Config *config, const char *lexicon, const char *variant,
    const char *letter_distribution, const char *board_layout,
    const char *p1_lexicon, const char *p2_lexicon, const char *p1_leaves,
    const char *p2_leaves, bool p1_use_wordmap, bool p2_use_wordmap,
    ErrorStack *error_stack);

Config *config_create(const ConfigArgs *args, ErrorStack *error_stack);
void config_destroy(Config *config);

// Loading commands and execution
// Adds the first sentence of the command or option's help, which is what a
// list shows of it.
void config_add_help_summary(const Config *config, arg_token_t arg_token,
                             StringBuilder *sb);
// The name a command or option is typed by.
const char *config_get_parg_name(const Config *config, arg_token_t arg_token);

void config_load_command(Config *config, const char *cmd,
                         ErrorStack *error_stack);
void config_execute_command(Config *config, ErrorStack *error_stack);
char *config_get_execute_status(Config *config);
char *config_show_game_while_running(const Config *config);
bool config_continue_on_coldstart(const Config *config);
bool config_run_str_api_command(Config *config, ErrorStack *error_stack,
                                char **output);

// Getters
const char *config_get_data_paths(const Config *config);
int config_get_bingo_bonus(const Config *config);
gcg_scores_t config_get_gcg_scores(const Config *config);
BoardLayout *config_get_board_layout(const Config *config);
game_variant_t config_get_game_variant(const Config *config);
WinPct *config_get_win_pcts(const Config *config);
// Loads the win percentage table the config uses (see -winpct and
// DEFAULT_WIN_PCT_PREFIX) when it is not loaded yet, and checks that it
// covers the letter distribution's bag (ERROR_STATUS_CONFIG_WIN_PCT_TOO_SMALL).
void config_load_win_pcts(Config *config, ErrorStack *error_stack);
int config_get_num_plays(const Config *config);
int config_get_num_small_plays(const Config *config);
int config_get_plies(const Config *config);
int config_get_shplies(const Config *config);
bool config_get_show_bu(const Config *config);
int config_get_endgame_plies(const Config *config);
// How many lines an endgame solve finds (-etopk).
int config_get_endgame_top_k(const Config *config);
uint64_t config_get_max_iterations(const Config *config);
// Each command's movegen budget (-movegenlimit); 0 is none.
uint64_t config_get_movegen_limit(const Config *config);
// A player's movegen budget for one move (-mb1, -mb2, or a task's
// movegens_per_move); 0 is none.
uint64_t config_get_player_movegen_budget(const Config *config,
                                          int player_index);
// The racks that steer a player's inferences (-isteerracks), or 0 for a player
// whose inferences are not steered.
int config_get_player_inference_steer_racks(const Config *config,
                                            int player_index);
uint64_t config_get_seed(const Config *config);
double config_get_stop_cond_pct(const Config *config);
bool config_get_use_game_pairs(const Config *config);
bool config_get_use_small_plays(const Config *config);
bool config_get_human_readable(const Config *config);
void config_set_human_readable(Config *config, bool human_readable);
// See AutoplayArgs.leavegen_write_files: true but for contribute's
// leave_generation executor, which turns it off for its run.
void config_set_leavegen_write_files(Config *config, bool write_files);
bool config_get_show_mistakes(const Config *config);
bool config_get_show_prompt(const Config *config);
bool config_get_save_settings(const Config *config);
bool config_get_fg_required(const Config *config);
double config_get_tt_fraction_of_mem(const Config *config);
double config_get_utility_w_winpct(const Config *config);
double config_get_utility_w_spread(const Config *config);
double config_get_utility_spread_scale(const Config *config);
double config_get_p1_utility_w_winpct(const Config *config);
double config_get_p1_utility_w_spread(const Config *config);
double config_get_p1_utility_spread_scale(const Config *config);
double config_get_p2_utility_w_winpct(const Config *config);
double config_get_p2_utility_w_spread(const Config *config);
double config_get_p2_utility_spread_scale(const Config *config);
PlayersData *config_get_players_data(const Config *config);
LetterDistribution *config_get_ld(const Config *config);
ThreadControl *config_get_thread_control(const Config *config);
// Fills peg_args with the peg command's arguments (defaults plus any -peg*
// settings), leaving the poll and only/protect move sets unset.
void config_fill_peg_args(Config *config, PegArgs *peg_args);
// The endgame command's arguments for the current position.
void config_fill_endgame_args(Config *config, EndgameArgs *endgame_args);
exec_mode_t config_get_exec_mode(const Config *config);
Game *config_get_game(const Config *config);
GameHistory *config_get_game_history(const Config *config);
MoveList *config_get_move_list(const Config *config);
// Empties the move list, for a list built move by move (addmoves), and
// marks the sim results stale.
void config_reset_move_list_and_invalidate_sim_results(Config *config);
// Whether the next sims that infer draw from the inference already in the
// inference results instead of inferring again. Only for a caller that knows
// those results are a finished sim inference of the position the sim is
// given, with the same inference settings (a sim run again with other
// settings of its own).
void config_set_sim_reuse_inference(Config *config, bool reuse);

// An inference set aside from a configuration, with what the belief networks
// made of it: results is NULL until one is.
typedef struct KeptInference {
  InferenceResults *results;
  bool belief_report_on;
  BeliefSimReport belief_report;
} KeptInference;

// Exchanges the configuration's inference with `kept`, for a sim run again to
// draw from (config_set_sim_reuse_inference). Not while a command runs.
void config_swap_inference(Config *config, KeptInference *kept);
// Whether the next sims that infer list their plays, with no iterations yet,
// in the sim results while they do; off, the results are empty until the sim
// starts.
void config_set_sim_lists_plays_during_inference(Config *config, bool lists);
// Whether the last sim inferred (or drew from a reused inference) and its
// inference finished, not interrupted.
bool config_get_sim_used_valid_inference(const Config *config);
// How the next sims treat some of their plays besides playing them (a
// challenge bonus, or challenged off; see SimArgs.candidate_adjustments),
// copied; none clears them, as resetting the move list does.
void config_set_sim_candidate_adjustments(
    Config *config, const SimCandidateAdjustment *adjustments,
    int num_adjustments);
SimResults *config_get_sim_results(const Config *config);
// The last infer command's results. Read them only once it has finished.
InferenceResults *config_get_inference_results(const Config *config);
// What the belief networks (-ibelief) made of the inference last written to
// the inference results by infer or a sim. False when -ibelief was off for
// it. Otherwise *report is what they said (belief_sim.h), or NULL with
// *unavailable saying why there are no networks.
bool config_get_belief_report(const Config *config,
                              const BeliefSimReport **report,
                              const char **unavailable);
EndgameResults *config_get_endgame_results(const Config *config);
char *config_get_peg_outcomes(Config *config, const char *move);

const PegResult *config_get_peg_result(const Config *config);
// The play the last choose command chose, or NULL when it chose none.
const Move *config_get_chosen_move(const Config *config);
// The seconds the last choose command gave its search.
double config_get_chosen_move_seconds(const Config *config);
// How the last choose command chose its play, or NULL if it chose none.
const PlayChooserReport *config_get_choose_report(const Config *config);
// Whether the last decidechallenge command's play was a phony, and in
// *should_challenge whether it is challenged off.
bool config_get_challenge_decision(const Config *config,
                                   bool *should_challenge);
// Copies the pre-endgame solve's live ranking into *snapshot. Safe while the
// peg command runs on another thread. Returns false before any solve began.
bool config_read_peg_poll(Config *config, PegPollSnapshot *snapshot);
// Copies the draw outcomes the running or last pre-endgame solve kept, each
// play's (none when it kept none). The caller frees them with
// peg_cand_outcomes_destroy_array.
void config_copy_peg_outcomes(Config *config, PegCandOutcomes **outcomes,
                              int *count);
AutoplayResults *config_get_autoplay_results(const Config *config);
const char *config_get_settings_filename(const Config *config);
const char *config_get_current_exec_name(const Config *config);
// The opening book's record the last sim showed in place of simulating
// (-obook), or NULL when it simulated.
const OpeningBookRecord *config_get_opening_book_record(const Config *config);
// Whether a wordmap can be built for the lexicon (one can't for a letter
// distribution with more letters than a wordmap's rack bits hold).
bool config_lexicon_supports_wordmap(const char *lexicon);
int config_get_num_threads(const Config *config);
int config_get_print_interval(const Config *config);
Equity config_get_inference_temperature(const Config *config);
Equity config_get_p1_inference_temperature(const Config *config);
Equity config_get_p2_inference_temperature(const Config *config);
Equity config_get_eq_margin_inference(const Config *config);
Equity config_get_p1_eq_margin_inference(const Config *config);
Equity config_get_p2_eq_margin_inference(const Config *config);

// Entity creators
Game *config_game_create(const Config *config);

// Impl
void config_infer(const Config *config, bool use_game_history, int target_index,
                  Equity target_score, int target_num_exch,
                  Rack *target_played_tiles, Rack *target_known_rack,
                  Rack *nontarget_known_rack,
                  bool use_inference_cutoff_optimization,
                  InferenceResults *results, ErrorStack *error_stack);
// Fills the arguments with which config_autoplay runs autoplay, but for
// game_args, which the caller points to somewhere first, and
// pat_gen_output_name.
void config_fill_autoplay_args(const Config *config,
                               AutoplayArgs *autoplay_args,
                               autoplay_t autoplay_type,
                               const char *num_games_or_min_rack_targets,
                               int games_before_force_draw_start,
                               const char *const *forced_racks,
                               int num_forced_racks);
void config_autoplay(const Config *config, AutoplayResults *autoplay_results,
                     autoplay_t autoplay_type,
                     const char *num_games_or_min_rack_targets,
                     int games_before_force_draw_start,
                     const char *const *forced_racks, int num_forced_racks,
                     const char *pat_gen_output_name, ErrorStack *error_stack);
// The SimArgs autoplay gives player `player_index`'s sims: its LAMC, RLAMC
// and rollout finish, and its per-play minimum and time limit after RLAMC's
// own defaults (config_set_sim_args_rlamc). Exposed for testing.
void config_fill_autoplay_player_sim_args(const Config *config,
                                          int player_index, SimArgs *sim_args);
void config_fill_sim_args(const Config *config, Rack *known_opp_rack,
                          Rack *target_played_tiles,
                          Rack *nontarget_known_tiles,
                          Rack *target_known_inference_tiles,
                          SimArgs *sim_args);
void config_simulate(Config *config, SimCtx **sim_ctx, Rack *known_opp_rack,
                     SimResults *sim_results, int *arm_avoid_prune,
                     int num_arm_avoid_prune, ErrorStack *error_stack);
void config_convert(const Config *config, ConversionResults *results,
                    ErrorStack *error_stack);
void config_parse_gcg(Config *config, const char *gcg_filename,
                      GameHistory *game_history, ErrorStack *error_stack);
// Commit notation directly, without interpreting tokens as configuration flags.
// exchange_rack optionally supplies the actual post-exchange rack for pass-out.
// Caller owns the returned warning string. Does not autosave.
char *config_commit_move(Config *config, const char *move_text,
                         const Rack *exchange_rack, ErrorStack *error_stack);
// Unloads a board layout that isn't the default one, whose file may have
// changed: the default takes its place, and everything found on it is dropped.
void config_forget_board_layout(Config *config, ErrorStack *error_stack);
void config_parse_gcg_string(Config *config, const char *gcg_string,
                             GameHistory *game_history,
                             ErrorStack *error_stack);
// Settings
// Every setting, as a set command that restores them.
void config_add_settings_to_string_builder(const Config *config,
                                           StringBuilder *sb);
// Only the settings a settings file keeps: those that hold for a whole game,
// such as the lexica, the letter distribution and the display settings, and
// not those a command tunes, such as plies and endgame plies.
void config_add_saved_settings_to_string_builder(const Config *config,
                                                 StringBuilder *sb);
// Whether `cmd` sets savesettings to false. It is only parsed, not applied,
// so a malformed `cmd` is reported when it is run, not here.
bool config_command_turns_off_save_settings(Config *config, const char *cmd);
// Writes config's saved settings (see
// config_add_saved_settings_to_string_builder) to
// config_get_settings_filename(config) (settings.txt by default), the same
// file the REPL loop keeps in sync after every command. No-op if
// config_get_save_settings(config) is false.
void save_config_settings(const Config *config, ErrorStack *error_stack);
// Loads the contents of a saved settings file. Each setting is loaded on its
// own, except the letter distribution, lexica, leaves, PAT weights and
// pre-endgame adjustments, which are loaded together after a trial in a
// scratch config, so a value that fails to load loses only itself (or its
// lexicon group) and leaves the rest applied. A setting the file does not
// keep, or whose default changed after the file's -fileversion, is dropped.
// Each unknown setting, line that is not a set command, and setting that
// failed to load is dropped and described in `warnings`.
void config_load_settings(Config *config, const char *settings_string,
                          StringList *warnings);
// The Config contribute's tasks run in, sharing the caller's thread control
// and never saving settings, so the caller's session and settings file are
// left as they were; and its destruction, which leaves the thread control to
// the caller.
Config *config_create_for_contribute(Config *parent, ErrorStack *error_stack);
void config_destroy_for_contribute(Config *task_config);

// Has the contribute command tell `watch` (NULL for no one) what it is doing,
// and read `settings_path` when it names no settings file: a path in a command
// line can't hold spaces. Both stay the caller's, to outlive the command.
void config_set_contribute_run(Config *config, TaskWatch *watch,
                               const char *settings_path);

struct ContributeState;
// Runs one claimed contribute task of `job_type` in `task_config` (see
// config_create_for_contribute) on `threads` threads. Returns false, running
// nothing, for a job type this build does not know. Otherwise *result_json is
// the result the caller submits and frees -- NULL, with the reason on
// error_stack, if the task failed -- and *movegens the move generations it
// made on every thread (gen_get_movegen_count), simulations, inferences and
// endgame and pre-endgame solves included. `state` supplies the derived files
// the claim pins, and may be NULL for a task that asks for none. Exposed for
// tests.
bool config_contribute_execute(Config *task_config, const char *job_type,
                               const JsonValue *request, int threads,
                               struct ContributeState *state,
                               char **result_json, uint64_t *movegens,
                               ErrorStack *error_stack);

#endif
