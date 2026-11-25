#include "eqnet_features.h"

#include "../src/def/rack_defs.h"
#include "../src/ent/bonus_square.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// How many of rack's tiles cross_set admits (a blank fits any square that
// admits some letter), and their face score.
static void eqnet_fit(const LetterDistribution *ld, uint64_t cross_set,
                      const Rack *rack, double *count, double *score) {
  *count = 0;
  *score = 0;
  bool any = false;
  for (int ml = 1; ml < ld_get_size(ld); ml++) {
    if ((cross_set >> ml) & 1) {
      any = true;
      const int held = rack_get_letter(rack, (MachineLetter)ml);
      *count += held;
      *score += held * (double)ld_get_score(ld, (MachineLetter)ml) / 1000.0;
    }
  }
  if (any) {
    *count += rack_get_letter(rack, BLANK_MACHINE_LETTER);
  }
}

// Hook features of the squares whose cross set the move changed: every empty
// square after the move, in either direction, whose cross set differs from
// the one before it. Summed over those squares:
//   0 squares changed
//   1 unseen tiles admitted before the move
//   2 unseen tiles admitted after
//   3 face score of the unseen tiles admitted after
//   4 unseen tiles admitted after, times (letter multiplier - 1)
//   5 unseen tiles admitted after on word-multiplier squares
//   6 hooks opened for the unseen tiles (none admitted before, some after)
//   7 hooks closed for them (some before, none after)
//   8 leave tiles admitted after
//   9 leave tiles admitted after on premium squares
//  10 squares only the leave can fill (leave admitted, no unseen)
//  11 squares only the unseen tiles can fill
//  12 face score of the unseen tiles admitted after, times the word
//     multiplier, on premium squares
// and the scores of the hooking words (the cross word a tile there makes:
// the cross score plus the tile's score times the letter multiplier, all
// times the word multiplier; a blank scores 0):
//  13 the best an unseen tile makes, summed over the squares
//  14 the sum over the unseen tiles admitted (each tile counted)
//  15 the best an unseen tile makes on any one square
//  16 the best a leave tile makes on any one square
//  17 the sum over the leave tiles admitted
void eqnet_hook_features(const Board *pre, const Board *post,
                         const LetterDistribution *ld, const Rack *unseen,
                         const Rack *leave, double *hook) {
  memset(hook, 0, EQNET_HOOK_FEATURES * sizeof(double));
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      if (!board_is_empty(post, row, col)) {
        continue;
      }
      const BonusSquare bonus = board_get_bonus_square(post, row, col);
      const int letter_mult = bonus_square_get_letter_multiplier(bonus);
      const int word_mult = bonus_square_get_word_multiplier(bonus);
      const bool premium = letter_mult > 1 || word_mult > 1;
      for (int dir = 0; dir < 2; dir++) {
        const uint64_t before = board_get_cross_set(pre, row, col, dir, 0);
        const uint64_t after = board_get_cross_set(post, row, col, dir, 0);
        if (before == after) {
          continue;
        }
        double unseen_before;
        double unseen_after;
        double unseen_score;
        double leave_after;
        double leave_score;
        eqnet_fit(ld, before, unseen, &unseen_before, &unseen_score);
        eqnet_fit(ld, after, unseen, &unseen_after, &unseen_score);
        eqnet_fit(ld, after, leave, &leave_after, &leave_score);
        hook[0] += 1;
        hook[1] += unseen_before;
        hook[2] += unseen_after;
        hook[3] += unseen_score;
        hook[4] += unseen_after * (letter_mult - 1);
        hook[5] += word_mult > 1 ? unseen_after : 0;
        hook[6] += unseen_before == 0 && unseen_after > 0;
        hook[7] += unseen_before > 0 && unseen_after == 0;
        hook[8] += leave_after;
        hook[9] += premium ? leave_after : 0;
        hook[10] += leave_after > 0 && unseen_after == 0;
        hook[11] += unseen_after > 0 && leave_after == 0;
        hook[12] += premium ? unseen_score * word_mult : 0;
        const double cross_score =
            (double)board_get_cross_score(post, row, col, dir, 0) / 1000.0;
        double best_unseen = -1;
        double best_leave = -1;
        for (int ml = 0; ml < ld_get_size(ld); ml++) {
          const bool fits = ml == BLANK_MACHINE_LETTER
                                ? (after & ~(uint64_t)1) != 0
                                : ((after >> ml) & 1) != 0;
          if (!fits) {
            continue;
          }
          const double tile =
              ml == BLANK_MACHINE_LETTER
                  ? 0
                  : (double)ld_get_score(ld, (MachineLetter)ml) / 1000.0;
          const double word = (cross_score + tile * letter_mult) * word_mult;
          const int unseen_held = rack_get_letter(unseen, (MachineLetter)ml);
          const int leave_held = rack_get_letter(leave, (MachineLetter)ml);
          if (unseen_held > 0 && word > best_unseen) {
            best_unseen = word;
          }
          if (leave_held > 0 && word > best_leave) {
            best_leave = word;
          }
          hook[14] += unseen_held * word;
          hook[17] += leave_held * word;
        }
        if (best_unseen >= 0) {
          hook[13] += best_unseen;
          hook[15] = best_unseen > hook[15] ? best_unseen : hook[15];
        }
        if (best_leave >= 0) {
          hook[16] = best_leave > hook[16] ? best_leave : hook[16];
        }
      }
    }
  }
}

const char *eqnet_pat_setting(void) {
  const char *pat = getenv("EQNET_PAT");
  return pat != NULL ? pat : "auto";
}
