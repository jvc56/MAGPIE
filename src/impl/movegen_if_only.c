#include "movegen_if_only.h"

#include "../def/bit_rack_defs.h"
#include "../def/board_defs.h"
#include "../def/equity_defs.h"
#include "../def/game_history_defs.h"
#include "../def/kwg_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/move_defs.h"
#include "../def/rack_defs.h"
#include "../ent/anchor.h"
#include "../ent/bit_rack.h"
#include "../ent/board.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/if_only_board.h"
#include "../ent/if_only_move.h"
#include "../ent/if_only_play.h"
#include "../ent/kwg.h"
#include "../ent/kwg_alpha.h"
#include "../ent/leave_map.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/pat.h"
#include "../ent/player.h"
#include "../ent/rack.h"
#include "../ent/wmp.h"
#include "move_gen_base.h"
#include "movegen_wordsmog.h"
#include "wmp_move_gen.h"
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef MAGPIE_BIG

static_assert(RACK_SIZE <= 16, "IfOnlyGen.kept_tiles holds a bit per tile");

enum {
  MIN_FLIP_SCORE = IF_ONLY_MIN_FLIP_SCORE * EQUITY_RESOLUTION,
};

// ----- passes ---------------------------------------------------------------

void if_only_gen_free(MoveGen *gen) {
  game_destroy(gen->if_only.game_after_swap);
  gen->if_only.game_after_swap = NULL;
}

void if_only_gen_start(MoveGen *gen) {
  gen->if_only.move = (IfOnlyMove){0};
  gen->if_only.puts_off_pass = true;
}

void if_only_gen_finish(MoveGen *gen) {
  gen->if_only.move = (IfOnlyMove){0};
  gen->if_only.puts_off_pass = false;
  gen->if_only.keeps_plays = false;
}

bool if_only_find_swap(const Game *game, IfOnlySwapSearch *search) {
  const Board *board = game_get_board(game);
  const Rack *rack = player_get_rack(
      game_get_player(game, game_get_player_on_turn_index(game)));
  while (search->next_square < BOARD_DIM * BOARD_DIM) {
    const int row = search->next_square / BOARD_DIM;
    const int col = search->next_square % BOARD_DIM;
    search->next_square++;
    const MachineLetter taken_tile =
        board_get_tile_under_fake_blank(board, row, col);
    if (taken_tile == 0) {
      continue;
    }
    const MachineLetter given_tile =
        get_unblanked_machine_letter(board_get_letter(board, row, col));
    if (rack_get_letter(rack, given_tile) > 0) {
      search->swap = (IfOnlyMove){.swap_taken_tile = taken_tile,
                                  .swap_given_tile = given_tile,
                                  .swap_row = (uint8_t)row,
                                  .swap_col = (uint8_t)col};
      return true;
    }
  }
  return false;
}

const Game *if_only_gen_make_swap(MoveGen *gen, const Game *game,
                                  const IfOnlySwapSearch *search) {
  IfOnlyGen *if_only = &gen->if_only;
  const uint64_t ld_fingerprint = ld_get_content_fingerprint(game_get_ld(game));
  if (if_only->game_after_swap != NULL &&
      if_only->game_after_swap_ld_fingerprint == ld_fingerprint) {
    game_copy(if_only->game_after_swap, game);
  } else {
    game_destroy(if_only->game_after_swap);
    if_only->game_after_swap = game_duplicate(game);
    if_only->game_after_swap_ld_fingerprint = ld_fingerprint;
  }
  if_only_make_swap(search->swap, if_only->game_after_swap,
                    game_get_player_on_turn_index(game),
                    /*update_cross_sets=*/true);
  if_only->move = search->swap;
  if_only->keeps_plays = true;
  return if_only->game_after_swap;
}

Equity if_only_get_anchor_cutoff(const MoveGen *gen) {
  if (gen->cutoff_equity_or_score != EQUITY_INITIAL_VALUE &&
      (gen->anchor_equity_cutoff == EQUITY_MAX_VALUE ||
       gen->cutoff_equity_or_score > gen->anchor_equity_cutoff)) {
    return gen->cutoff_equity_or_score;
  }
  return gen->anchor_equity_cutoff;
}

void if_only_record_swap_pass(MoveGen *gen, const IfOnlySwapSearch *search) {
  move_list_set_spare_move_as_pass(gen->move_list);
  move_set_if_only(move_list_get_spare_move(gen->move_list), search->swap);
  move_list_insert_spare_move(gen->move_list, EQUITY_PASS_VALUE);
}

// ----- the tiles to flip ----------------------------------------------------

// Whether a play that could flip any of several tiles is recorded for each, and
// for each of its blanks. A best play is only recorded for the best of them,
// where that does not depend on the play, as it does with a PAT term that reads
// the leave.
static inline bool records_every_flip(const MoveGen *gen) {
  return gen->move_record_type != MOVE_RECORD_BEST ||
         gen->if_only.pat_reads_leaves;
}

// What the flip of a tile is worth among the flips of a play, higher being
// better: the value of the leave without it, or with the bag empty, what it no
// longer costs to have it left.
static inline Equity get_flip_value(const MoveGen *gen, int leave_index,
                                    MachineLetter flipped_tile) {
  if (gen->move_sort_type != MOVE_SORT_EQUITY) {
    return 0;
  }
  if (gen->number_of_tiles_in_bag > 0) {
    return gen->leave_map.leave_values[leave_index];
  }
  return ld_get_score(&gen->ld, flipped_tile);
}

// ----- the subracks ---------------------------------------------------------

// Sets the player's rack as a flip pass's subracks are chosen from it.
static void load_rack_tiles(MoveGen *gen) {
  IfOnlyGen *if_only = &gen->if_only;
  if_only->num_tiles = 0;
  if_only->repeated_tiles = 0;
  for (int ml = 0; ml < ld_get_size(&gen->ld); ml++) {
    const int count = rack_get_letter(&gen->player_rack, ml);
    for (int copy_idx = 0; copy_idx < count; copy_idx++) {
      if_only->repeated_tiles |= (copy_idx > 0) << if_only->num_tiles;
      if_only->tiles[if_only->num_tiles++] = (MachineLetter)ml;
    }
  }
  if_only->num_real_blanks =
      rack_get_letter(&gen->player_rack, BLANK_MACHINE_LETTER);
  memset(if_only->has_subracks, 0, sizeof(if_only->has_subracks));
}

// Sets the subrack that leaves the tiles in kept, an index of the leave map,
// one of which is to be flipped.
static void set_subrack(MoveGen *gen, int subrack_idx, int kept) {
  WMPMoveGen *wgen = &gen->wmp_move_gen;
  IfOnlyGen *if_only = &gen->if_only;
  BitRack subrack = bit_rack_create_empty();
  bit_rack_add_letter(&subrack, BLANK_MACHINE_LETTER);
  SubrackTileScores tile_scores = {0};
  for (int played = ((1 << if_only->num_tiles) - 1) ^ kept; played != 0;
       played &= played - 1) {
    const MachineLetter ml =
        if_only->tiles[wmp_move_gen_get_lowest_set_bit((uint64_t)played)];
    bit_rack_add_letter(&subrack, ml);
    tile_scores =
        subrack_tile_scores_add(tile_scores, ld_get_score(&gen->ld, ml), 1);
  }
  Equity best_value = EQUITY_INITIAL_VALUE;
  int best_leave = 0;
  // The highest copy left of each letter but the blank.
  const int blank_bits = (1 << if_only->num_real_blanks) - 1;
  for (int flips =
           kept & ~((kept & if_only->repeated_tiles) >> 1) & ~blank_bits;
       flips != 0; flips &= flips - 1) {
    const int bit_idx = wmp_move_gen_get_lowest_set_bit((uint64_t)flips);
    const int leave = kept ^ (1 << bit_idx);
    const Equity value = get_flip_value(gen, leave, if_only->tiles[bit_idx]);
    if (value > best_value) {
      best_value = value;
      best_leave = leave;
      if_only->best_flipped_tiles[subrack_idx] = if_only->tiles[bit_idx];
    }
  }
  if_only->kept_tiles[subrack_idx] = (uint16_t)kept;
  wgen->nonplaythrough_infos[subrack_idx].subrack = subrack;
  wmp_move_gen_set_subrack_tile_scores(wgen, subrack_idx, &tile_scores);
  wgen->nonplaythrough_leave_values[subrack_idx] =
      gen->wmp_prune_subracks_by_leave ? gen->leave_map.leave_values[best_leave]
                                       : 0;
}

// Sets the subracks with num_natural tiles besides the blank, if they are not
// yet, and returns how many there are. Most passes only need the ones that make
// a bingo.
static int load_subracks(MoveGen *gen, int num_natural) {
  IfOnlyGen *if_only = &gen->if_only;
  uint8_t *count = &gen->wmp_move_gen.count_by_size[num_natural];
  if (if_only->has_subracks[num_natural]) {
    return *count;
  }
  if_only->has_subracks[num_natural] = true;
  *count = 0;
  const int offset = subracks_get_combination_offset(num_natural);
  const int num_indexes = 1 << if_only->num_tiles;
  for (int kept = 0; kept < num_indexes; kept++) {
    // Of a letter's copies, those left are to be on the lowest bits.
    if (lane_bit_count((uint32_t)kept) == if_only->num_tiles - num_natural &&
        (kept & if_only->repeated_tiles & ~(kept << 1)) == 0 &&
        kept >> if_only->num_real_blanks != 0) {
      set_subrack(gen, offset + *count, kept);
      (*count)++;
    }
  }
  return *count;
}

// ----- the shadow -----------------------------------------------------------

// Whether main_word, which has a blank, may have words, or for alphagrams, has.
static bool may_have_words(const MoveGen *gen, const BitRack *main_word,
                           int word_length) {
  if (!gen->if_only.uses_alphagrams) {
    return wmp_get_word_entry(gen->wmp_move_gen.wmp, main_word, word_length) !=
           NULL;
  }
  Rack rack;
  const int ld_size = ld_get_size(&gen->ld);
  rack_set_dist_size_and_reset(&rack, ld_size);
  for (int ml = 0; ml < ld_size; ml++) {
    rack_add_letters(&rack, (MachineLetter)ml,
                     bit_rack_get_letter(main_word, (MachineLetter)ml));
  }
  return kwg_accepts_alpha_with_blanks(gen->kwg, &rack);
}

// Finds if any subrack makes a word of tiles_played letters on its own, and the
// bound on the equity without the score of those that do.
static void look_up_words_of_length(MoveGen *gen, int tiles_played) {
  const WMPMoveGen *wgen = &gen->wmp_move_gen;
  IfOnlyGen *if_only = &gen->if_only;
  const int num_natural = tiles_played - 1;
  const int offset = subracks_get_combination_offset(num_natural);
  bool has_word = false;
  Equity best_leave = EQUITY_MIN_VALUE;
  const int count = load_subracks(gen, num_natural);
  for (int idx = 0; idx < count; idx++) {
    const int subrack_idx = offset + idx;
    const Equity leave = wgen->nonplaythrough_leave_values[subrack_idx];
    if ((has_word && leave <= best_leave) ||
        !may_have_words(gen, &wgen->nonplaythrough_infos[subrack_idx].subrack,
                        tiles_played)) {
      continue;
    }
    has_word = true;
    best_leave = leave;
  }
  if_only->knows_length[tiles_played] = true;
  if_only->has_word_of_length[tiles_played] = has_word;
  Equity equity = gen->shadow_equity_by_tiles_played[tiles_played];
  if (has_word && gen->wmp_prune_subracks_by_leave) {
    // The bound has the best leave of its size in it.
    equity += best_leave -
              gen->best_leaves[gen->number_of_letters_on_rack - tiles_played];
  }
  if_only->nonplaythrough_equities[tiles_played] = equity;
}

void if_only_shadow_record(MoveGen *gen) {
  const int tiles_played = gen->tiles_played;
  // Of the tiles that are not restricted to one square, the best go on the best
  // squares, and a blank on the worst, unless one is restricted.
  const bool restricts_blank =
      rack_get_letter(&gen->player_rack, BLANK_MACHINE_LETTER) <
      rack_get_letter(&gen->full_player_rack, BLANK_MACHINE_LETTER);
  const int num_scoring_tiles =
      gen->num_unrestricted_multipliers - (restricts_blank ? 0 : 1);
  Equity score =
      gen->shadow_mainword_restricted_score * gen->shadow_word_multiplier +
      gen->shadow_perpendicular_additional_score +
      (tiles_played == RACK_SIZE ? gen->bingo_bonus : 0);
  const Equity fixed_score = score;
  for (int tile_idx = 0; tile_idx < num_scoring_tiles; tile_idx++) {
    score += gen->descending_tile_scores[tile_idx] *
             gen->descending_effective_letter_multipliers[tile_idx];
  }
  if (score < MIN_FLIP_SCORE) {
    return;
  }
  const bool by_equity = gen->move_sort_type == MOVE_SORT_EQUITY;
  WMPMoveGen *wgen = &gen->wmp_move_gen;
  if (!wmp_move_gen_is_active(wgen)) {
    const Equity equity =
        by_equity ? score + gen->shadow_equity_by_tiles_played[tiles_played] +
                        gen->pat_lane_penalty_bound
                  : score;
    // The first placement of the anchor sets both bounds.
    if (gen->max_tiles_to_play == 0 || equity > gen->highest_shadow_equity) {
      gen->highest_shadow_equity = equity;
    }
    if (gen->max_tiles_to_play == 0 || score > gen->highest_shadow_score) {
      gen->highest_shadow_score = score;
    }
    if (tiles_played > gen->max_tiles_to_play) {
      gen->max_tiles_to_play = tiles_played;
    }
    return;
  }
  const int word_length = wgen->num_tiles_played_through + tiles_played;
  if (word_length < MINIMUM_WORD_LENGTH) {
    return;
  }
  const Equity *equities = gen->shadow_equity_by_tiles_played;
  if (!wmp_move_gen_has_playthrough(wgen)) {
    if (!gen->if_only.knows_length[tiles_played]) {
      look_up_words_of_length(gen, tiles_played);
    }
    if (!gen->if_only.has_word_of_length[tiles_played]) {
      return;
    }
    equities = gen->if_only.nonplaythrough_equities;
  }
  wmp_move_gen_update_anchor_tile_bound(
      wgen, tiles_played, fixed_score,
      gen->descending_effective_letter_multipliers);
  wmp_move_gen_maybe_update_anchor(
      wgen, tiles_played, word_length, gen->current_left_col, score,
      by_equity ? score + equities[tiles_played] : score);
}

// ----- the wordmap's plays --------------------------------------------------

// Records the play in gen->playthrough_marked with flipped_tile, which the rack
// has num_kept left of, as the tile under each of its blanks, or for a best
// play, under the first.
static void record_flip_of_tile(MoveGen *gen, int start_col, Equity score,
                                MachineLetter flipped_tile, int num_kept) {
  const WMPMoveGen *wgen = &gen->wmp_move_gen;
  const LeaveMap *leave_map = &gen->leave_map;
  const int kept = gen->if_only.kept_tiles[gen->if_only.subrack_idx];
  Equity leave_value = 0;
  if (gen->wmp_prune_subracks_by_leave) {
    leave_value =
        leave_map->leave_values
            [kept ^ (1 << (leave_map->letter_base_index_map[flipped_tile] +
                           num_kept - 1))];
  }
  rack_take_letter(&gen->leave, flipped_tile);
  IfOnlyMove *move = &gen->if_only.move;
  move->flipped_tile = flipped_tile;
  for (int letter_idx = 0; letter_idx < wgen->word_length; letter_idx++) {
    if (!get_is_blanked(gen->playthrough_marked[letter_idx])) {
      continue;
    }
    move->flipped_index = (uint8_t)letter_idx;
    record_wmp_play_with_score(gen, start_col, score, leave_value);
    if (gen->threshold_exceeded || !records_every_flip(gen)) {
      break;
    }
  }
  move->flipped_tile = 0;
  move->flipped_index = 0;
  rack_add_letter(&gen->leave, flipped_tile);
}

// Records the plays with a flip that are the one in gen->playthrough_marked at
// start_col of the current lane, if it scores enough for one.
static void record_wmp_flips(MoveGen *gen, int start_col, Equity leave_value) {
  // It is the best of the leaves, each of which has its own.
  (void)leave_value;
  const Equity score = wmp_play_score(gen, start_col);
  if (score < MIN_FLIP_SCORE) {
    return;
  }
  if (!records_every_flip(gen)) {
    const MachineLetter flipped_tile =
        gen->if_only.best_flipped_tiles[gen->if_only.subrack_idx];
    record_flip_of_tile(gen, start_col, score, flipped_tile,
                        rack_get_letter(&gen->leave, flipped_tile));
    return;
  }
  for (int ml = 1; ml < ld_get_size(&gen->ld) && !gen->threshold_exceeded;
       ml++) {
    const int num_kept = rack_get_letter(&gen->leave, ml);
    if (num_kept > 0) {
      record_flip_of_tile(gen, start_col, score, (MachineLetter)ml, num_kept);
    }
  }
}

// How many of each letter a word has left to place, as the tile itself and as
// a blank.
typedef struct LettersLeft {
  int8_t natural[BIT_RACK_MAX_ALPHABET_SIZE];
  int8_t blank[BIT_RACK_MAX_ALPHABET_SIZE];
} LettersLeft;

// Makes blanks of the letters of the word in gen->playthrough_marked from
// letter_idx on, in each way there is, and records the plays.
static void designate_blanks(MoveGen *gen, int start_col, int letter_idx,
                             int num_blanks_left, LettersLeft *left) {
  if (num_blanks_left == 0) {
    record_wmp_flips(gen, start_col, 0);
    return;
  }
  while (gen->playthrough_marked[letter_idx] == PLAYED_THROUGH_MARKER) {
    letter_idx++;
  }
  assert(letter_idx < gen->wmp_move_gen.word_length);
  const MachineLetter ml = gen->playthrough_marked[letter_idx];
  if (left->natural[ml] > 0) {
    left->natural[ml]--;
    designate_blanks(gen, start_col, letter_idx + 1, num_blanks_left, left);
    left->natural[ml]++;
  }
  if (left->blank[ml] > 0 && !gen->threshold_exceeded) {
    left->blank[ml]--;
    gen->playthrough_marked[letter_idx] = get_blanked_machine_letter(ml);
    designate_blanks(gen, start_col, letter_idx + 1, num_blanks_left - 1, left);
    gen->playthrough_marked[letter_idx] = ml;
    left->blank[ml]++;
  }
}

// What an anchor's subracks share.
typedef struct FlipAnchor {
  const Anchor *anchor;
  WMPSubrackBounds bounds;
  // The part of the bounds that is not the score.
  Equity shared_terms;
  // See wordmap_gen_load_letter_cols, which is called for the first word.
  bool has_letter_cols;
  uint32_t letter_cols[BIT_RACK_MAX_ALPHABET_SIZE];
} FlipAnchor;

static void record_words(MoveGen *gen, FlipAnchor *flip_anchor,
                         const BitRack *subrack, const BitRack *main_word) {
  WMPMoveGen *wgen = &gen->wmp_move_gen;
  const Anchor *anchor = flip_anchor->anchor;
  int num_words = 0;
  const MachineLetter *words = wmp_blank_word_cache_get_words(
      &gen->blank_word_cache, wgen->wmp, main_word, wgen->word_length,
      wmp_move_gen_has_playthrough(wgen) ? -1 : gen->if_only.subrack_idx,
      &num_words);
  if (num_words == 0) {
    return;
  }
  if (!flip_anchor->has_letter_cols) {
    wordmap_gen_load_letter_cols(gen, anchor->leftmost_start_col,
                                 anchor->rightmost_start_col, wgen->word_length,
                                 wgen->playthrough_positions,
                                 flip_anchor->letter_cols);
    flip_anchor->has_letter_cols = true;
  }
  const uint32_t start_cols = wordmap_gen_col_range(
      anchor->leftmost_start_col, anchor->rightmost_start_col);
  const int num_blanks = bit_rack_get_letter(subrack, BLANK_MACHINE_LETTER);
  for (int word_idx = 0; word_idx < num_words; word_idx++) {
    const MachineLetter *word = words + (ptrdiff_t)word_idx * wgen->word_length;
    uint32_t fit_cols = wordmap_gen_word_fit_cols(
        flip_anchor->letter_cols, word, wgen->word_length, start_cols);
    for (; fit_cols != 0; fit_cols &= fit_cols - 1) {
      const int start_col = lowest_set_bit_index(fit_cols);
      wordmap_gen_mark_word(gen, word, wgen->word_length, start_col,
                            wgen->playthrough_positions);
      LettersLeft left = {{0}, {0}};
      for (int letter_idx = 0; letter_idx < wgen->word_length; letter_idx++) {
        const MachineLetter ml = gen->playthrough_marked[letter_idx];
        if (ml == PLAYED_THROUGH_MARKER) {
          continue;
        }
        if (left.natural[ml] < bit_rack_get_letter(subrack, ml)) {
          left.natural[ml]++;
        } else {
          left.blank[ml]++;
        }
      }
      designate_blanks(gen, start_col, 0, num_blanks, &left);
      if (gen->threshold_exceeded) {
        return;
      }
    }
  }
}

// Whether no play of the subrack can be recorded.
static bool subrack_is_pruned(const MoveGen *gen, const FlipAnchor *flip_anchor,
                              int subrack_idx) {
  const WMPMoveGen *wgen = &gen->wmp_move_gen;
  const WMPSubrackBounds *bounds = &flip_anchor->bounds;
  // Of the score and the shared terms, as in wmp_move_gen_subrack_leave_kept.
  const int64_t tile_bound =
      bounds->fixed_score +
      (int64_t)bounds->highest_weight *
          wgen->nonplaythrough_highest_tile_scores[subrack_idx] +
      (int64_t)bounds->second_weight *
          wgen->nonplaythrough_second_tile_scores[subrack_idx] +
      (int64_t)bounds->sum_weight *
          wgen->nonplaythrough_tile_score_sums[subrack_idx];
  const int64_t bound =
      tile_bound < bounds->anchor_score ? tile_bound : bounds->anchor_score;
  const Equity score_bound = (Equity)(bound - flip_anchor->shared_terms);
  if (score_bound < MIN_FLIP_SCORE) {
    return true;
  }
  if (gen->wmp_prune_subracks_by_leave) {
    return better_play_has_been_found(
        gen, (Equity)(bound + wgen->nonplaythrough_leave_values[subrack_idx]));
  }
  return gen->move_sort_type == MOVE_SORT_SCORE &&
         better_play_has_been_found(gen, score_bound);
}

// Sets the leave to the tiles left by the subrack, with the flipped one still
// in it.
static void load_leave(MoveGen *gen, const BitRack *subrack) {
  rack_copy(&gen->leave, &gen->player_rack);
  for (int ml = 0; ml < ld_get_size(&gen->ld); ml++) {
    const int num_played = bit_rack_get_letter(subrack, (MachineLetter)ml) -
                           (ml == BLANK_MACHINE_LETTER ? 1 : 0);
    if (num_played > 0) {
      rack_take_letters(&gen->leave, (MachineLetter)ml, num_played);
    }
  }
}

static void record_anchor_with_wmp(MoveGen *gen, const Anchor *anchor) {
  WMPMoveGen *wgen = &gen->wmp_move_gen;
  gen->max_tiles_to_play = anchor->tiles_to_play;
  wmp_move_gen_set_playthrough_bit_rack(wgen, anchor, gen->row_squares);
  wmp_move_gen_playthrough_metadata_init(wgen, anchor);
  FlipAnchor flip_anchor = {
      .anchor = anchor,
      .shared_terms =
          gen_wmp_anchor_pat_bound(gen, anchor->dir, anchor->row, anchor) +
          gen->peg_adjust_by_tiles_played[anchor->tiles_to_play]};
  flip_anchor.bounds =
      wmp_move_gen_get_subrack_bounds(wgen, anchor, flip_anchor.shared_terms);
  const int num_natural = anchor->tiles_to_play - 1;
  const int offset = subracks_get_combination_offset(num_natural);
  const int count = load_subracks(gen, num_natural);
  const bool uses_alphagrams = gen->if_only.uses_alphagrams;
  for (int idx = 0; idx < count && !gen->threshold_exceeded; idx++) {
    const int subrack_idx = offset + idx;
    if (subrack_is_pruned(gen, &flip_anchor, subrack_idx)) {
      continue;
    }
    const BitRack *subrack = &wgen->nonplaythrough_infos[subrack_idx].subrack;
    BitRack main_word = *subrack;
    bit_rack_add_bit_rack(&main_word, &wgen->playthrough_bit_rack);
    if (!may_have_words(gen, &main_word, wgen->word_length)) {
      continue;
    }
    gen->if_only.subrack_idx = subrack_idx;
    wgen->leave_value = wgen->nonplaythrough_leave_values[subrack_idx];
    load_leave(gen, subrack);
    if (gen->is_wordsmog) {
      const WordsmogPlays plays = {
          .subrack = subrack,
          .main_word = &main_word,
          .shared_terms = flip_anchor.shared_terms,
          .min_score = MIN_FLIP_SCORE,
          .kwg = uses_alphagrams ? gen->kwg : NULL,
          .records_every_arrangement =
              uses_alphagrams && gen->move_record_type != MOVE_RECORD_BEST,
          .record_play = record_wmp_flips};
      wordsmog_record_arrangements(gen, anchor, &plays);
    } else {
      record_words(gen, &flip_anchor, subrack, &main_word);
    }
  }
}

// ----- the word graph's plays -----------------------------------------------

// Adds a blank to the player's rack for the flipped tile. In the leave map its
// bit goes above all the others, and those of the real blanks just below it:
// blanks are taken from the highest, so the first one played is the fake one,
// and the index is then that of the tiles left, the flipped one included.
static void add_fake_blank(MoveGen *gen) {
  LeaveMap *leave_map = &gen->leave_map;
  const int num_tiles = rack_get_total_letters(&gen->player_rack);
  const int num_real_blanks =
      rack_get_letter(&gen->player_rack, BLANK_MACHINE_LETTER);
  if (num_real_blanks > 0) {
    Equity leave_values[1 << RACK_SIZE];
    memcpy(leave_values, leave_map->leave_values, sizeof(leave_values));
    const int blank_bits = (1 << num_real_blanks) - 1;
    for (int index = 0; index < 1 << num_tiles; index++) {
      leave_map->leave_values[(index >> num_real_blanks) |
                              ((index & blank_bits)
                               << (num_tiles - num_real_blanks))] =
          leave_values[index];
    }
    for (int ml = 1; ml < ld_get_size(&gen->ld); ml++) {
      if (rack_get_letter(&gen->player_rack, ml) > 0) {
        leave_map->letter_base_index_map[ml] -= num_real_blanks;
      }
    }
  }
  leave_map->letter_base_index_map[BLANK_MACHINE_LETTER] =
      num_tiles - num_real_blanks;
  rack_add_letter(&gen->player_rack, BLANK_MACHINE_LETTER);
  leave_map_set_current_index(leave_map, (1 << (num_tiles + 1)) - 1);
}

void if_only_record_graph_play(MoveGen *gen, int leftstrip, int rightstrip,
                               Equity score) {
  if (score < MIN_FLIP_SCORE) {
    return;
  }
  int first_blank = leftstrip;
  while (first_blank <= rightstrip &&
         !get_is_blanked(gen->strip[first_blank])) {
    first_blank++;
  }
  if (first_blank > rightstrip) {
    return;
  }
  // The rack has the tiles left, and the leave map their index, the flipped one
  // included. It has none if every tile and the blank for one were played.
  LeaveMap *leave_map = &gen->leave_map;
  Rack *rack = &gen->player_rack;
  IfOnlyMove *move = &gen->if_only.move;
  const bool is_best = gen->move_record_type == MOVE_RECORD_BEST;
  for (int ml = 1; ml < ld_get_size(&gen->ld) && !gen->threshold_exceeded;
       ml++) {
    if (rack_get_letter(rack, ml) == 0) {
      continue;
    }
    leave_map_take_letter_and_update_current_index(leave_map, rack,
                                                   (MachineLetter)ml);
    move->flipped_tile = (MachineLetter)ml;
    for (int col = first_blank; col <= rightstrip; col++) {
      if (!get_is_blanked(gen->strip[col])) {
        continue;
      }
      move->flipped_index = (uint8_t)(col - leftstrip);
      update_best_move_or_insert_into_movelist(
          gen, leftstrip, rightstrip, GAME_EVENT_TILE_PLACEMENT_MOVE, score,
          gen->current_row_index, leftstrip, gen->tiles_played, gen->dir,
          gen->strip);
      if (is_best || gen->threshold_exceeded) {
        break;
      }
    }
    leave_map_add_letter_and_update_current_index(leave_map, rack,
                                                  (MachineLetter)ml);
  }
  move->flipped_tile = 0;
  move->flipped_index = 0;
}

static void record_anchor_with_graph(MoveGen *gen, const Anchor *anchor) {
  gen->anchor_right_extension_set =
      gen_cache_get_right_extension_set(gen, anchor->col);
  const bool unique_play = gen->dir == BOARD_HORIZONTAL_DIRECTION;
  if (gen->is_wordsmog) {
    recursive_gen_alpha(gen, anchor->col, anchor->col, anchor->col, unique_play,
                        0, 1, 0);
  } else {
    recursive_gen(gen, anchor->col, kwg_get_root_node_index(gen->kwg),
                  anchor->col, anchor->col, unique_play, 0, 1, 0);
  }
}

// ----- the flip pass --------------------------------------------------------

// Has the shadow find a wordmap's anchors where there is none. WordSmog's
// search of the word graph tries every order of the tiles on every square, and
// with a blank more on every turn it takes seconds. So a flip pass looks up
// each choice of tiles in the graph of alphagrams first, as with a wordmap, and
// then arranges those that make a word.
static const WMP empty_wordmap = {.board_dim = BOARD_DIM};

// Loads the position for a flip pass, once its other moves have been recorded.
static void load_flip_pass(MoveGen *gen) {
  gen->if_only.is_flip_pass = true;
  // The other moves' search can have left out lanes and anchors with none that
  // is better than the best move found, but that is not so for these plays.
  board_load_number_of_row_anchors_cache(gen->board,
                                         gen->row_number_of_anchors_cache);
  gen->skip_anchor_cols = NULL;
  gen->anchor_equity_caps = NULL;
  gen->deferred_lanes = 0;
  gen->anchor_equity_cutoff = if_only_get_anchor_cutoff(gen);
  gen->if_only.pat_reads_leaves =
      gen_pat_is_active(gen) &&
      pat_get_own_asset_discount(gen->pat_ctx->weights) != 0.0;
  gen->if_only.uses_alphagrams = gen->is_wordsmog &&
                                 !wmp_move_gen_is_active(&gen->wmp_move_gen) &&
                                 gen->bit_rack_compatible;
  if (gen->if_only.uses_alphagrams) {
    wmp_move_gen_init(&gen->wmp_move_gen, &gen->ld, &gen->player_rack,
                      &empty_wordmap);
  }
  if (wmp_move_gen_is_active(&gen->wmp_move_gen)) {
    memset(gen->if_only.knows_length, 0, sizeof(gen->if_only.knows_length));
    wmp_blank_word_cache_reset(&gen->blank_word_cache);
    load_rack_tiles(gen);
  }
}

void if_only_record_flips(MoveGen *gen) {
  if (gen->threshold_exceeded ||
      rack_get_total_letters(&gen->player_rack) ==
          rack_get_letter(&gen->player_rack, BLANK_MACHINE_LETTER)) {
    return;
  }
  load_flip_pass(gen);
  gen->rack_cross_set |= (uint64_t)1 << BLANK_MACHINE_LETTER;
  rack_add_letter(&gen->player_rack, BLANK_MACHINE_LETTER);
  gen_shadow(gen);
  rack_take_letter(&gen->player_rack, BLANK_MACHINE_LETTER);
  const bool uses_wmp = wmp_move_gen_is_active(&gen->wmp_move_gen);
  if (!uses_wmp) {
    add_fake_blank(gen);
    rack_reset(&gen->full_player_rack);
  }
  gen->tiles_played = 0;
  while (gen->anchor_heap.count > 0 && !gen->threshold_exceeded) {
    const Anchor anchor = anchor_heap_extract_max(&gen->anchor_heap);
    if (better_play_has_been_found(gen, anchor.highest_possible_equity)) {
      break;
    }
    gen->current_anchor_col = anchor.col;
    gen->current_row_index = anchor.row;
    gen->dir = anchor.dir;
    gen->row_squares =
        board_get_row_cache(gen->board_lanes, anchor.row, anchor.dir);
    gen->last_anchor_col = anchor.last_anchor_col;
    if (uses_wmp) {
      record_anchor_with_wmp(gen, &anchor);
    } else {
      record_anchor_with_graph(gen, &anchor);
    }
    assert(!better_play_has_been_found(gen, anchor.highest_possible_equity));
  }
  gen->if_only.is_flip_pass = false;
  if (gen->if_only.uses_alphagrams) {
    gen->wmp_move_gen.wmp = NULL;
  }
}

#endif // MAGPIE_BIG
