#include "movegen_wordsmog.h"

#include "../def/board_defs.h"
#include "../def/equity_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/move_defs.h"
#include "../def/rack_defs.h"
#include "../def/wordsmog_defs.h"
#include "../ent/anchor.h"
#include "../ent/bit_rack.h"
#include "../ent/board.h"
#include "../ent/bonus_square.h"
#include "../ent/equity.h"
#include "../ent/letter_distribution.h"
#include "move_gen_base.h"
#include "wmp_move_gen.h"
#include "wordsmog_arrangement.h"
#include "wordsmog_blank_sets.h"
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef MAGPIE_BIG

static_assert(RACK_SIZE <= WORDSMOG_MAX_TILES,
              "an arrangement holds every tile of a rack");

// The tiles of a subrack, without what its blanks can stand for.
static void wordsmog_load_tiles(const MoveGen *gen, const BitRack *subrack,
                                WordsmogTiles *tiles) {
  const LetterDistribution *ld = &gen->ld;
  const int ld_size = ld_get_size(ld);
  tiles->num_letters = 0;
  tiles->vowels = 0;
  for (int ml = 1; ml < ld_size; ml++) {
    if (ld_get_is_vowel(ld, ml)) {
      tiles->vowels |= (uint64_t)1 << ml;
    }
    const int count = bit_rack_get_letter(subrack, (MachineLetter)ml);
    if (count > 0) {
      tiles->letters[tiles->num_letters] = (MachineLetter)ml;
      tiles->counts[tiles->num_letters] = count;
      tiles->scores[tiles->num_letters] = gen->tile_scores[ml];
      tiles->num_letters++;
    }
  }
  tiles->num_blanks = bit_rack_get_letter(subrack, BLANK_MACHINE_LETTER);
  tiles->blank_score =
      gen->tile_scores[get_blanked_machine_letter(BLANK_MACHINE_LETTER)];
  wordsmog_tiles_prepare(tiles);
}

// Sets the empty squares of the current anchor's placement at start_col, in
// board order, and their places in the word in square_letter_idxs. Marks the
// board's tiles in gen->playthrough_marked, and writes the part of every play's
// score there that does not depend on its tiles to *base_score. Returns how
// many squares there are.
static int wordsmog_load_placement(MoveGen *gen, int start_col,
                                   WordsmogSquare *squares,
                                   int *square_letter_idxs,
                                   Equity *base_score) {
  const WMPMoveGen *wgen = &gen->wmp_move_gen;
  // The opening move's placement penalty is an equity term that depends on
  // where the tiles go, as placement_adjustment prices it.
  const bool has_penalties = gen->move_sort_type == MOVE_SORT_EQUITY &&
                             gen->board_number_of_tiles_played == 0;
  const int penalty_offset = board_is_dir_vertical(gen->dir) ? BOARD_DIM : 0;
  // A square with no cross word allows every bit; keep the alphabet's letters.
  const uint64_t letters =
      (((uint64_t)1 << ld_get_size(&gen->ld)) - 1) & ~(uint64_t)1;
  int num_squares = 0;
  int word_multiplier = 1;
  Equity playthrough_score = 0;
  Equity hooked_cross_score = 0;
  for (int letter_idx = 0; letter_idx < wgen->word_length; letter_idx++) {
    const int board_col = start_col + letter_idx;
    if (((wgen->playthrough_positions >> board_col) & 1U) != 0) {
      gen->playthrough_marked[letter_idx] = PLAYED_THROUGH_MARKER;
      playthrough_score +=
          gen->tile_scores[gen_cache_get_letter(gen, board_col)];
      continue;
    }
    assert(num_squares < RACK_SIZE);
    const int this_word_multiplier = bonus_square_get_word_multiplier(
        gen_cache_get_bonus_square(gen, board_col));
    word_multiplier *= this_word_multiplier;
    hooked_cross_score +=
        gen_cache_get_cross_score(gen, board_col) * this_word_multiplier;
    square_letter_idxs[num_squares] = letter_idx;
    squares[num_squares].cross_set =
        gen_cache_get_cross_set(gen, board_col) & letters;
    squares[num_squares].vowel_adjustment =
        has_penalties
            ? gen->opening_move_word_penalties[penalty_offset + board_col] +
                  gen->opening_move_letter_penalties[penalty_offset + board_col]
            : 0;
    num_squares++;
  }
  for (int square_idx = 0; square_idx < num_squares; square_idx++) {
    const int board_col = start_col + square_letter_idxs[square_idx];
    const BonusSquare bonus_square = gen_cache_get_bonus_square(gen, board_col);
    const int cross_word_multiplier =
        gen_cache_get_is_cross_word(gen, board_col)
            ? bonus_square_get_word_multiplier(bonus_square)
            : 0;
    squares[square_idx].coefficient =
        bonus_square_get_letter_multiplier(bonus_square) *
        (word_multiplier + cross_word_multiplier);
  }
  *base_score = playthrough_score * word_multiplier + hooked_cross_score +
                (gen->max_tiles_to_play == RACK_SIZE ? gen->bingo_bonus : 0);
  return num_squares;
}

// Whether no play at a placement whose scores are at most score_bound can be
// recorded: one that scores too little can't, nor by the leave can one as in
// wordmap_gen_leave_prunes_subrack, with the placement's own score bound in
// place of the anchor's, under equity sort with tiles in the bag, and by score
// alone under score sort.
static inline bool wordsmog_placement_is_pruned(const MoveGen *gen,
                                                Equity score_bound,
                                                const WordsmogPlays *plays) {
  if (score_bound < plays->min_score) {
    return true;
  }
  if (gen->wmp_prune_subracks_by_leave) {
    return better_play_has_been_found(gen, score_bound + plays->shared_terms +
                                               gen->wmp_move_gen.leave_value);
  }
  return gen->move_sort_type == MOVE_SORT_SCORE &&
         better_play_has_been_found(gen, score_bound);
}

// The placement whose arrangements are being recorded.
typedef struct WordsmogPlacement {
  MoveGen *gen;
  const WordsmogPlays *plays;
  int start_col;
  int num_squares;
  // Each square's place in the word.
  int square_letter_idxs[WORDSMOG_MAX_TILES];
} WordsmogPlacement;

static void
wordsmog_record_arrangement(void *context,
                            const WordsmogArrangement *arrangement) {
  const WordsmogPlacement *placement = context;
  MoveGen *gen = placement->gen;
  if (gen->threshold_exceeded) {
    return;
  }
  for (int square_idx = 0; square_idx < placement->num_squares; square_idx++) {
    gen->playthrough_marked[placement->square_letter_idxs[square_idx]] =
        arrangement->tiles[square_idx];
  }
  placement->plays->record_play(gen, placement->start_col,
                                gen->wmp_move_gen.leave_value);
}

bool wordsmog_record_arrangements(MoveGen *gen, const Anchor *anchor,
                                  const WordsmogPlays *plays) {
  // A PAT term would depend on which tile goes on which square, which the
  // arrangement does not weigh. WordSmog games have none (see game_create).
  assert(!gen_pat_is_active(gen));
  const WMPMoveGen *wgen = &gen->wmp_move_gen;
  WordsmogTiles tiles;
  wordsmog_load_tiles(gen, plays->subrack, &tiles);
  // What the blanks can stand for is looked up when a placement needs it, as
  // most are pruned.
  bool knows_blanks = tiles.num_blanks == 0;
  for (int start_col = anchor->leftmost_start_col;
       start_col <= anchor->rightmost_start_col; start_col++) {
    WordsmogSquare squares[WORDSMOG_MAX_TILES];
    WordsmogPlacement placement = {
        .gen = gen, .plays = plays, .start_col = start_col};
    Equity base_score;
    const int num_squares = wordsmog_load_placement(
        gen, start_col, squares, placement.square_letter_idxs, &base_score);
    placement.num_squares = num_squares;
    assert(num_squares == anchor->tiles_to_play);
    const Equity score_bound =
        wordsmog_score_bound(squares, num_squares, &tiles);
    if (wordsmog_placement_is_pruned(gen, base_score + score_bound, plays)) {
      continue;
    }
    const Equity cross_set_bound =
        wordsmog_cross_set_bound(squares, num_squares, &tiles, score_bound);
    if (wordsmog_placement_is_pruned(gen, base_score + cross_set_bound,
                                     plays)) {
      continue;
    }
    if (!knows_blanks) {
      const bool has_words =
          plays->kwg != NULL
              ? wordsmog_blank_sets_find_in_graph(
                    &gen->wordsmog_blank_sets, plays->kwg,
                    ld_get_size(&gen->ld), plays->main_word, &tiles)
              : wordsmog_blank_sets_find(&gen->wordsmog_blank_sets, wgen->wmp,
                                         plays->main_word, wgen->word_length,
                                         &tiles);
      if (!has_words) {
        return false;
      }
      knows_blanks = true;
    }
    if (plays->records_every_arrangement) {
      wordsmog_visit_arrangements(squares, num_squares, &tiles,
                                  plays->min_score - base_score,
                                  wordsmog_record_arrangement, &placement);
      if (gen->threshold_exceeded) {
        return true;
      }
      continue;
    }
    WordsmogArrangement arrangement;
    if (!wordsmog_best_arrangement(squares, num_squares, &tiles,
                                   &arrangement)) {
      continue;
    }
    if (base_score + arrangement.score < plays->min_score &&
        !wordsmog_best_arrangement_scoring(squares, num_squares, &tiles,
                                           plays->min_score - base_score,
                                           &arrangement)) {
      continue;
    }
    wordsmog_record_arrangement(&placement, &arrangement);
    if (gen->threshold_exceeded) {
      return true;
    }
  }
  return false;
}

bool wordsmog_record_subrack(MoveGen *gen, const Anchor *anchor,
                             int subrack_idx, bool lazy,
                             const WMPSubrackBounds *bounds) {
  WMPMoveGen *wgen = &gen->wmp_move_gen;
  // The main word's letters: the subrack's and those it is played through. For
  // blanks the entry says only that there may be words.
  const SubrackInfo *main_word = wmp_move_gen_look_up_subrack(
      wgen, subracks_get_combination_offset(wgen->tiles_to_play) + subrack_idx,
      lazy);
  if (main_word->wmp_entry == NULL) {
    return false;
  }
  if (gen->number_of_tiles_in_bag == 0) {
    gen_set_empty_bag_leave(gen, anchor, subrack_idx);
  }
  const WordsmogPlays plays = {
      .subrack = wmp_move_gen_get_nonplaythrough_subrack(wgen, subrack_idx),
      .main_word = &main_word->subrack,
      .shared_terms =
          (Equity)(bounds->anchor_score - anchor->highest_possible_score),
      .min_score = EQUITY_MIN_VALUE,
      .record_play = record_wmp_play,
  };
  return wordsmog_record_arrangements(gen, anchor, &plays);
}

#endif // MAGPIE_BIG
