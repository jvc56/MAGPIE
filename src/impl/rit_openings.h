#ifndef RIT_OPENINGS_H
#define RIT_OPENINGS_H

#include "../ent/game.h"
#include "../ent/move.h"
#include "../ent/rack_info_table.h"
#include "../util/io_util.h"
#include <stdbool.h>

// The best opening play of each full rack, kept in a rack info table's
// openings section (rack_info_table.h) so that autoplay can play it on turn 0
// without generating or simulating anything.
//
// The plays come from an openings file, data/books/<lexicon>.openings.tsv,
// which MAGPIE-DATA's opening_book.py writes from simulations of every full
// rack on the empty board:
//
//   # format magpie-openings
//   # version 1
//   # lexicon CSW24
//   # letter_distribution english
//   # layout standard15
//   # bingo_bonus 50
//   # variant classic
//   # rack_size 7
//   # racks 3199724
//   # rule pooled-blended-utility
//   # source_job <id>
//   ...
//   ??AABCP<TAB>8D PAyBACk
//   VWWXYYZ<TAB>(exch VWWY)
//   EIITTTV<TAB>pass
//
// The header is `# key value` lines; every key above is required, and other
// keys are ignored. Then one line per rack, `rack<TAB>play`, the play in the
// notation MAGPIE prints (an exchange as "(exch TILES)").

// Reads the openings file `openings_filename` and attaches its plays to
// `rit`, replacing any it had. Every play is checked on an empty board of the
// lexicon, letter distribution, layout, bingo bonus and variant the header
// names, all loaded from `data_paths`: a play that is not a legal play of
// its rack there (a phony, a misplaced first play, tiles not on the rack) is
// an error that names its line, and so is a rack the table lacks or a rack
// given twice. A table that records its lexicon's word graph must be of the
// header's lexicon, and a table that predates the inputs trailer
// (RIT_FIRST_VERSION_WITH_INPUTS) cannot hold openings. Returns the number
// of plays attached. On error the table is left as it was.
int rit_openings_attach(RackInfoTable *rit, const char *data_paths,
                        const char *openings_filename, ErrorStack *error_stack);

// The source hash (RitOpeningsInfo.source_hash) that attaching the openings
// file `openings_filename` records, or 0 with an error pushed when it cannot
// be read: a table that already records it holds that file's plays.
uint64_t rit_openings_file_source_hash(const char *openings_filename,
                                       ErrorStack *error_stack);

// Whether `rit`'s openings were made for player `player_index` of `game`:
// the same word graph, board layout, bingo bonus and variant. False for a
// table without openings. This hashes the word graph and the board, so a
// caller checks once when it sets a game up, not on every turn.
bool rit_openings_match_game(const RackInfoTable *rit, const Game *game,
                             int player_index);

// Sets `move` to the opening the table holds for the rack of player
// `player_index`, with the play's score plus the player's leave value as its
// equity (a pass's is EQUITY_PASS_VALUE), and returns true; returns false,
// leaving `move` alone, when the board is not empty, the rack is not full or
// the table has no play for it. Only for a table that rit_openings_match_game
// accepted for this game.
bool rit_openings_get_move(const RackInfoTable *rit, const Game *game,
                           int player_index, Move *move);

#endif
