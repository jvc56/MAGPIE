#include "topk_search.h"

#include "../def/equity_defs.h"
#include "../def/game_history_defs.h"
#include "../def/move_defs.h"
#include "../ent/bag.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/move_undo.h"
#include "../ent/player.h"
#include "../ent/rack.h"
#include "../util/io_util.h"
#include "gameplay.h"
#include "move_gen.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

enum {
  // Above every final spread and below EQUITY_MAX_VALUE, so that a window's
  // bounds negate safely.
  TOPK_SEARCH_INFINITY = EQUITY_MAX_VALUE - 1,
};

struct TopkSearch {
  int width;
  int depth;
  bool alpha_beta;
  // The best `width` moves of each searched ply, by ply, and the one move of
  // a greedy ply.
  MoveList *node_lists[TOPK_SEARCH_MAX_DEPTH];
  MoveList *best_list;
  // One record for each move on the board that is still to be taken back: the
  // searched plies' by ply, then a playout's in the order played.
  MoveUndo *undos;
  TopkSearchCounts counts;
};

TopkSearch *topk_search_create(int width, int depth, bool alpha_beta) {
  if (width < 1 || width > TOPK_SEARCH_MAX_WIDTH || depth < 0 ||
      depth > TOPK_SEARCH_MAX_DEPTH) {
    log_fatal("top-K search: width %d (1 to %d) or depth %d (0 to %d) out of "
              "range",
              width, (int)TOPK_SEARCH_MAX_WIDTH, depth,
              (int)TOPK_SEARCH_MAX_DEPTH);
  }
  TopkSearch *search = malloc_or_die(sizeof(TopkSearch));
  search->width = width;
  search->depth = depth;
  search->alpha_beta = alpha_beta;
  for (int ply = 0; ply < TOPK_SEARCH_MAX_DEPTH; ply++) {
    search->node_lists[ply] = ply < depth ? move_list_create(width) : NULL;
  }
  search->best_list = move_list_create(1);
  search->undos = malloc_or_die(
      sizeof(MoveUndo) * (size_t)(depth + TOPK_SEARCH_MAX_PLAYOUT_PLIES));
  search->counts = (TopkSearchCounts){0};
  return search;
}

void topk_search_destroy(TopkSearch *search) {
  if (search == NULL) {
    return;
  }
  for (int ply = 0; ply < TOPK_SEARCH_MAX_DEPTH; ply++) {
    move_list_destroy(search->node_lists[ply]);
  }
  move_list_destroy(search->best_list);
  free(search->undos);
  free(search);
}

int topk_search_get_width(const TopkSearch *search) { return search->width; }

int topk_search_get_depth(const TopkSearch *search) { return search->depth; }

const TopkSearchCounts *topk_search_get_counts(const TopkSearch *search) {
  return &search->counts;
}

static inline Equity topk_search_spread(const Game *game, int player_index) {
  return player_get_score(game_get_player(game, player_index)) -
         player_get_score(game_get_player(game, 1 - player_index));
}

// Plays move for the player on turn and records in undo what it changed. A
// play of the whole rack ends the game, so nothing reads the board after it:
// only its score, the going-out bonus and the end of the game are played.
static inline void topk_search_play(TopkSearch *search, Game *game,
                                    const Move *move, MoveUndo *undo) {
  const Rack *rack = player_get_rack(
      game_get_player(game, game_get_player_on_turn_index(game)));
  if (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE &&
      move_get_tiles_played(move) == (int)rack_get_total_letters(rack)) {
    play_move_endgame_outplay(move, game, undo);
  } else {
    play_move_incremental(move, game, undo);
  }
  search->counts.moves_played++;
}

// Both sides' best static moves from game to the end of the game, taken back
// again: the final spread for the player on turn. The first of them is copied
// to first_move when it is non-NULL. first_undo is the index of the first
// free undo record.
static Equity topk_search_playout(TopkSearch *search, Game *game,
                                  int first_undo, Move *first_move) {
  const int player_index = game_get_player_on_turn_index(game);
  int plies_played = 0;
  while (!game_over(game) && plies_played < TOPK_SEARCH_MAX_PLAYOUT_PLIES) {
    // The generation of the engine's greedy playouts, so that they and this
    // one play the same move, ties included.
    const Move *best_move = get_top_equity_move(game, search->best_list);
    search->counts.best_generations++;
    if (plies_played == 0 && first_move != NULL) {
      move_copy(first_move, best_move);
    }
    topk_search_play(search, game, best_move,
                     &search->undos[first_undo + plies_played]);
    plies_played++;
  }
  Equity spread = topk_search_spread(game, player_index);
  if (!game_over(game)) {
    // Never with RACK_SIZE 7 (see TOPK_SEARCH_MAX_PLAYOUT_PLIES). Valued as
    // the pre-endgame solver values a playout it stops: each side loses the
    // tiles it still holds.
    const LetterDistribution *ld = game_get_ld(game);
    spread -= rack_get_score(
        ld, player_get_rack(game_get_player(game, player_index)));
    spread += rack_get_score(
        ld, player_get_rack(game_get_player(game, 1 - player_index)));
  }
  for (int ply_idx = plies_played - 1; ply_idx >= 0; ply_idx--) {
    unplay_move_incremental(game, &search->undos[first_undo + ply_idx]);
  }
  search->counts.playouts++;
  return spread;
}

// The negamax value of game, `ply` plies below the root, for the player on
// turn. With alpha-beta the value is exact when it lies between alpha and
// beta, and otherwise a bound on the side of the window it fell out of.
static Equity topk_search_negamax(TopkSearch *search, Game *game, int ply,
                                  Equity alpha, Equity beta, Move *first_move) {
  if (ply >= search->depth || search->width == 1) {
    return topk_search_playout(search, game, ply, first_move);
  }
  MoveList *node_list = search->node_lists[ply];
  // The list keeps the best `width` moves by compare_moves, the order the
  // best-move generation ranks by, and the pass is always offered to it.
  const MoveGenArgs args = {.game = game,
                            .move_list = node_list,
                            .move_record_type = MOVE_RECORD_ALL,
                            .move_sort_type = MOVE_SORT_EQUITY,
                            .override_kwg = NULL,
                            .eq_margin_movegen = 0,
                            .target_equity = EQUITY_MAX_VALUE};
  generate_moves(&args);
  move_list_sort_moves(node_list);
  search->counts.node_generations++;
  const int player_index = game_get_player_on_turn_index(game);
  const int number_of_moves = move_list_get_count(node_list);
  assert(number_of_moves > 0);
  MoveUndo *undo = &search->undos[ply];
  Equity best_value = -TOPK_SEARCH_INFINITY;
  for (int move_idx = 0; move_idx < number_of_moves; move_idx++) {
    const Move *move = move_list_get_move(node_list, move_idx);
    topk_search_play(search, game, move, undo);
    Equity value;
    if (game_over(game)) {
      value = topk_search_spread(game, player_index);
    } else {
      value = -topk_search_negamax(search, game, ply + 1, -beta, -alpha, NULL);
    }
    unplay_move_incremental(game, undo);
    // Only a better value replaces the best, so equal values keep the move
    // that static equity ranks first.
    if (value > best_value) {
      best_value = value;
      if (first_move != NULL) {
        move_copy(first_move, move);
      }
    }
    if (search->alpha_beta && best_value > alpha) {
      alpha = best_value;
      if (alpha >= beta) {
        search->counts.cutoffs++;
        break;
      }
    }
  }
  return best_value;
}

Equity topk_search_value(TopkSearch *search, Game *game, Move *first_move) {
  assert(!game_over(game));
  assert(bag_get_letters(game_get_bag(game)) == 0);
  search->counts.searches++;
  return topk_search_negamax(search, game, 0, -TOPK_SEARCH_INFINITY,
                             TOPK_SEARCH_INFINITY, first_move);
}

bool topk_search_parse_settings(const char *text, int *width, int *depth) {
  if (text == NULL || text[0] == '\0') {
    return false;
  }
  char *width_end = NULL;
  const long parsed_width = strtol(text, &width_end, 10);
  char *depth_end = NULL;
  long parsed_depth = -1;
  if (width_end != text && *width_end == ',') {
    parsed_depth = strtol(width_end + 1, &depth_end, 10);
  }
  if (depth_end == NULL || depth_end == width_end + 1 || *depth_end != '\0' ||
      parsed_width < 1 || parsed_width > TOPK_SEARCH_MAX_WIDTH ||
      parsed_depth < 0 || parsed_depth > TOPK_SEARCH_MAX_DEPTH) {
    log_fatal("top-K search: cannot read '%s': expected K,D with K from 1 to "
              "%d and D from 0 to %d",
              text, (int)TOPK_SEARCH_MAX_WIDTH, (int)TOPK_SEARCH_MAX_DEPTH);
  }
  *width = (int)parsed_width;
  *depth = (int)parsed_depth;
  return true;
}
