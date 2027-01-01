#ifndef IF_ONLY_STRING_H
#define IF_ONLY_STRING_H

#include "../ent/board.h"
#include "../ent/game.h"
#include "../ent/game_history.h"
#include "../ent/if_only_move.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../util/string_util.h"
#include <stdbool.h>
#include <stddef.h>

// Writing If Only's notation (see ent/if_only_notation.h, which reads it). The
// callers write the moves and boards of every variant: for one without a fake
// blank or a swap these add nothing, and in the normal build they compile to
// nothing.

#ifdef MAGPIE_BIG

// The swap that starts a move, if it has one: "@J8 ", or "@j8 " for UCGI.
void string_builder_add_if_only_swap(StringBuilder *sb, IfOnlyMove if_only,
                                     bool is_ucgi);
// The same for the move of a game event.
void string_builder_add_if_only_event_swap(StringBuilder *sb,
                                           const GameEvent *event);
// After the tiles of an If Only game's placement: the entries of the blanks it
// plays, as "/?J", if it plays any.
void string_builder_add_if_only_blanks(StringBuilder *sb, const Move *move,
                                       const LetterDistribution *ld);
// After a CGP's last row: the entries of the board's blanks, as "/?J", if it
// has a fake one.
void string_builder_add_if_only_board_blanks(StringBuilder *sb,
                                             const Game *game);
// The same into dest at pos. Returns the position after them.
size_t append_if_only_board_blanks(char *dest, size_t dest_size, size_t pos,
                                   const Game *game);

#else

static inline void string_builder_add_if_only_swap(StringBuilder *sb,
                                                   IfOnlyMove if_only,
                                                   bool is_ucgi) {
  (void)sb;
  (void)if_only;
  (void)is_ucgi;
}

static inline void
string_builder_add_if_only_event_swap(StringBuilder *sb,
                                      const GameEvent *event) {
  (void)sb;
  (void)event;
}

static inline void
string_builder_add_if_only_blanks(StringBuilder *sb, const Move *move,
                                  const LetterDistribution *ld) {
  (void)sb;
  (void)move;
  (void)ld;
}

static inline void string_builder_add_if_only_board_blanks(StringBuilder *sb,
                                                           const Game *game) {
  (void)sb;
  (void)game;
}

static inline size_t append_if_only_board_blanks(char *dest, size_t dest_size,
                                                 size_t pos, const Game *game) {
  (void)dest;
  (void)dest_size;
  (void)game;
  return pos;
}

#endif // MAGPIE_BIG

// What is wrong with a play that has a flip and scores too little for one, as
// it is listed with the phonies that a play forms.
static inline void string_builder_add_if_only_short_flip(StringBuilder *sb) {
  string_builder_add_formatted_string(
      sb, "a tile upside down in a play under %d", IF_ONLY_MIN_FLIP_SCORE);
}

// The letter at (row, col) of the board that the move is played on, where the
// swap that starts the move has turned a fake blank into a real tile.
static inline MachineLetter if_only_get_letter_after_swap(const Move *move,
                                                          const Board *board,
                                                          int row, int col) {
  const IfOnlyMove if_only = move_get_if_only(move);
  if (if_only_move_has_swap(if_only) && row == if_only.swap_row &&
      col == if_only.swap_col) {
    return if_only.swap_given_tile;
  }
  return board_get_letter(board, row, col);
}

#endif
