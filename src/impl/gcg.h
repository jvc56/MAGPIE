
#ifndef GCG_H
#define GCG_H

#include "../def/game_history_defs.h"
#include "../ent/game_history.h"
#include "../util/io_util.h"

typedef struct GCGParser GCGParser;

GCGParser *gcg_parser_create(const char *gcg_string, GameHistory *game_history,
                             const char *existing_p0_lexicon,
                             ErrorStack *error_stack);
void gcg_parser_destroy(GCGParser *gcg_parser);

void parse_gcg_settings(GCGParser *gcg_parser, ErrorStack *error_stack);
// Parses the GCG's events and plays them through to validate them. A play
// whose recorded score isn't the board's is kept as recorded, or with
// GCG_SCORES_STRICT, refused.
void parse_gcg_events(GCGParser *gcg_parser, Game *game, gcg_scores_t scores,
                      ErrorStack *error_stack);
void string_builder_add_gcg(StringBuilder *gcg_sb, const LetterDistribution *ld,
                            const GameHistory *game_history,
                            bool star_last_played_move);
void write_gcg(const char *gcg_filename, const LetterDistribution *ld,
               const GameHistory *game_history, ErrorStack *error_stack);

// MAGPIE's name for the board layout that a GCG names, which is the same but
// for the standard boards'. The caller frees it.
char *get_internal_board_layout_name(const char *board_layout_name);

#endif
