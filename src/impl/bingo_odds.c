#include "bingo_odds.h"

#include "../def/board_defs.h"
#include "../def/game_history_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/rack_defs.h"
#include "../ent/board.h"
#include "../ent/game.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/rack.h"
#include "../ent/xoshiro.h"
#include "../util/io_util.h"
#include "census_play_scores.h"
#include "move_gen_threats.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
  // The census numbers lanes dir * BOARD_DIM + row, one bit each in a mask.
  BINGO_ODDS_NUM_LANES = BOARD_DIM * 2,
  // The seed of the draw of racks when there are too many to list, fixed so
  // that a position always gets the same estimate.
  BINGO_ODDS_SAMPLE_SEED = 20261218,
};

static_assert(BINGO_ODDS_NUM_LANES <= 64, "a lane mask holds every lane");

struct BingoOdds {
  int ld_size;
  // The tiles the player on turn cannot see, by letter.
  uint8_t unseen[MAX_ALPHABET_SIZE];
  // The distinct racks the opponent can hold, and the ways to draw each; or
  // a sample of racks drawn evenly, each of weight 1.
  int num_racks;
  uint8_t racks[BINGO_ODDS_MAX_RACKS][MAX_ALPHABET_SIZE];
  double weights[BINGO_ODDS_MAX_RACKS];
  double total_weight;
  // By lane of the prepared board, the racks that can bingo there.
  uint64_t lane_racks[BINGO_ODDS_NUM_LANES];
  // The lanes whose mask is not empty.
  uint64_t bingo_lanes;
  double base;
  XoshiroPRNG *prng;
};

// What the census's recorder fills: by lane, or all in one mask.
typedef struct BingoOddsRecorder {
  const BingoOdds *odds;
  uint64_t *lane_racks;
  uint64_t racks;
} BingoOddsRecorder;

BingoOdds *bingo_odds_create(void) {
  BingoOdds *odds = calloc_or_die(1, sizeof(BingoOdds));
  odds->prng = prng_create(BINGO_ODDS_SAMPLE_SEED);
  return odds;
}

void bingo_odds_destroy(BingoOdds *odds) {
  if (odds == NULL) {
    return;
  }
  prng_destroy(odds->prng);
  free(odds);
}

static double bingo_odds_choose(const int total, const int chosen) {
  double value = 1.0;
  for (int idx = 0; idx < chosen; idx++) {
    value = value * (total - idx) / (idx + 1);
  }
  return value;
}

// Lists every distinct rack of RACK_SIZE tiles from the unseen tiles, from
// letter ml on, with rack holding the tiles chosen so far. Returns false once
// there are more than BINGO_ODDS_MAX_RACKS.
static bool bingo_odds_list_racks(BingoOdds *odds, uint8_t *rack, const int ml,
                                  const int tiles_left, const double weight) {
  if (tiles_left == 0) {
    if (odds->num_racks == BINGO_ODDS_MAX_RACKS) {
      return false;
    }
    memcpy(odds->racks[odds->num_racks], rack, sizeof(odds->racks[0]));
    odds->weights[odds->num_racks] = weight;
    odds->num_racks++;
    return true;
  }
  if (ml >= odds->ld_size) {
    return true;
  }
  const int available = odds->unseen[ml];
  const int most = available < tiles_left ? available : tiles_left;
  for (int count = most; count >= 0; count--) {
    rack[ml] = (uint8_t)count;
    if (!bingo_odds_list_racks(odds, rack, ml + 1, tiles_left - count,
                               weight * bingo_odds_choose(available, count))) {
      rack[ml] = 0;
      return false;
    }
  }
  rack[ml] = 0;
  return true;
}

// Fills the racks with BINGO_ODDS_MAX_RACKS racks drawn evenly from the
// unseen tiles, unseen_total of them, each of weight 1.
static void bingo_odds_sample_racks(BingoOdds *odds, const int unseen_total) {
  prng_seed(odds->prng, BINGO_ODDS_SAMPLE_SEED);
  for (int rack_idx = 0; rack_idx < BINGO_ODDS_MAX_RACKS; rack_idx++) {
    uint8_t left[MAX_ALPHABET_SIZE];
    memcpy(left, odds->unseen, sizeof(left));
    uint8_t *rack = odds->racks[rack_idx];
    memset(rack, 0, sizeof(odds->racks[0]));
    int tiles_left = unseen_total;
    for (int draw_idx = 0; draw_idx < RACK_SIZE; draw_idx++) {
      int pick = (int)prng_get_random_number(odds->prng, (uint64_t)tiles_left);
      int ml = 0;
      while (pick >= left[ml]) {
        pick -= left[ml];
        ml++;
      }
      left[ml]--;
      rack[ml]++;
      tiles_left--;
    }
    odds->weights[rack_idx] = 1.0;
  }
  odds->num_racks = BINGO_ODDS_MAX_RACKS;
  odds->total_weight = BINGO_ODDS_MAX_RACKS;
}

// The racks that hold the tiles of a bingo whose letters, unblanked, are
// letters: those with enough blanks for the letters they lack.
static uint64_t bingo_odds_racks_for(const BingoOdds *odds,
                                     const uint8_t *letters) {
  uint64_t racks = 0;
  for (int rack_idx = 0; rack_idx < odds->num_racks; rack_idx++) {
    const uint8_t *rack = odds->racks[rack_idx];
    int lacking = 0;
    for (int ml = 0; ml < odds->ld_size; ml++) {
      if (ml != BLANK_MACHINE_LETTER && letters[ml] > rack[ml]) {
        lacking += letters[ml] - rack[ml];
      }
    }
    if (lacking <= rack[BLANK_MACHINE_LETTER]) {
      racks |= (uint64_t)1 << rack_idx;
    }
  }
  return racks;
}

static void bingo_odds_record(const CensusPlay *play, void *context) {
  if (play->tiles_played != RACK_SIZE) {
    return;
  }
  BingoOddsRecorder *recorder = context;
  uint8_t letters[MAX_ALPHABET_SIZE];
  memset(letters, 0, sizeof(letters));
  for (int tile_idx = 0; tile_idx < play->tiles_played; tile_idx++) {
    letters[play->tiles[tile_idx].ml]++;
  }
  const uint64_t racks = bingo_odds_racks_for(recorder->odds, letters);
  if (recorder->lane_racks != NULL) {
    recorder->lane_racks[play->dir * BOARD_DIM + play->lane_index] |= racks;
  } else {
    recorder->racks |= racks;
  }
}

static double bingo_odds_probability(const BingoOdds *odds,
                                     const uint64_t racks) {
  double weight = 0.0;
  for (int rack_idx = 0; rack_idx < odds->num_racks; rack_idx++) {
    if ((racks >> rack_idx) & 1) {
      weight += odds->weights[rack_idx];
    }
  }
  return weight / odds->total_weight;
}

// The racks that can bingo in the prepared board's lanes outside changed.
static uint64_t bingo_odds_kept_racks(const BingoOdds *odds,
                                      const uint64_t changed) {
  uint64_t racks = 0;
  const uint64_t kept = odds->bingo_lanes & ~changed;
  for (int lane = 0; lane < BINGO_ODDS_NUM_LANES; lane++) {
    if ((kept >> lane) & 1) {
      racks |= odds->lane_racks[lane];
    }
  }
  return racks;
}

bool bingo_odds_prepare(BingoOdds *odds, const Game *game) {
  odds->ld_size = ld_get_size(game_get_ld(game));
  Rack *unseen = rack_create(odds->ld_size);
  threats_get_unseen_tiles(game, unseen);
  memset(odds->unseen, 0, sizeof(odds->unseen));
  int unseen_total = 0;
  for (int ml = 0; ml < odds->ld_size; ml++) {
    odds->unseen[ml] = (uint8_t)rack_get_letter(unseen, ml);
    unseen_total += odds->unseen[ml];
  }
  rack_destroy(unseen);
  odds->num_racks = 0;
  if (unseen_total < RACK_SIZE) {
    return false;
  }
  uint8_t rack[MAX_ALPHABET_SIZE];
  memset(rack, 0, sizeof(rack));
  if (bingo_odds_list_racks(odds, rack, 0, RACK_SIZE, 1.0)) {
    odds->total_weight = bingo_odds_choose(unseen_total, RACK_SIZE);
  } else {
    bingo_odds_sample_racks(odds, unseen_total);
  }
  memset(odds->lane_racks, 0, sizeof(odds->lane_racks));
  BingoOddsRecorder recorder = {
      .odds = odds, .lane_racks = odds->lane_racks, .racks = 0};
  census_play_scores_search(game, 1 - game_get_player_on_turn_index(game),
                            odds->unseen, bingo_odds_record, &recorder);
  odds->bingo_lanes = 0;
  for (int lane = 0; lane < BINGO_ODDS_NUM_LANES; lane++) {
    if (odds->lane_racks[lane] != 0) {
      odds->bingo_lanes |= (uint64_t)1 << lane;
    }
  }
  odds->base = bingo_odds_probability(odds, bingo_odds_kept_racks(odds, 0));
  return true;
}

double bingo_odds_base(const BingoOdds *odds) { return odds->base; }

// Marks the lane of the first empty square past the run of tiles through
// row, col in the direction row_step, col_step, a tile being on board or
// among placed.
static uint64_t bingo_odds_run_end_lane(const Board *board,
                                        const bool placed[BOARD_DIM][BOARD_DIM],
                                        int row, int col, const int row_step,
                                        const int col_step) {
  while (row >= 0 && row < BOARD_DIM && col >= 0 && col < BOARD_DIM &&
         (placed[row][col] || !board_is_empty(board, row, col))) {
    row += row_step;
    col += col_step;
  }
  if (row < 0 || row >= BOARD_DIM || col < 0 || col >= BOARD_DIM) {
    return 0;
  }
  // A square past a run along a column changes the cross-set its row's
  // plays use, and one past a run along a row, its column's.
  if (col_step == 0) {
    return (uint64_t)1 << (BOARD_HORIZONTAL_DIRECTION * BOARD_DIM + row);
  }
  return (uint64_t)1 << (BOARD_VERTICAL_DIRECTION * BOARD_DIM + col);
}

uint64_t bingo_odds_changed_lanes(const Board *board, const Move *play) {
  if (move_get_type(play) != GAME_EVENT_TILE_PLACEMENT_MOVE) {
    return 0;
  }
  bool placed[BOARD_DIM][BOARD_DIM];
  memset(placed, 0, sizeof(placed));
  const bool vertical = board_is_dir_vertical(move_get_dir(play));
  const int row_start = move_get_row_start(play);
  const int col_start = move_get_col_start(play);
  const int tiles_length = move_get_tiles_length(play);
  for (int tile_idx = 0; tile_idx < tiles_length; tile_idx++) {
    if (move_get_tile(play, tile_idx) != PLAYED_THROUGH_MARKER) {
      placed[row_start + (vertical ? tile_idx : 0)]
            [col_start + (vertical ? 0 : tile_idx)] = true;
    }
  }
  uint64_t changed = 0;
  for (int tile_idx = 0; tile_idx < tiles_length; tile_idx++) {
    if (move_get_tile(play, tile_idx) == PLAYED_THROUGH_MARKER) {
      continue;
    }
    const int row = row_start + (vertical ? tile_idx : 0);
    const int col = col_start + (vertical ? 0 : tile_idx);
    changed |= (uint64_t)1 << (BOARD_HORIZONTAL_DIRECTION * BOARD_DIM + row);
    changed |= (uint64_t)1 << (BOARD_VERTICAL_DIRECTION * BOARD_DIM + col);
    changed |= bingo_odds_run_end_lane(board, placed, row, col, -1, 0);
    changed |= bingo_odds_run_end_lane(board, placed, row, col, 1, 0);
    changed |= bingo_odds_run_end_lane(board, placed, row, col, 0, -1);
    changed |= bingo_odds_run_end_lane(board, placed, row, col, 0, 1);
  }
  return changed;
}

double bingo_odds_lower_bound(const BingoOdds *odds, const uint64_t changed) {
  return bingo_odds_probability(odds, bingo_odds_kept_racks(odds, changed));
}

double bingo_odds_after_play(const BingoOdds *odds, const Game *after,
                             const uint64_t changed) {
  BingoOddsRecorder recorder = {.odds = odds, .lane_racks = NULL, .racks = 0};
  if (changed != 0) {
    census_play_scores_search_lanes(after, game_get_player_on_turn_index(after),
                                    odds->unseen, bingo_odds_record, &recorder,
                                    changed);
  }
  return bingo_odds_probability(odds, bingo_odds_kept_racks(odds, changed) |
                                          recorder.racks);
}
