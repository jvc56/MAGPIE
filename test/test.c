#include "../src/compat/cterm.h"
#include "../src/def/board_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/impl/exec.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "alias_method_test.h"
#include "alphabet_test.h"
#include "analyze_test.h"
#include "autoplay_solvers_test.h"
#include "autoplay_test.h"
#include "bag_test.h"
#include "bai_sched_test.h"
#include "bai_test.h"
#include "bai_utility_test.h"
#include "belief_sim_test.h"
#include "benchmark_endgame_test.h"
#include "benchmark_peg_test.h"
#include "best_small_test.h"
#include "big_build_test.h"
#include "big_wmp_test.h"
#include "bingo_odds_test.h"
#include "bit_rack_test.h"
#include "board_layout_default_test.h"
#include "board_layout_files_test.h"
#include "board_layout_super_test.h"
#include "board_test.h"
#include "browser_game_test.h"
#include "builder_hash_test.h"
#include "census_rollout_test.h"
#include "census_test.h"
#include "cgp_test.h"
#include "checkpoint_test.h"
#include "cmd_api_test.h"
#include "command_test.h"
#include "compat_test.h"
#include "config_test.h"
#include "contribute_players_test.h"
#include "contribute_tables_test.h"
#include "contribute_test.h"
#include "convert_test.h"
#include "create_data_test.h"
#include "cross_set_test.h"
#include "cube_match_strategy_test.h"
#include "cube_player_test.h"
#include "cube_replay_test.h"
#include "cube_test.h"
#include "data_fetch_test.h"
#include "dawg_packed_test.h"
#include "dictionary_word_test.h"
#include "embedding_lifecycle_test.h"
#include "endgame_rack_test.h"
#include "endgame_test.h"
#include "engine_dispatch_test.h"
#include "equity_adjustment_test.h"
#include "equity_test.h"
#include "game_test.h"
#include "gameplay_test.h"
#include "gcg_scores_test.h"
#include "gcg_test.h"
#include "gcg_unknown_tiles_test.h"
#include "gzip_reader_test.h"
#include "heat_map_test.h"
#include "history_replay_test.h"
#include "infer_bench_test.h"
#include "infer_cmp_test.h"
#include "infer_cube_bench_test.h"
#include "infer_cube_test.h"
#include "infer_match_test.h"
#include "infer_test.h"
#include "inference_temperatures_test.h"
#include "klv_test.h"
#include "kwg_alpha_test.h"
#include "kwg_maker_test.h"
#include "lamc_test.h"
#include "leave_map_test.h"
#include "leaves_test.h"
#include "letter_distribution_test.h"
#include "load_gcg_test.h"
#include "math_util_test.h"
#include "move_gen_test.h"
#include "move_test.h"
#include "movegen_budget_test.h"
#include "opening_book_test.h"
#include "pass_inference_test.h"
#include "pat_eval_test.h"
#include "pat_features_test.h"
#include "pat_file_test.h"
#include "pat_lexicon_test.h"
#include "pat_opening_sim_test.h"
#include "pat_test.h"
#include "pat_utility_test.h"
#include "path_move_lists_test.h"
#include "peg_adjust_test.h"
#include "peg_cascade_bench_test.h"
#include "peg_embedding_test.h"
#include "peg_fit_test.h"
#include "peg_nest_cutoff_test.h"
#include "peg_oracle_test.h"
#include "peg_pess_test.h"
#include "peg_poll_test.h"
#include "peg_pool_test.h"
#include "peg_speed_bench_test.h"
#include "peg_test.h"
#include "peg_validate_test.h"
#include "peg_weights_test.h"
#include "play_chooser_oracle_test.h"
#include "play_chooser_test.h"
#include "play_dominance_test.h"
#include "players_data_test.h"
#include "pool_leaves_bench_test.h"
#include "pool_leaves_equivalence_test.h"
#include "pool_shift_test.h"
#include "rack_list_test.h"
#include "rack_size_test.h"
#include "rack_test.h"
#include "rack_value_table_test.h"
#include "random_variable_test.h"
#include "rlamc_test.h"
#include "rollout_wmp_test.h"
#include "scoreless_challenge_test.h"
#include "shadow_test.h"
#include "sim_benchmark_test.h"
#include "sim_det_sweep_test.h"
#include "sim_prune_test.h"
#include "sim_quality_test.h"
#include "sim_regret_test.h"
#include "sim_test.h"
#include "stable_sort_test.h"
#include "stats_test.h"
#include "string_util_test.h"
#include "table_bench_test.h"
#include "task_watch_test.h"
#include "threats_test.h"
#include "transposition_table_test.h"
#include "validated_move_test.h"
#include "win_pct_test.h"
#include "wmp_maker_test.h"
#include "wmp_move_gen_test.h"
#include "wmp_test.h"
#include "woadwage_test.h"
#include "word_lookup_test.h"
#include "word_map_embedding_test.h"
#include "word_prune_test.h"
#include "word_test.h"
#include "wordmap_movegen_test.h"
#include "xs_test.h"
#include "zobrist_test.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void (*TestFunc)(void);

typedef struct {
  const char *name;
  TestFunc func;
} TestEntry;

static TestEntry test_table[] = {
    {"xs", test_xs},
    {"xsinterop", test_xs_interop},
    {"config", test_config},
    {"movebudget", test_movegen_budget},
    {"players", test_players_data},
    {"string", test_string_util},
    {"alpha", test_alphabet},
    {"ld", test_ld},
    {"l", test_leaves},
    {"leavemap", test_leave_map},
    {"openingbook", test_opening_book},
    {"rvt", test_rack_value_table},
    {"passinfer", test_pass_inference},
    {"kwg", test_kwg_alpha},
    {"bag", test_bag},
    {"rack", test_rack},
    {"bitrack", test_bit_rack},
    {"racksize", test_rack_size},
    {"board", test_board},
    {"layout", test_board_layout_default},
    {"cs", test_cross_set},
    {"move", test_move},
    {"game", test_game},
    {"vm", test_validated_move},
    {"shadow", test_shadow},
    {"movegen", test_move_gen},
    {"threats", test_threats},
    {"bestsmall", test_best_small},
    {"endgamesharelexica", test_endgame_solves_share_lexica},
    {"eq", test_equity},
    {"eqadj", test_equity_adjustments},
    {"pegadjust", test_peg_adjust},
    {"poolshift", test_pool_shift},
    {"layoutfiles", test_board_layout_files},
    {"poolleavesequiv", test_pool_leaves_equivalence},
    {"gameplay", test_gameplay},
    {"stats", test_stats},
    {"infer", test_infer},
    {"infbenchmetrics", test_infer_bench_metrics},
    {"rv", test_random_variable},
    {"am", test_alias_method},
    {"hm", test_heat_map},
    {"sim", test_sim},
    {"math", test_math_util},
    {"stablesort", test_stable_sort},
    {"compat", test_compat},
    {"gzipreader", test_gzip_reader},
    {"datafetch", test_data_fetch},
    {"bai", test_bai},
    {"dominance", test_play_dominance},
    {"lamc", test_lamc},
    {"rlamc", test_rlamc},
    {"baiutil", test_bai_utility},
    {"command", test_command},
    {"embedding", test_embedding_lifecycle},
    {"fileproxy", test_fileproxy_cache},
    {"historyreplay", test_history_replay},
    {"scorelesschallenge", test_scoreless_challenge},
    {"peg_embedding", test_peg_embedding},
    {"wordmapapi", test_word_map_embedding},
    {"cmdapi", test_cmd_api},
    {"browsergame", test_browser_game},
    {"enginedispatch", test_engine_dispatch},
    {"gcg", test_gcg},
    {"gcgunknown", test_gcg_unknown_tiles},
    {"cube", test_cube},
    {"cubematch", test_cube_match_strategy},
    {"cubeplayer", test_cube_player},
    {"cubereplay", test_cube_replay},
    {"infercube", test_infer_cube},
    {"gcgscores", test_gcg_scores},
    {"analyze", test_analyze},
    {"autoplay", test_autoplay},
    {"apsolvers", test_autoplay_solvers},
    {"contribute", test_contribute},
    {"taskwatch", test_task_watch},
    {"contributeplayers", test_contribute_players},
    {"words", test_words},
    {"wordlookup", test_word_lookup},
    {"woadwage", test_woadwage},
    {"wordprune", test_word_prune},
    {"rolloutwmp", test_rollout_wmp},
    {"dictionaryword", test_dictionary_word},
    {"kwgmaker", test_kwg_maker},
    {"cgp", test_cgp},
    {"census", test_census},
    {"bingoodds", test_bingo_odds},
    {"censusrollout", test_census_rollout},
    {"rl", test_rack_list},
    {"rlfr", test_rack_list_forced_racks},
    {"ch", test_checkpoint},
    {"klv", test_klv},
    {"cv", test_convert},
    {"builderhash", test_builder_hash},
    {"cd", test_create_data},
    {"wmp", test_wmp},
    {"bigwmp", test_big_wmp},
    {"bigbuild", test_big_build},
    {"wordmapmovegen", test_wordmap_movegen},
    {"wmpmaker", test_wmp_maker},
    {"wmg", test_wmp_move_gen},
    {"winpct", test_win_pct},
    {"pat", test_pat},
    {"patwmp", test_pat_wmp_parity},
    {"patfile", test_pat_file},
    {"patlexicon", test_pat_lexicon},
    {"patutility", test_pat_utility},
    {"patfeatures", test_pat_features},
    {"pateval", test_pat_eval},
    {"winpctcoverage", test_win_pct_coverage},
    {"winpctstate", test_win_pct_state},
    {"winpctrecord", test_win_pct_record},
    {"endgame", test_endgame},
    {"endgamerack", test_endgame_rack},
    {"endgamepause", test_endgame_pause},
    {"endgameoutplay", test_endgame_outplay_zobrist_overflow},
    {"endgamefirstwin", test_endgame_first_win_sign},
    {"endgamefirstwinprobe", test_endgame_first_win_probe},
    {"eldar_v", test_eldar_v_stick},
    {"zobrist", test_zobrist},
    {"tt", test_transposition_table},
    {"load", test_load_gcg},
    {"pegpool", test_peg_pool},
    {"pegnestcutoff", test_peg_nest_cutoff},
    {"peg", test_peg},
    {"pegweights", test_peg_weights},
    {"pegpessdraw", test_peg_pessfull_draw_regression},
    {"pegtopkall", test_peg_pegtopk_all},
    {"pegfit", test_peg_fit},
    {"inftemps", test_inference_temperatures},
    {"playchooser", test_play_chooser},
    {NULL, NULL} // Sentinel value to mark end of array
};

// Tests that only run when explicitly requested (not included in run_all)
static TestEntry on_demand_test_table[] = {
    {"beliefrecord", test_belief_sim_record},
    {"xsdata", test_xs_data},
    {"pathmovelists", test_path_move_lists},
    {"egincremental", test_incremental_movegen_identical},
    {"pegcascade", test_peg_cascade_bench},
    {"pegvalidate", test_peg_validate},
    {"egdepth", test_endgame_depth_bench},
    {"pegspeedbench1", test_peg_speed_bench_1},
    {"pegspeedbench2", test_peg_speed_bench_2},
    {"peginterrupt", test_peg_interrupted_candidate_outcomes},
    {"pegresume", test_peg_resumed_solve_chooses_the_same},
    {"pegstatus", test_peg_status_output},
    {"playchooserfixed", test_play_chooser_fixed_short_budget},
    {"analyze_sim", test_analyze_sim},
    {"simdetigp", test_autoplay_sim_determinism_igp},
    {"simdetsweep", test_sim_determinism_sweep},
    {"ap_default", test_autoplay_default},
    {"ap_wmp", test_autoplay_wmp_correctness},
    {"ap_rest", test_autoplay_remaining},
    {"ap_pent", test_autoplay_pentanomial},
    {"endgame_wasm", test_endgame_wasm},
    {"endgameracklong", test_endgame_rack_long},
    {"endgameinject", test_endgame_dynamic_worker_injection},
    {"egttpvbound", test_endgame_tt_pv_bound_repeat},
    {"egpassdepth", test_endgame_pass_transposition_depth},
    {"viamover", test_via_mover_must_bingo_every_depth},
    {"viaopp", test_via_opp_must_block_every_depth},
    {"viastress", test_via_interrupted_reasonable_under_time_pressure},
    {"infercmp", test_infer_cmp},
    {"infbench", test_infer_bench},
    {"infcubebench", test_infer_cube_bench},
    {"censusrolloutbench", test_census_rollout_bench},
    {"rlamccr", test_rlamc_cr},
    {"rlamcpeg", test_rlamc_peg_values},
    {"rlamcbench", test_rlamc_bench},
    {"rlamctrace", test_rlamc_trace},
    {"rlamcpool", test_rlamc_pool},
    {"rlamcd1", test_rlamc_d1},
    {"lamcautoplay", test_lamc_autoplay},
    {"genstuck", test_generate_stuck_cgps},
    {"gennonstuck", test_generate_nonstuck_cgps},
    {"gennonstuck2", test_generate_nonstuck_cgps2},
    {"genpegcgps", test_generate_peg_cgps},
    {"pegstage", test_peg_stage_stability},
    {"pegab", test_peg_strength_ab},
    {"genpegfresh", test_gen_peg_fresh},
    {"pegcurve", test_peg_strength_curve},
    {"benchfp", test_benchmark_forced_pass},
    {"benchns", test_benchmark_nonstuck},
    {"benchns3v3", test_benchmark_nonstuck_3v3},
    {"egspeedbench", test_endgame_speed_bench},
    {"egrootbench", test_endgame_root_bench},
    {"egplayout", test_endgame_playout_bench},
    {"egmove1", test_endgame_move1},
    {"multipv", test_multi_pv},
    {"kwgtailmerge", test_kwg_tail_merge},
    {"kwgtailreorder", test_kwg_tail_reorder},
    {"dawgpacked", test_dawg_packed},
    {"kwgmergebench", test_kwg_merge_build_bench},
    {"endgame_stream", test_endgame_progress_stream},
    {"kue", test_kue},
    {"monsterq", test_monster_q},
    {"simbench", test_sim_benchmark},
    {"baisched", test_bai_sched},
    {"simquality", test_sim_quality},
    {"simregretref", test_sim_regret_reference},
    {"simregret", test_sim_regret},
    {"simprunefreq", test_sim_prune_frequency},
    {"simpruneref", test_sim_prune_reference},
    {"simprune", test_sim_prune},
    {"pcbench", test_play_chooser_benchmark},
    {"pcoracle", test_play_chooser_oracle},
    {"tablebench", test_table_bench},
    {"contributetables", test_contribute_tables},
    // Pre-endgame (PEG) solver
    {"peg1pb", test_peg_1bag_pass_best},
    {"peg1onyx", test_peg_1bag_onyx},
    {"peg2axe", test_peg_2bag_axe},
    {"peg2acid", test_peg_2bag_acidotic},
    {"peg3pah", test_peg_3bag_pah},
    {"peg4pond", test_peg_4bag_pond},
    {"peg3pahpess", test_peg_3bag_pah_pessimistic},
    {"peg4pondpess", test_peg_4bag_pond_pessimistic},
    {"pegbench1", test_benchmark_peg_1},
    {"pegbench2", test_benchmark_peg_2},
    {"pegbench3", test_benchmark_peg_3},
    {"pegbench4", test_benchmark_peg_4},
    {"pegbfix", test_peg_bench_fixture},
    {"pegngap", test_peg_nested_gap},
    {"genpegmore", test_gen_peg_more},
    {"pegpoll", test_peg_poll},
    {"passpegoracle", test_pass_peg_oracle_eval_move},
    {NULL, NULL} // Sentinel value to mark end of array
};

void run_all(void) {
  for (int i = 0; test_table[i].name != NULL; ++i) {
    printf("Running test %s\n", test_table[i].name);
    test_table[i].func();
  }
}

void run_test(const char *subtest) {
  if (has_prefix("infmatch:", subtest)) {
    infer_match_run_spec(subtest + strlen("infmatch:"));
    return;
  }
  if (has_prefix("infcubebench:", subtest)) {
    infer_cube_bench_run_spec(subtest + strlen("infcubebench:"));
    return;
  }
  if (has_prefix("infbench:", subtest)) {
    infer_bench_run_spec(subtest + strlen("infbench:"));
    return;
  }
  if (has_prefix("xsdata:", subtest)) {
    test_xs_data_paths(subtest + strlen("xsdata:"));
    return;
  }
  for (int i = 0; test_table[i].name != NULL; ++i) {
    if (strcmp(subtest, test_table[i].name) == 0) {
      test_table[i].func();
      return;
    }
  }
  // Check on-demand tests (not run by run_all)
  for (int i = 0; on_demand_test_table[i].name != NULL; ++i) {
    if (strcmp(subtest, on_demand_test_table[i].name) == 0) {
      on_demand_test_table[i].func();
      return;
    }
  }
  if (has_prefix("pattablecheck:", subtest)) {
    pat_run_through_table_check(subtest + strlen("pattablecheck:"));
    return;
  }
  if (has_prefix("patopeningsim:", subtest)) {
    pat_opening_sim_run_spec(subtest + strlen("patopeningsim:"));
    return;
  }
  if (has_prefix("poolleavesbench:", subtest)) {
    pool_leaves_bench_run_spec(subtest + strlen("poolleavesbench:"));
    return;
  }
  if (has_prefix("poolleavesequiv:", subtest)) {
    pool_leaves_equivalence_run_spec(subtest + strlen("poolleavesequiv:"));
    return;
  }
  if (has_prefix("bigwmpbench:", subtest)) {
    test_big_wmp_bench(subtest + strlen("bigwmpbench:"));
    return;
  }
  if (has_prefix("endgamerack:", subtest)) {
    endgame_rack_run_spec(subtest + strlen("endgamerack:"));
    return;
  }
  if (has_prefix("egspeedbench:", subtest)) {
    endgame_speed_bench_run_spec(subtest + strlen("egspeedbench:"));
    return;
  }
  log_fatal("unrecognized test: %s\n", subtest);
}

// endgamerack is left out, as its brute force takes minutes with sanitizers. CI
// names it for the 21x21 release tests alone.
void run_all_super(void) {
  test_bit_rack();
  test_big_wmp();
  test_big_build();
  test_wordmap_movegen();
  test_board_layout_super();
  test_pat_rollout_default_classes();
  test_browser_game();
  test_census();
  test_census_rollout();
  test_scoreless_challenge();
}

// The shipped KLV and WMP files and the expected values in the standard
// suite assume DEFAULT_RACK_SIZE tiles, so other rack sizes run a reduced
// set. rack_size_test.c holds the tests written for this purpose: every
// expectation there is derived from RACK_SIZE (combination offsets, BitRack
// counts, EncodedRack round trips, LeaveMap indexing). bitrack, wmp and rvt
// are standard tests that happen to be rack-size-generic and pass at 2-8.
//
// The standard endgame tests are left out, as their positions hold racks of
// DEFAULT_RACK_SIZE; endgame_rack_test.c has those for any rack size. SmallMove
// encodes at most 7 tiles (jvc56/MAGPIE#661), so it solves only positions that
// endgame_supports_racks takes, and rack_size_test.c checks that the solvers
// refuse the others.
void run_all_rack_size(void) {
  test_rack_size();
  test_endgame_rack();
  test_bit_rack();
  test_wmp();
  test_rack_value_table();
}

int main(int argc, char *argv[]) {
  cterm_init();
  cterm_disable_error_dialogs();
  log_set_level(LOG_WARN);

  // These compare compile-time constants; at the default sizes both sides
  // are the same literal, which clang-tidy flags as redundant.
  // NOLINTNEXTLINE(misc-redundant-expression)
  const bool is_default_board = BOARD_DIM == DEFAULT_BOARD_DIM;
  // NOLINTNEXTLINE(misc-redundant-expression)
  const bool is_default_rack = RACK_SIZE == DEFAULT_RACK_SIZE;

  if (is_default_board && !is_default_rack) {
    // Named tests still run, so a single test can be debugged at any rack
    // size; the no-argument form runs the reduced rack-size-generic set.
    if (argc == 1) {
      run_all_rack_size();
    } else {
      for (int i = 1; i < argc; i++) {
        run_test(argv[i]);
      }
    }
  } else if (is_default_board) {
    if (argc == 1) {
      run_all();
    } else {
      for (int i = 1; i < argc; i++) {
        run_test(argv[i]);
      }
    }
  } else if (BOARD_DIM == DEFAULT_SUPER_BOARD_DIM) {
    // The super suite is the default; a parameterized on-demand test
    // (a "<name>:<spec>" argument, e.g. patopeningsim:CSW24:<pat>:300)
    // runs on this board instead, so the board-dependent tooling is
    // available under the 21x21 build.
    bool ran_on_demand = false;
    for (int i = 1; i < argc; i++) {
      if (strchr(argv[i], ':') != NULL) {
        run_test(argv[i]);
        ran_on_demand = true;
      }
    }
    if (!ran_on_demand) {
      if (argc > 1) {
        log_warn("Ignoring test arguments when testing default super board "
                 "dimensions of %d.",
                 DEFAULT_SUPER_BOARD_DIM);
      }
      run_all_super();
    }
  } else {
    log_fatal(
        "Testing with unsupported board dimension of %d. Only %d and %d are "
        "supported for testing.",
        BOARD_DIM, DEFAULT_BOARD_DIM, DEFAULT_SUPER_BOARD_DIM);
  }

  caches_destroy();
}
