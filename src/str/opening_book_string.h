#ifndef OPENING_BOOK_STRING_H
#define OPENING_BOOK_STRING_H

#include "../ent/game.h"
#include "../ent/move.h"
#include "../ent/opening_book.h"
#include <stdbool.h>

// The opening book's record for the rack on turn, as rgs shows a sim's
// results: a header saying what the book pooled, then the table of its plays
// (Move, Lv, Sc, BU, Wp, StEq, It, Vt and each ply's score and bingo%).
// `move_list` holds the record's plays, decoded and in the record's order,
// with the rack they were played from. In UCGI format the rows have the sim
// table's UCGI columns, with "-" for the standard errors, standard
// deviations and sim equity the book does not have. `game_board_string`,
// when given, is printed beside the human-readable table.
char *opening_book_record_get_string(const Game *game, const OpeningBook *book,
                                     const OpeningBookRecord *record,
                                     const MoveList *move_list,
                                     int max_num_display_plays,
                                     int max_num_display_plies,
                                     bool use_ucgi_format, bool show_bu,
                                     const char *game_board_string);

#endif
