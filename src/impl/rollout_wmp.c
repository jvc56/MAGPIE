#include "rollout_wmp.h"

#include "../def/game_defs.h"
#include "../def/game_history_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/players_data_defs.h"
#include "../def/rack_defs.h"
#include "../ent/bag.h"
#include "../ent/board.h"
#include "../ent/dictionary_word.h"
#include "../ent/game.h"
#include "../ent/kwg.h"
#include "../ent/move.h"
#include "../ent/player.h"
#include "../ent/rack.h"
#include "../ent/wmp.h"
#include "../ent/wmp_filter_view.h"
#include "../ent/words.h"
#include "word_prune.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Measured on CSW24 sims of two and five plies, the census on and off.
enum {
  // A view makes a sim's rollouts about 5% faster with 1 to 6 tiles in the
  // bag and 2% to 4% with 7 to 12, but only 1% with 13 to 20, as most words can
  // still be played, and no faster with more.
  ROLLOUT_WMP_MAX_BAG = 12,
  // Two unseen blanks play nearly any word, however late.
  ROLLOUT_WMP_MAX_UNSEEN_BLANKS = 1,
  // The shortest sim with a view, in generations a thread for each tile the
  // player on turn cannot see. Finding the words takes the longer the more of
  // them there are, and over twice as long with a blank among them, which
  // doubles this. Such a sim still ends 3% sooner on average, the view's cost
  // included, and in the worst position measured 1.4% later.
  ROLLOUT_WMP_MIN_GENERATIONS_PER_UNSEEN_TILE = 1000,
};

// The wordmap both players share, or NULL without one whose playable words are
// known for certain (see generate_possible_words_with_cross_checks).
static const WMP *rollout_wmp_get_shared(const Game *game) {
  if (game_get_variant(game) != GAME_VARIANT_CLASSIC ||
      !game_get_data_is_shared(game, PLAYERS_DATA_TYPE_KWG)) {
    return NULL;
  }
  const WMP *wmp = player_get_wmp(game_get_player(game, 0));
  return wmp == player_get_wmp(game_get_player(game, 1)) ? wmp : NULL;
}

static int rollout_wmp_count_unseen_blanks(const Game *game) {
  int unseen_blanks = bag_get_letter(game_get_bag(game), BLANK_MACHINE_LETTER);
  for (int player_index = 0; player_index < 2; player_index++) {
    unseen_blanks +=
        rack_get_letter(player_get_rack(game_get_player(game, player_index)),
                        BLANK_MACHINE_LETTER);
  }
  return unseen_blanks;
}

static bool rollout_wmp_view_pays(const Game *game, int unseen_blanks,
                                  uint64_t thread_generations) {
  const int bag_tiles = game_get_real_bag_size(game);
  const uint64_t min_generations =
      (uint64_t)ROLLOUT_WMP_MIN_GENERATIONS_PER_UNSEEN_TILE *
      (uint64_t)(bag_tiles + RACK_SIZE) * (uint64_t)(unseen_blanks + 1);
  return bag_tiles <= ROLLOUT_WMP_MAX_BAG &&
         unseen_blanks <= ROLLOUT_WMP_MAX_UNSEEN_BLANKS &&
         thread_generations >= min_generations;
}

// Whether every candidate makes only words. Generated plays do, but a caller
// may add others, as when it analyzes a phony that was played.
static bool rollout_wmp_candidates_are_words(const Game *game,
                                             const MoveList *candidates) {
  const KWG *kwg = player_get_kwg(game_get_player(game, 0));
  Board *board = game_get_board(game);
  const int num_candidates = move_list_get_count(candidates);
  bool all_are_words = true;
  for (int candidate_idx = 0; candidate_idx < num_candidates && all_are_words;
       candidate_idx++) {
    const Move *candidate = move_list_get_move(candidates, candidate_idx);
    if (move_get_type(candidate) != GAME_EVENT_TILE_PLACEMENT_MOVE) {
      continue;
    }
    FormedWords *formed_words = formed_words_create(board, candidate);
    formed_words_populate_validities(kwg, formed_words, GAME_VARIANT_CLASSIC);
    const int num_words = formed_words_get_num_words(formed_words);
    for (int word_idx = 0; word_idx < num_words; word_idx++) {
      all_are_words =
          all_are_words && formed_words_get_word_valid(formed_words, word_idx);
    }
    formed_words_destroy(formed_words);
  }
  return all_are_words;
}

WMPFilterView *rollout_wmp_create_view(const Game *game,
                                       const MoveList *candidates,
                                       uint64_t thread_generations) {
  const WMP *wmp = rollout_wmp_get_shared(game);
  const int unseen_blanks = rollout_wmp_count_unseen_blanks(game);
  if (!wmp_filter_views_are_supported() || wmp == NULL ||
      !rollout_wmp_view_pays(game, unseen_blanks, thread_generations) ||
      !rollout_wmp_candidates_are_words(game, candidates)) {
    return NULL;
  }
  DictionaryWordList *words = dictionary_word_list_create();
  generate_unsorted_possible_words_with_cross_checks(
      game, player_get_kwg(game_get_player(game, 0)), words);
  WMPFilterView *view = wmp_filter_view_create(wmp, words, unseen_blanks > 0);
  dictionary_word_list_destroy(words);
  return view;
}
