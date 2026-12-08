#ifndef BINGO_SPLIT_H
#define BINGO_SPLIT_H

#include "../ent/rack_value_table.h"
#include "../util/io_util.h"
#include <stdbool.h>

// Research (lab/eqnet): leave values in two parts. A player's exact leave
// values (pool_shift.h) are those of a normal game. A second table of full
// racks' values, from a census where no play of the whole rack ever scores,
// gives each leave's value without bingos; the difference is what bingos add.
// A player set to blend values a leave as
//
//   no-bingo value + weight * (what bingos add, less the same for an empty
//                              leave)
//
// with the weight read from the board's bingo windows: 1 on an average
// board, so that the blend is then the normal value.
//
// MAGPIE_SPLIT_NOB names the second table. MAGPIE_SPLIT_LAG lists the player
// indices (0, 1 or 01) whose every leave takes the weight of the board before
// the move, and MAGPIE_SPLIT_POST those whose best few moves are then
// revalued with the weight of the board after each. MAGPIE_SPLIT_LAMBDA
// scales how far the weight moves from 1, MAGPIE_SPLIT_K and
// MAGPIE_SPLIT_WINDOW (points) set the moves revalued.

// Reads the settings and loads the table; call from one thread before play.
void bingo_split_init(const char *data_paths, ErrorStack *error_stack);
const RackValueTable *bingo_split_get_no_bingo_values(void);
bool bingo_split_player_lags(int player_index);
bool bingo_split_player_revalues(int player_index);
int bingo_split_get_top_k(void);
double bingo_split_get_window(void);
// The weight of a board whose lanes' bingo-window features total
// lane_totals (eqnet_rerank.h, the first window set).
double bingo_split_weight(const double *lane_totals);
// The same from the three totals it reads.
double bingo_split_weight_of(double playable_sevens, double playable_eights,
                             double playable_times_multiplier);

// The sensitivity form. MAGPIE_SPLIT_SENS names a pair of tables,
// <name>_sens_closed and <name>_sens_open (census_gen.c): the slope of each
// full rack's value in the board's openness, below and above an average
// board. A player listed in MAGPIE_SPLIT_LAG or MAGPIE_SPLIT_POST then adds
// to a leave's value, in place of the blend,
//
//   lambda * openness * (slope of the leave - slope of an empty leave)
//
// with the slopes read as exact leave values are.
const RackValueTable *bingo_split_get_slopes(bool open);
double bingo_split_get_lambda(void);
// A board's openness: the fitted worth of bingos less its trend in the bag.
double bingo_split_openness_of(double playable_sevens, double playable_eights,
                               double playable_times_multiplier,
                               int bag_tiles);

#endif
