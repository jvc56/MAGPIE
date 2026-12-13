#ifndef ANALYZE_H
#define ANALYZE_H

#include "../ent/game_history.h"
#include "../ent/rlamc_args.h"
#include "../ent/sim_args.h"
#include "../impl/endgame.h"
#include "../impl/peg.h"
#include "../util/io_util.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct AnalyzeCtx AnalyzeCtx;

// All inputs required by analyze_game. Config.c is responsible for filling
// each field before calling analyze_game; analyze_with_sim,
// analyze_with_endgame, and analyze_with_peg set the remaining per-turn
// fields (game, move_list, known_opp_rack) on sim_args, endgame_args, and
// peg_args before forwarding to simulate, endgame_solve, and peg_solve.
//
// sim_args.num_plies == 0 selects static analysis (move generation only,
// no simulation or endgame solving). Otherwise, peg is selected when the
// mover has a full rack and the tiles still unseen to them (the bag plus
// the opponent's true rack) total RACK_SIZE + PEG_MIN_BAG ..
// RACK_SIZE + PEG_MAX_BAG (matching peg_solve's own bag_size formula in
// peg.c); sim is selected when the physical bag is nonempty; endgame
// otherwise (empty bag).
// The sim settings RLAMC changes (see config_set_sim_args_rlamc in config.c):
// its own args, and the defaults it gives the LAMC search, the per-play
// minimum and the time limit where the user set none.
typedef struct AnalyzeSimSettings {
  RlamcArgs rlamc_args;
  int lamc_max_evaluated;
  int lamc_max_rounds;
  uint64_t sample_minimum;
  double time_limit_seconds;
} AnalyzeSimSettings;

typedef struct AnalyzeArgs {
  GameHistory *game_history;
  bool analyze_players[2]; // true = analyze that player; pre-resolved by caller
  const char *report_path; // output file path

  SimArgs sim_args;
  EndgameArgs endgame_args;
  PegArgs peg_args;

  bool human_readable;
  bool show_mistakes;
  int max_num_display_plays;
  // The largest bag solved with PEG, PEG_MIN_BAG..PEG_MAX_BAG; larger bags are
  // simulated, and 0 simulates every pre-endgame turn.
  int peg_max_bag;
  // Endgame turns are solved with a full window (exact spreads); otherwise
  // first-win, which proves only each play's result.
  bool endgame_spread;
  // Sim turns with this many tiles or fewer in the bag simulate with
  // rlamc_sim; larger bags with rlamc_off_sim (sim_args as filled). 0 keeps
  // every turn on rlamc_off_sim. With -rlamc on, both are RLAMC's.
  int rlamc_max_bag;
  AnalyzeSimSettings rlamc_sim;
  AnalyzeSimSettings rlamc_off_sim;
  const char *config_settings_str; // non-owning; set by caller, freed by caller
} AnalyzeArgs;

AnalyzeCtx *analyze_ctx_create(void);
void analyze_ctx_destroy(AnalyzeCtx *ctx);

// Analyzes all scorable turns in game_history. Creates *analyze_ctx if NULL
// on entry; the caller is responsible for calling analyze_ctx_destroy after
// this returns. Reusing the same ctx across multiple calls (directory mode)
// preserves internal allocations for efficiency.
void analyze_game(AnalyzeArgs *analyze_args, AnalyzeCtx **analyze_ctx,
                  ErrorStack *error_stack);

#endif
