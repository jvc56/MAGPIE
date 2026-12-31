#include "wordsmog_arrangement.h"

#include "../def/letter_distribution_defs.h"
#include "../def/wordsmog_defs.h"
#include "../ent/equity.h"
#include "../ent/letter_distribution.h"
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef MAGPIE_BIG

// A key ranks a partial arrangement by equity, then score: equity scaled
// above a score that stays below the scale, since tile scores and
// coefficients are nonnegative.
static const int64_t WORDSMOG_KEY_SCALE = (int64_t)1 << 32;
static const int64_t WORDSMOG_NO_KEY = INT64_MIN;

static inline int64_t wordsmog_key(Equity score, Equity adjustment) {
  return (int64_t)(score + adjustment) * WORDSMOG_KEY_SCALE + score;
}

// Index of the lowest set bit of a nonzero bitset, following the
// guarded-intrinsic pattern.
static inline int lowest_bit(uint64_t bitset) {
#if defined(__has_builtin) && __has_builtin(__builtin_ctzll)
  return __builtin_ctzll(bitset);
#else
  int index = 0;
  while ((bitset & 1U) == 0) {
    bitset >>= 1U;
    index++;
  }
  return index;
#endif
}

static int bit_count(uint32_t bitset) {
  int count = 0;
  for (; bitset != 0; bitset &= bitset - 1) {
    count++;
  }
  return count;
}

// Sorts values, at most WORDSMOG_MAX_TILES of them, highest first.
static void sort_descending(Equity *values, int num_values) {
  for (int value_idx = 1; value_idx < num_values; value_idx++) {
    const Equity value = values[value_idx];
    int insert_idx = value_idx;
    while (insert_idx > 0 && values[insert_idx - 1] < value) {
      values[insert_idx] = values[insert_idx - 1];
      insert_idx--;
    }
    values[insert_idx] = value;
  }
}

// ----- tiles ----------------------------------------------------------------

void wordsmog_tiles_prepare(WordsmogTiles *tiles) {
  tiles->num_states = 0;
  tiles->blank_letters = 0;
  tiles->num_blank_sets = 0;
  int num_tiles = 0;
  for (int letter_idx = 0; letter_idx < tiles->num_letters; letter_idx++) {
    for (int count = 0; count < tiles->counts[letter_idx]; count++) {
      tiles->descending_scores[num_tiles++] = tiles->scores[letter_idx];
    }
  }
  sort_descending(tiles->descending_scores, num_tiles);
  memcpy(tiles->descending_natural_scores, tiles->descending_scores,
         (size_t)num_tiles * sizeof(Equity));
  for (int blank_idx = 0; blank_idx < tiles->num_blanks; blank_idx++) {
    tiles->descending_scores[num_tiles++] = tiles->blank_score;
  }
  sort_descending(tiles->descending_scores, num_tiles);
}

void wordsmog_tiles_set_blank_sets(WordsmogTiles *tiles,
                                   WordsmogBlankSet *blank_sets,
                                   int num_blank_sets) {
  assert(tiles->num_blanks >= 2);
  assert(num_blank_sets > 0);
  tiles->blank_sets = blank_sets;
  tiles->num_blank_sets = num_blank_sets;
  tiles->blank_letters = 0;
  for (int set_idx = 0; set_idx < num_blank_sets; set_idx++) {
    WordsmogBlankSet sorted = {{0}};
    for (int blank_idx = 0; blank_idx < tiles->num_blanks; blank_idx++) {
      const MachineLetter ml = blank_sets[set_idx].letters[blank_idx];
      tiles->blank_letters |= (uint64_t)1 << ml;
      int insert_idx = blank_idx;
      while (insert_idx > 0 && sorted.letters[insert_idx - 1] > ml) {
        sorted.letters[insert_idx] = sorted.letters[insert_idx - 1];
        insert_idx--;
      }
      sorted.letters[insert_idx] = ml;
    }
    if (set_idx == 0 ||
        memcmp(sorted.letters, tiles->lowest_blank_set.letters,
               (size_t)tiles->num_blanks * sizeof(MachineLetter)) < 0) {
      tiles->lowest_blank_set = sorted;
    }
  }
}

// Builds the tiles' states (see WordsmogTiles.num_states). Most placements are
// settled without them.
static void build_states(WordsmogTiles *tiles) {
  int num_states = 1;
  for (int letter_idx = 0; letter_idx < tiles->num_letters; letter_idx++) {
    tiles->strides[letter_idx] = num_states;
    num_states *= tiles->counts[letter_idx] + 1;
  }
  assert(num_states <= WORDSMOG_MAX_STATES);
  tiles->num_states = num_states;
  // Count through the states as an odometer, one digit per letter, and count
  // how many states have each number of tiles.
  uint8_t digits[WORDSMOG_MAX_TILES] = {0};
  uint8_t totals[WORDSMOG_MAX_STATES];
  int num_with_total[WORDSMOG_MAX_TILES + 1] = {0};
  for (int state = 0; state < num_states; state++) {
    int total = 0;
    uint8_t present = 0;
    for (int letter_idx = 0; letter_idx < tiles->num_letters; letter_idx++) {
      tiles->digits[state][letter_idx] = digits[letter_idx];
      total += digits[letter_idx];
      if (digits[letter_idx] > 0) {
        present |= (uint8_t)(1U << letter_idx);
      }
    }
    tiles->present[state] = present;
    totals[state] = (uint8_t)total;
    num_with_total[total]++;
    for (int letter_idx = 0; letter_idx < tiles->num_letters; letter_idx++) {
      if (digits[letter_idx] < tiles->counts[letter_idx]) {
        digits[letter_idx]++;
        break;
      }
      digits[letter_idx] = 0;
    }
  }
  tiles->state_starts[0] = 0;
  for (int total = 0; total <= WORDSMOG_MAX_TILES; total++) {
    tiles->state_starts[total + 1] =
        (uint16_t)(tiles->state_starts[total] + num_with_total[total]);
  }
  int filled[WORDSMOG_MAX_TILES + 1] = {0};
  for (int state = 0; state < num_states; state++) {
    const int total = totals[state];
    tiles->states_by_total[tiles->state_starts[total] + filled[total]++] =
        (uint8_t)state;
  }
}

// ----- bounds ---------------------------------------------------------------

Equity wordsmog_score_bound(const WordsmogSquare *squares, int num_squares,
                            const WordsmogTiles *tiles) {
  Equity coefficients[WORDSMOG_MAX_TILES];
  for (int square_idx = 0; square_idx < num_squares; square_idx++) {
    coefficients[square_idx] = squares[square_idx].coefficient;
  }
  sort_descending(coefficients, num_squares);
  Equity bound = 0;
  for (int square_idx = 0; square_idx < num_squares; square_idx++) {
    bound += tiles->descending_scores[square_idx] * coefficients[square_idx];
  }
  return bound;
}

Equity wordsmog_cross_set_bound(const WordsmogSquare *squares, int num_squares,
                                const WordsmogTiles *tiles,
                                Equity score_bound) {
  Equity bound = 0;
  for (int square_idx = 0; square_idx < num_squares; square_idx++) {
    const WordsmogSquare *square = &squares[square_idx];
    Equity square_best = tiles->num_blanks > 0 ? tiles->blank_score : 0;
    for (int letter_idx = 0; letter_idx < tiles->num_letters; letter_idx++) {
      if (tiles->scores[letter_idx] > square_best &&
          ((square->cross_set >> tiles->letters[letter_idx]) & 1U) != 0) {
        square_best = tiles->scores[letter_idx];
      }
    }
    bound += square_best * square->coefficient;
  }
  return bound < score_bound ? bound : score_bound;
}

// ----- natural tiles --------------------------------------------------------

static inline bool is_vowel(const WordsmogTiles *tiles, MachineLetter ml) {
  return ((tiles->vowels >> ml) & 1U) != 0;
}

// The key of the tile letter_idx on square.
static inline int64_t natural_key(const WordsmogSquare *square,
                                  const WordsmogTiles *tiles, int letter_idx) {
  const Equity adjustment = is_vowel(tiles, tiles->letters[letter_idx])
                                ? square->vowel_adjustment
                                : 0;
  return wordsmog_key(tiles->scores[letter_idx] * square->coefficient,
                      adjustment);
}

static inline bool natural_allowed(const WordsmogSquare *square,
                                   const WordsmogTiles *tiles, int letter_idx) {
  return ((square->cross_set >> tiles->letters[letter_idx]) & 1U) != 0;
}

// Fills best[pos][state] with the best key of placing the tiles of state on
// the natural squares square_indices[pos..num_natural-1], for each state with
// as many tiles as those squares, or WORDSMOG_NO_KEY when they can't all be
// placed. Returns the key of placing every natural tile.
static int64_t
natural_dp(const WordsmogSquare *squares, const int *square_indices,
           int num_natural, const WordsmogTiles *tiles,
           int64_t best[WORDSMOG_MAX_TILES + 1][WORDSMOG_MAX_STATES]) {
  best[num_natural][0] = 0;
  for (int pos = num_natural - 1; pos >= 0; pos--) {
    const WordsmogSquare *square = &squares[square_indices[pos]];
    const int total = num_natural - pos;
    // The square's key for each letter it allows, so that each state only
    // walks the letters it holds that the square allows.
    int64_t keys[WORDSMOG_MAX_TILES];
    uint32_t allowed = 0;
    for (int letter_idx = 0; letter_idx < tiles->num_letters; letter_idx++) {
      if (natural_allowed(square, tiles, letter_idx)) {
        allowed |= 1U << letter_idx;
        keys[letter_idx] = natural_key(square, tiles, letter_idx);
      }
    }
    for (int state_idx = tiles->state_starts[total];
         state_idx < tiles->state_starts[total + 1]; state_idx++) {
      const int state = tiles->states_by_total[state_idx];
      int64_t state_best = WORDSMOG_NO_KEY;
      for (uint32_t candidates = tiles->present[state] & allowed;
           candidates != 0; candidates &= candidates - 1) {
        const int letter_idx = lowest_bit(candidates);
        const int64_t rest = best[pos + 1][state - tiles->strides[letter_idx]];
        if (rest == WORDSMOG_NO_KEY) {
          continue;
        }
        const int64_t key = keys[letter_idx] + rest;
        if (key > state_best) {
          state_best = key;
        }
      }
      best[pos][state] = state_best;
    }
  }
  return best[0][tiles->num_states - 1];
}

// Writes the natural tiles of the best arrangement found by natural_dp onto
// their squares, the lowest letter that keeps the best key at each square in
// turn, and adds their score and adjustment to arrangement.
static void
natural_reconstruct(const WordsmogSquare *squares, const int *square_indices,
                    int num_natural, const WordsmogTiles *tiles,
                    int64_t best[WORDSMOG_MAX_TILES + 1][WORDSMOG_MAX_STATES],
                    WordsmogArrangement *arrangement) {
  int state = tiles->num_states - 1;
  for (int pos = 0; pos < num_natural; pos++) {
    const WordsmogSquare *square = &squares[square_indices[pos]];
    for (int letter_idx = 0; letter_idx < tiles->num_letters; letter_idx++) {
      if (tiles->digits[state][letter_idx] == 0 ||
          !natural_allowed(square, tiles, letter_idx)) {
        continue;
      }
      const int next_state = state - tiles->strides[letter_idx];
      const int64_t rest = best[pos + 1][next_state];
      if (rest == WORDSMOG_NO_KEY ||
          natural_key(square, tiles, letter_idx) + rest != best[pos][state]) {
        continue;
      }
      const MachineLetter ml = tiles->letters[letter_idx];
      arrangement->tiles[square_indices[pos]] = ml;
      arrangement->score += tiles->scores[letter_idx] * square->coefficient;
      if (is_vowel(tiles, ml)) {
        arrangement->adjustment += square->vowel_adjustment;
      }
      state = next_state;
      break;
    }
  }
  assert(state == 0);
}

// ----- blanks ---------------------------------------------------------------

// Finds letters for the blanks from blank_idx on, the lowest there are for each
// in turn, out of the first num_sets of the tiles' sets, which hold the letters
// of the blanks before it in their first blank_idx places. allowed holds each
// blank's letters. Returns false when no set fits.
static bool letters_from_sets(WordsmogTiles *tiles, const uint64_t *allowed,
                              int blank_idx, int num_sets,
                              MachineLetter *letters) {
  WordsmogBlankSet *sets = tiles->blank_sets;
  const int num_blanks = tiles->num_blanks;
  uint64_t letters_left = 0;
  for (int set_idx = 0; set_idx < num_sets; set_idx++) {
    for (int left_idx = blank_idx; left_idx < num_blanks; left_idx++) {
      letters_left |= (uint64_t)1 << sets[set_idx].letters[left_idx];
    }
  }
  for (uint64_t candidates = letters_left & allowed[blank_idx]; candidates != 0;
       candidates &= candidates - 1) {
    const MachineLetter ml = (MachineLetter)lowest_bit(candidates);
    letters[blank_idx] = ml;
    if (blank_idx + 1 == num_blanks) {
      return true;
    }
    // Move the sets that have this letter to the front, and the letter to this
    // blank's place in them. Each still holds the same letters.
    int num_with_letter = 0;
    for (int set_idx = 0; set_idx < num_sets; set_idx++) {
      WordsmogBlankSet set = sets[set_idx];
      for (int left_idx = blank_idx; left_idx < num_blanks; left_idx++) {
        if (set.letters[left_idx] == ml) {
          set.letters[left_idx] = set.letters[blank_idx];
          set.letters[blank_idx] = ml;
          sets[set_idx] = sets[num_with_letter];
          sets[num_with_letter++] = set;
          break;
        }
      }
    }
    if (letters_from_sets(tiles, allowed, blank_idx + 1, num_with_letter,
                          letters)) {
      return true;
    }
  }
  return false;
}

// Finds letters for the blanks, in board order, that keep the main word valid:
// the lowest there are for each in turn, out of its own allowed letters.
// Returns false when there are none.
static bool lowest_blank_letters(WordsmogTiles *tiles, const uint64_t *allowed,
                                 MachineLetter *letters) {
  bool allow_any_set = true;
  for (int blank_idx = 0; blank_idx < tiles->num_blanks; blank_idx++) {
    if (allowed[blank_idx] == 0) {
      return false;
    }
    allow_any_set &= allowed[blank_idx] == tiles->blank_letters;
  }
  if (tiles->num_blanks == 1) {
    letters[0] = (MachineLetter)lowest_bit(allowed[0]);
    return true;
  }
  if (allow_any_set) {
    memcpy(letters, tiles->lowest_blank_set.letters,
           (size_t)tiles->num_blanks * sizeof(MachineLetter));
    return true;
  }
  return letters_from_sets(tiles, allowed, 0, tiles->num_blank_sets, letters);
}

// Finds letters for blanks on the squares in blank_squares, in board order,
// that keep every word valid: those with the best total adjustment, which is
// written to *adjustment, and then the lowest for each in turn. Returns false
// when there are none.
static bool best_blank_letters(const WordsmogSquare *squares,
                               const int *blank_squares, WordsmogTiles *tiles,
                               MachineLetter *letters, Equity *adjustment) {
  const int num_blanks = tiles->num_blanks;
  bool found = false;
  // Each choice of the blanks that are vowels, where that matters.
  for (uint32_t vowel_blanks = 0; vowel_blanks < (1U << num_blanks);
       vowel_blanks++) {
    uint64_t allowed[WORDSMOG_MAX_TILES] = {0};
    Equity vowel_adjustment = 0;
    bool is_choice = true;
    for (int blank_idx = 0; blank_idx < num_blanks; blank_idx++) {
      const WordsmogSquare *square = &squares[blank_squares[blank_idx]];
      const bool takes_vowel = ((vowel_blanks >> blank_idx) & 1U) != 0;
      allowed[blank_idx] = square->cross_set & tiles->blank_letters;
      if (square->vowel_adjustment != 0) {
        allowed[blank_idx] &= takes_vowel ? tiles->vowels : ~tiles->vowels;
        vowel_adjustment += takes_vowel ? square->vowel_adjustment : 0;
      } else if (takes_vowel) {
        is_choice = false;
      }
    }
    MachineLetter choice_letters[WORDSMOG_MAX_TILES];
    if (!is_choice || (found && vowel_adjustment < *adjustment) ||
        !lowest_blank_letters(tiles, allowed, choice_letters)) {
      continue;
    }
    const size_t num_bytes = (size_t)num_blanks * sizeof(MachineLetter);
    if (!found || vowel_adjustment > *adjustment ||
        memcmp(choice_letters, letters, num_bytes) < 0) {
      found = true;
      *adjustment = vowel_adjustment;
      memcpy(letters, choice_letters, num_bytes);
    }
  }
  return found;
}

// ----- the best arrangement -------------------------------------------------

// Whether the candidate beats the best so far: a higher key, or the same key
// and lower tiles in board order.
static bool arrangement_beats(int64_t key, const WordsmogArrangement *candidate,
                              int num_squares, bool have_best, int64_t best_key,
                              const WordsmogArrangement *best) {
  if (!have_best || key != best_key) {
    return !have_best || key > best_key;
  }
  return memcmp(candidate->tiles, best->tiles,
                (size_t)num_squares * sizeof(MachineLetter)) < 0;
}

// Removes one copy of value from scores, highest first, keeping the order.
static void remove_score(Equity *scores, int num_scores, Equity value) {
  int score_idx = 0;
  while (scores[score_idx] != value) {
    score_idx++;
  }
  for (; score_idx < num_scores - 1; score_idx++) {
    scores[score_idx] = scores[score_idx + 1];
  }
}

// The best arrangement without the DP, when the squares have no vowel
// adjustments. Then the best arrangements are those that reach
// wordsmog_score_bound, if any does: the comonotone ones, in which no square
// holds a lower score than a square with a lower coefficient. So each square in
// board order takes a tile whose score lies between the remaining tiles' scores
// at the ranks of the remaining squares that share its coefficient: the lowest
// letter its cross set allows, or else a blank. When that never gets stuck, the
// arrangement is comonotone, and it is the lowest in board order, since at each
// square every best arrangement with the same tiles before it puts one of the
// tiles considered there. Of several blanks each must be on a square that
// allows every letter a blank can be, so that the lowest set fits wherever they
// are. Returns false when it gets stuck, leaving the DP to decide.
static bool greedy_arrangement(const WordsmogSquare *squares, int num_squares,
                               const WordsmogTiles *tiles,
                               WordsmogArrangement *best) {
  Equity remaining_scores[WORDSMOG_MAX_TILES];
  memcpy(remaining_scores, tiles->descending_scores, sizeof(remaining_scores));
  int counts[WORDSMOG_MAX_TILES];
  memcpy(counts, tiles->counts, sizeof(counts));
  int num_blanks_placed = 0;
  best->score = 0;
  best->adjustment = 0;
  for (int square_idx = 0; square_idx < num_squares; square_idx++) {
    const WordsmogSquare *square = &squares[square_idx];
    int num_above = 0;
    int num_level = 0;
    for (int later_idx = square_idx; later_idx < num_squares; later_idx++) {
      num_above += squares[later_idx].coefficient > square->coefficient;
      num_level += squares[later_idx].coefficient == square->coefficient;
    }
    const Equity highest = remaining_scores[num_above];
    const Equity lowest = remaining_scores[num_above + num_level - 1];
    Equity score = 0;
    bool placed = false;
    for (int letter_idx = 0; letter_idx < tiles->num_letters; letter_idx++) {
      score = tiles->scores[letter_idx];
      if (counts[letter_idx] == 0 || score > highest || score < lowest ||
          !natural_allowed(square, tiles, letter_idx)) {
        continue;
      }
      counts[letter_idx]--;
      best->tiles[square_idx] = tiles->letters[letter_idx];
      placed = true;
      break;
    }
    if (!placed) {
      score = tiles->blank_score;
      const uint64_t allowed = square->cross_set & tiles->blank_letters;
      if (num_blanks_placed == tiles->num_blanks || score > highest ||
          score < lowest || allowed == 0 ||
          (tiles->num_blanks > 1 && allowed != tiles->blank_letters)) {
        return false;
      }
      best->tiles[square_idx] = get_blanked_machine_letter(
          tiles->num_blanks == 1
              ? (MachineLetter)lowest_bit(allowed)
              : tiles->lowest_blank_set.letters[num_blanks_placed]);
      num_blanks_placed++;
    }
    best->score += score * square->coefficient;
    remove_score(remaining_scores, num_squares - square_idx, score);
  }
  return true;
}

// Whether no square has a vowel adjustment, which only the opening move has.
static bool no_vowel_adjustments(const WordsmogSquare *squares,
                                 int num_squares) {
  for (int square_idx = 0; square_idx < num_squares; square_idx++) {
    if (squares[square_idx].vowel_adjustment != 0) {
      return false;
    }
  }
  return true;
}

// Sets square_tiles[square] to the tiles, numbered with each letter's copies in
// order and then the blanks, that the square's cross set allows. Returns false
// when a square allows none of them.
static bool allowed_tiles(const WordsmogSquare *squares, int num_squares,
                          const WordsmogTiles *tiles, uint32_t *square_tiles) {
  for (int square_idx = 0; square_idx < num_squares; square_idx++) {
    const WordsmogSquare *square = &squares[square_idx];
    uint32_t allowed = 0;
    int tile_idx = 0;
    for (int letter_idx = 0; letter_idx < tiles->num_letters; letter_idx++) {
      const uint32_t copies = (1U << tiles->counts[letter_idx]) - 1;
      if (natural_allowed(square, tiles, letter_idx)) {
        allowed |= copies << tile_idx;
      }
      tile_idx += tiles->counts[letter_idx];
    }
    if ((square->cross_set & tiles->blank_letters) != 0) {
      allowed |= ((1U << tiles->num_blanks) - 1) << tile_idx;
    }
    if (allowed == 0) {
      return false;
    }
    square_tiles[square_idx] = allowed;
  }
  return true;
}

// Finds square_idx a tile among those not yet visited, moving the squares
// already matched to other tiles as needed: one augmenting path.
static bool match_square(const uint32_t *square_tiles, int square_idx,
                         uint32_t *visited, int *tile_squares) {
  for (uint32_t candidates = square_tiles[square_idx] & ~*visited;
       candidates != 0; candidates &= candidates - 1) {
    const int tile_idx = lowest_bit(candidates);
    if (((*visited >> tile_idx) & 1U) != 0) {
      continue;
    }
    *visited |= 1U << tile_idx;
    if (tile_squares[tile_idx] < 0 ||
        match_square(square_tiles, tile_squares[tile_idx], visited,
                     tile_squares)) {
      tile_squares[tile_idx] = square_idx;
      return true;
    }
  }
  return false;
}

// Whether each square can take a different tile it allows. If not, no
// arrangement is legal. With at most one blank, if so, one is.
static bool tiles_can_match(const uint32_t *square_tiles, int num_squares) {
  int tile_squares[WORDSMOG_MAX_TILES];
  for (int tile_idx = 0; tile_idx < num_squares; tile_idx++) {
    tile_squares[tile_idx] = -1;
  }
  for (int square_idx = 0; square_idx < num_squares; square_idx++) {
    uint32_t visited = 0;
    if (!match_square(square_tiles, square_idx, &visited, tile_squares)) {
      return false;
    }
  }
  return true;
}

// The squares in board order, those with higher coefficients first.
static void sort_squares(const WordsmogSquare *squares, int num_squares,
                         int *descending_squares) {
  for (int square_idx = 0; square_idx < num_squares; square_idx++) {
    int insert_idx = square_idx;
    while (insert_idx > 0 &&
           squares[descending_squares[insert_idx - 1]].coefficient <
               squares[square_idx].coefficient) {
      descending_squares[insert_idx] = descending_squares[insert_idx - 1];
      insert_idx--;
    }
    descending_squares[insert_idx] = square_idx;
  }
}

// An upper bound on the key of every arrangement with its blanks on the squares
// in the bitset blanks: the natural tiles where they score the most, and no
// adjustment.
static int64_t blank_choice_bound(const WordsmogSquare *squares,
                                  int num_squares,
                                  const int *descending_squares,
                                  uint32_t blanks, const WordsmogTiles *tiles) {
  Equity score = 0;
  int natural_idx = 0;
  for (int order_idx = 0; order_idx < num_squares; order_idx++) {
    const int square_idx = descending_squares[order_idx];
    const Equity tile_score =
        ((blanks >> square_idx) & 1U) != 0
            ? tiles->blank_score
            : tiles->descending_natural_scores[natural_idx++];
    score += tile_score * squares[square_idx].coefficient;
  }
  return wordsmog_key(score, 0);
}

// Starts arrangement with the blanks on the squares in the bitset blanks, as
// the best letters for them there. Returns false when there are none.
static bool place_blanks(const WordsmogSquare *squares, int num_squares,
                         uint32_t blanks, WordsmogTiles *tiles,
                         WordsmogArrangement *arrangement) {
  arrangement->score = 0;
  arrangement->adjustment = 0;
  if (blanks == 0) {
    return true;
  }
  int blank_squares[WORDSMOG_MAX_TILES] = {0};
  int num_blanks = 0;
  for (int square_idx = 0; square_idx < num_squares; square_idx++) {
    if (((blanks >> square_idx) & 1U) != 0) {
      blank_squares[num_blanks++] = square_idx;
    }
  }
  MachineLetter letters[WORDSMOG_MAX_TILES];
  if (!best_blank_letters(squares, blank_squares, tiles, letters,
                          &arrangement->adjustment)) {
    return false;
  }
  for (int blank_idx = 0; blank_idx < num_blanks; blank_idx++) {
    const int square_idx = blank_squares[blank_idx];
    arrangement->tiles[square_idx] =
        get_blanked_machine_letter(letters[blank_idx]);
    arrangement->score += tiles->blank_score * squares[square_idx].coefficient;
  }
  return true;
}

// Finds the best arrangement with the blanks on the squares in the bitset
// blanks. Returns its key, or WORDSMOG_NO_KEY when none is legal.
static int64_t arrange_around_blanks(const WordsmogSquare *squares,
                                     int num_squares, uint32_t blanks,
                                     WordsmogTiles *tiles,
                                     WordsmogArrangement *arrangement) {
  if (!place_blanks(squares, num_squares, blanks, tiles, arrangement)) {
    return WORDSMOG_NO_KEY;
  }
  int natural_squares[WORDSMOG_MAX_TILES] = {0};
  int num_natural = 0;
  for (int square_idx = 0; square_idx < num_squares; square_idx++) {
    if (((blanks >> square_idx) & 1U) == 0) {
      natural_squares[num_natural++] = square_idx;
    }
  }
  int64_t best[WORDSMOG_MAX_TILES + 1][WORDSMOG_MAX_STATES];
  if (natural_dp(squares, natural_squares, num_natural, tiles, best) ==
      WORDSMOG_NO_KEY) {
    return WORDSMOG_NO_KEY;
  }
  natural_reconstruct(squares, natural_squares, num_natural, tiles, best,
                      arrangement);
  return wordsmog_key(arrangement->score, arrangement->adjustment);
}

bool wordsmog_best_arrangement(const WordsmogSquare *squares, int num_squares,
                               WordsmogTiles *tiles,
                               WordsmogArrangement *best) {
  assert(num_squares <= WORDSMOG_MAX_TILES);
  // Most placements are settled without the DP: many allow no arrangement, and
  // in many the greedy arrangement reaches the score bound.
  uint32_t square_tiles[WORDSMOG_MAX_TILES];
  if (!allowed_tiles(squares, num_squares, tiles, square_tiles)) {
    return false;
  }
  if (no_vowel_adjustments(squares, num_squares) &&
      greedy_arrangement(squares, num_squares, tiles, best)) {
    return true;
  }
  if (!tiles_can_match(square_tiles, num_squares)) {
    return false;
  }
  if (tiles->num_states == 0) {
    build_states(tiles);
  }
  int descending_squares[WORDSMOG_MAX_TILES];
  sort_squares(squares, num_squares, descending_squares);
  // The squares that a blank may take.
  uint32_t allow_blank = 0;
  for (int square_idx = 0; square_idx < num_squares; square_idx++) {
    if ((squares[square_idx].cross_set & tiles->blank_letters) != 0) {
      allow_blank |= 1U << square_idx;
    }
  }
  bool have_best = false;
  int64_t best_key = WORDSMOG_NO_KEY;
  for (uint32_t blanks = 0; blanks < (1U << num_squares); blanks++) {
    if ((blanks & ~allow_blank) != 0 ||
        bit_count(blanks) != tiles->num_blanks ||
        (have_best &&
         blank_choice_bound(squares, num_squares, descending_squares, blanks,
                            tiles) < best_key)) {
      continue;
    }
    WordsmogArrangement candidate;
    const int64_t key =
        arrange_around_blanks(squares, num_squares, blanks, tiles, &candidate);
    if (key != WORDSMOG_NO_KEY &&
        arrangement_beats(key, &candidate, num_squares, have_best, best_key,
                          best)) {
      *best = candidate;
      best_key = key;
      have_best = true;
    }
  }
  return have_best;
}

// ----- every arrangement ----------------------------------------------------

// A search of every order of the natural tiles on the squares that the blanks
// leave.
typedef struct OrderSearch {
  const WordsmogSquare *squares;
  int num_squares;
  uint32_t blanks;
  const WordsmogTiles *tiles;
  Equity min_score;
  wordsmog_visit_t visit;
  void *context;
  // The tiles not yet placed, by letter.
  int counts[WORDSMOG_MAX_TILES];
  // With the blanks' tiles, score and adjustment, and those of the natural
  // tiles placed so far.
  WordsmogArrangement arrangement;
} OrderSearch;

// Tries every tile on each square from square_idx on.
static void search_orders(OrderSearch *search, int square_idx) {
  while (((search->blanks >> square_idx) & 1U) != 0) {
    square_idx++;
  }
  WordsmogArrangement *arrangement = &search->arrangement;
  if (square_idx == search->num_squares) {
    if (arrangement->score >= search->min_score) {
      search->visit(search->context, arrangement);
    }
    return;
  }
  const WordsmogSquare *square = &search->squares[square_idx];
  const WordsmogTiles *tiles = search->tiles;
  for (int letter_idx = 0; letter_idx < tiles->num_letters; letter_idx++) {
    if (search->counts[letter_idx] == 0 ||
        !natural_allowed(square, tiles, letter_idx)) {
      continue;
    }
    const MachineLetter ml = tiles->letters[letter_idx];
    const Equity score = tiles->scores[letter_idx] * square->coefficient;
    const Equity adjustment =
        is_vowel(tiles, ml) ? square->vowel_adjustment : 0;
    search->counts[letter_idx]--;
    arrangement->tiles[square_idx] = ml;
    arrangement->score += score;
    arrangement->adjustment += adjustment;
    search_orders(search, square_idx + 1);
    arrangement->score -= score;
    arrangement->adjustment -= adjustment;
    search->counts[letter_idx]++;
  }
}

// The best of the arrangements visited so far.
typedef struct BestVisited {
  int num_squares;
  bool found;
  int64_t key;
  WordsmogArrangement *arrangement;
} BestVisited;

static void keep_best(void *context, const WordsmogArrangement *arrangement) {
  BestVisited *best = context;
  const int64_t key = wordsmog_key(arrangement->score, arrangement->adjustment);
  if (arrangement_beats(key, arrangement, best->num_squares, best->found,
                        best->key, best->arrangement)) {
    *best->arrangement = *arrangement;
    best->key = key;
    best->found = true;
  }
}

bool wordsmog_best_arrangement_scoring(const WordsmogSquare *squares,
                                       int num_squares, WordsmogTiles *tiles,
                                       Equity min_score,
                                       WordsmogArrangement *best) {
  if (no_vowel_adjustments(squares, num_squares)) {
    return false;
  }
  // Without the adjustments the best arrangement is one that scores the most.
  WordsmogSquare plain_squares[WORDSMOG_MAX_TILES];
  for (int square_idx = 0; square_idx < num_squares; square_idx++) {
    plain_squares[square_idx] = squares[square_idx];
    plain_squares[square_idx].vowel_adjustment = 0;
  }
  if (!wordsmog_best_arrangement(plain_squares, num_squares, tiles, best) ||
      best->score < min_score) {
    return false;
  }
  BestVisited best_visited = {.num_squares = num_squares, .arrangement = best};
  OrderSearch search = {.squares = squares,
                        .num_squares = num_squares,
                        .tiles = tiles,
                        .min_score = min_score,
                        .visit = keep_best,
                        .context = &best_visited};
  memcpy(search.counts, tiles->counts, sizeof(search.counts));
  for (uint32_t blanks = 0; blanks < (1U << num_squares); blanks++) {
    if (bit_count(blanks) == tiles->num_blanks &&
        place_blanks(squares, num_squares, blanks, tiles,
                     &search.arrangement)) {
      search.blanks = blanks;
      search_orders(&search, 0);
    }
  }
  assert(best_visited.found);
  return true;
}

// Tries every way for the blanks on the squares from square_idx on to stand for
// the letters left of a set, and every order of the natural tiles with each.
// letters_left has how many there are left of each letter.
static void search_blank_letters(OrderSearch *search, int square_idx,
                                 uint8_t *letters_left) {
  while (square_idx < search->num_squares &&
         ((search->blanks >> square_idx) & 1U) == 0) {
    square_idx++;
  }
  if (square_idx == search->num_squares) {
    search_orders(search, 0);
    return;
  }
  const WordsmogSquare *square = &search->squares[square_idx];
  const WordsmogTiles *tiles = search->tiles;
  WordsmogArrangement *arrangement = &search->arrangement;
  for (uint64_t letters = square->cross_set & tiles->blank_letters;
       letters != 0; letters &= letters - 1) {
    const int ml = lowest_bit(letters);
    if (letters_left[ml] == 0) {
      continue;
    }
    const Equity score = tiles->blank_score * square->coefficient;
    const Equity adjustment =
        is_vowel(tiles, (MachineLetter)ml) ? square->vowel_adjustment : 0;
    letters_left[ml]--;
    arrangement->tiles[square_idx] =
        get_blanked_machine_letter((MachineLetter)ml);
    arrangement->score += score;
    arrangement->adjustment += adjustment;
    search_blank_letters(search, square_idx + 1, letters_left);
    arrangement->score -= score;
    arrangement->adjustment -= adjustment;
    letters_left[ml]++;
  }
}

void wordsmog_visit_arrangements(const WordsmogSquare *squares, int num_squares,
                                 const WordsmogTiles *tiles, Equity min_score,
                                 wordsmog_visit_t visit, void *context) {
  OrderSearch search = {.squares = squares,
                        .num_squares = num_squares,
                        .tiles = tiles,
                        .min_score = min_score,
                        .visit = visit,
                        .context = context};
  memcpy(search.counts, tiles->counts, sizeof(search.counts));
  uint8_t letters_left[MACHINE_LETTER_MAX_VALUE] = {0};
  for (uint32_t blanks = 0; blanks < (1U << num_squares); blanks++) {
    if (bit_count(blanks) != tiles->num_blanks) {
      continue;
    }
    search.blanks = blanks;
    if (tiles->num_blanks <= 1) {
      // Any of the letters does.
      memset(letters_left, 1, sizeof(letters_left));
      search_blank_letters(&search, 0, letters_left);
      continue;
    }
    for (int set_idx = 0; set_idx < tiles->num_blank_sets; set_idx++) {
      const WordsmogBlankSet *set = &tiles->blank_sets[set_idx];
      memset(letters_left, 0, sizeof(letters_left));
      for (int blank_idx = 0; blank_idx < tiles->num_blanks; blank_idx++) {
        letters_left[set->letters[blank_idx]]++;
      }
      search_blank_letters(&search, 0, letters_left);
    }
  }
}

#endif // MAGPIE_BIG
