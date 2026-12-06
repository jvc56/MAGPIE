#ifndef OPENING_FIXTURE_H
#define OPENING_FIXTURE_H

#include "../src/ent/board.h"
#include "../src/ent/game.h"
#include "../src/ent/rack_info_table.h"
#include "../src/impl/config.h"
#include <stddef.h>
#include <stdint.h>

// The english_ab distribution (A and B only, no blanks) has eight full racks,
// so a fixture can give every one a play: words of CSW21_ab (the CSW21 words
// of A and B) played across from the start square, an exchange and a pass.
// The lexicon's wordmap is small, so a rack info table builds in moments.
enum { OPENING_FIXTURE_RACKS = 8, OPENING_FIXTURE_NO_OVERRIDE = -1 };

extern const char *const opening_fixture_racks[OPENING_FIXTURE_RACKS];

// The word each rack plays, or NULL for the exchange of three B's, or "" for
// a pass.
extern const char *const opening_fixture_words[OPENING_FIXTURE_RACKS];

// A temporary data directory with lexica/ and books/, searched before the
// test data.
typedef struct OpeningsDir {
  char *dir;
  char *data_paths;
  char *openings_filename;
} OpeningsDir;

// "8H" on the standard 15x15 board: the start square, across.
char *opening_fixture_start_square(const Board *board);

// The rack's play as an openings file writes it.
char *opening_fixture_play(const Board *board, int rack_idx);

// The rack's play as move validation reads it.
char *opening_fixture_move_string(const Board *board, int rack_idx);

// An openings file for the fixture. `override_idx`'s line, unless it is
// OPENING_FIXTURE_NO_OVERRIDE, is `override_line` instead (nothing when that
// is NULL); `extra` follows the plays; `variant` NULL leaves out the variant.
char *opening_fixture_openings(const Board *board, int header_racks,
                               const char *variant, int override_idx,
                               const char *override_line, const char *extra);

void opening_fixture_write_file(const char *filename, const char *contents);

// The whole file, and its size in `size`.
uint8_t *opening_fixture_read_bytes(const char *filename, size_t *size);

void opening_fixture_write_bytes(const char *filename, const uint8_t *bytes,
                                 size_t size);

void openings_dir_create(OpeningsDir *openings_dir);
void openings_dir_destroy(OpeningsDir *openings_dir);

// A config for CSW21_ab on english_ab, with `extra` settings.
Config *opening_fixture_config_create(const OpeningsDir *openings_dir,
                                      const char *extra);

char *opening_fixture_rit_filename(const OpeningsDir *openings_dir,
                                   const char *name);

// The english_ab table for CSW21_ab and its leaves, without openings.
RackInfoTable *opening_fixture_make_table(const OpeningsDir *openings_dir,
                                          const Game *game);

void opening_fixture_draw_rack(const Game *game, const char *rack_string);

// Runs `command`, returning what it printed. The caller frees.
char *opening_fixture_exec(Config *config, const char *command);

#endif
