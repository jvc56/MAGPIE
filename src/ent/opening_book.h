#ifndef OPENING_BOOK_H
#define OPENING_BOOK_H

#include "../compat/cmap.h"
#include "../def/letter_distribution_defs.h"
#include "../def/rack_defs.h"
#include "../util/io_util.h"
#include "equity.h"
#include "game.h"
#include "letter_distribution.h"
#include "move.h"
#include "opening_move.h"
#include "rack.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>

// The opening book: what simulating every full rack on the empty board found,
// for `rgs` and the rest to show instead of simulating again. MAGPIE-DATA's
// opening_book.py pools a birdtest opening-rack job into a pooled JSONL file
// (data/books/<lexicon>.pooled.jsonl), and `convert pooled2book` turns that
// into this file, data/books/<lexicon>.obk.
//
// Record i holds the rack whose rank is i (OpeningBookRanker), so the file
// stores no keys. A record holds the plays that the first sim of the rack
// reported, at most OPENING_BOOK_MOVES_PER_RACK, best first by pooled blended
// utility, with their statistics pooled over every sim of the rack. A rack
// the job did not cover has a record with no plays.
//
// File layout, all little-endian:
//
//   OPENING_BOOK_MAGIC (8 bytes)
//   OPENING_BOOK_HEADER_UINT32S uint32s (opening_book_header_key_t)
//   settings_bytes bytes: the pooled file's first line, a JSON object holding
//     the job's settings and where the data came from
//   zero bytes up to header_bytes, a multiple of 8
//   num_racks OpeningBookRecords
//
// Records are all bytes, the multi-byte fields little-endian byte arrays, so
// they are read in place from the mapped file on any host.

#define OPENING_BOOK_MAGIC "MAGPIEOB"

enum {
  OPENING_BOOK_VERSION = 1,
  OPENING_BOOK_MAGIC_BYTES = 8,
  // Average score and bingo% of the first plies after the play.
  OPENING_BOOK_PLIES = 2,
  OPENING_BOOK_MOVES_PER_RACK = 10,
  OPENING_BOOK_HEADER_ALIGNMENT = 8,
  // A ply's two statistics, each two bytes.
  OPENING_BOOK_PLY_BYTES = 4,
  OPENING_BOOK_MOVE_UNPADDED_BYTES =
      OPENING_MOVE_BYTES + 4 + 2 + 2 + 4 +
      OPENING_BOOK_PLIES * OPENING_BOOK_PLY_BYTES + 1,
  // Padded to a multiple of 4; never zero, since C has no empty arrays.
  OPENING_BOOK_MOVE_PAD_BYTES = 4 - (OPENING_BOOK_MOVE_UNPADDED_BYTES % 4),
  OPENING_BOOK_MOVE_BYTES =
      OPENING_BOOK_MOVE_UNPADDED_BYTES + OPENING_BOOK_MOVE_PAD_BYTES,
  OPENING_BOOK_RECORD_HEADER_BYTES = 8,
  OPENING_BOOK_RECORD_BYTES =
      OPENING_BOOK_RECORD_HEADER_BYTES +
      OPENING_BOOK_MOVES_PER_RACK * OPENING_BOOK_MOVE_BYTES,
  // OpeningBookRecord.flags
  OPENING_BOOK_FLAG_NO_CONSENSUS = 1,
  // The largest value of the 16-bit fixed-point fields.
  OPENING_BOOK_FIXED_MAX = 0xFFFF,
  // Average scores are stored in hundredths of a point.
  OPENING_BOOK_SCORE_UNITS = 100,
};

// The header's uint32s, in order.
typedef enum {
  OPENING_BOOK_HEADER_VERSION,
  OPENING_BOOK_HEADER_HEADER_BYTES,
  OPENING_BOOK_HEADER_RACK_SIZE,
  OPENING_BOOK_HEADER_BOARD_DIM,
  OPENING_BOOK_HEADER_PLIES,
  OPENING_BOOK_HEADER_MOVES_PER_RACK,
  OPENING_BOOK_HEADER_RECORD_BYTES,
  OPENING_BOOK_HEADER_NUM_RACKS,
  OPENING_BOOK_HEADER_NUM_PRESENT,
  OPENING_BOOK_HEADER_KWG_HASH_LO,
  OPENING_BOOK_HEADER_KWG_HASH_HI,
  OPENING_BOOK_HEADER_LAYOUT_HASH_LO,
  OPENING_BOOK_HEADER_LAYOUT_HASH_HI,
  OPENING_BOOK_HEADER_LD_HASH_LO,
  OPENING_BOOK_HEADER_LD_HASH_HI,
  OPENING_BOOK_HEADER_SOURCE_HASH_LO,
  OPENING_BOOK_HEADER_SOURCE_HASH_HI,
  OPENING_BOOK_HEADER_BINGO_BONUS,
  OPENING_BOOK_HEADER_GAME_VARIANT,
  OPENING_BOOK_HEADER_SETTINGS_BYTES,
  OPENING_BOOK_HEADER_UINT32S,
} opening_book_header_key_t;

// One play of a rack and its pooled statistics.
typedef struct OpeningBookMove {
  OpeningMove move;
  // Rollouts over every sim of the rack.
  uint8_t iterations[4];
  // In units of 100/65535 %.
  uint8_t win_pct[2];
  // Blended utility, in units of 1/65535.
  uint8_t utility[2];
  // Static equity (score plus leave value), in millipoints, signed.
  uint8_t equity[4];
  // For each ply: the average score in hundredths of a point, then the
  // bingo% in units of 100/65535 %.
  uint8_t plies[OPENING_BOOK_PLIES][2][2];
  // How many of the rack's sims ranked this play first.
  uint8_t votes;
  uint8_t pad[OPENING_BOOK_MOVE_PAD_BYTES];
} OpeningBookMove;

static_assert(sizeof(OpeningBookMove) == OPENING_BOOK_MOVE_BYTES,
              "OpeningBookMove must have no compiler padding");

typedef struct OpeningBookRecord {
  uint8_t num_sims;
  // The vote: how many sims ranked their top play first, and the runner-up.
  uint8_t top_votes;
  uint8_t runner_up_votes;
  uint8_t flags;
  // How many plays the first sim ranked; it reports only its leaders.
  uint8_t num_ranked[2];
  uint8_t num_moves;
  uint8_t pad;
  OpeningBookMove moves[OPENING_BOOK_MOVES_PER_RACK];
} OpeningBookRecord;

static_assert(sizeof(OpeningBookRecord) == OPENING_BOOK_RECORD_BYTES,
              "OpeningBookRecord must have no compiler padding");

// What a book was made for and from.
typedef struct OpeningBookInfo {
  uint32_t num_racks;
  // Racks with at least one play.
  uint32_t num_present;
  uint64_t kwg_hash;
  // opening_move_board_layout_hash
  uint64_t layout_hash;
  // ld_get_content_fingerprint
  uint64_t ld_hash;
  // FNV-1a of the pooled file's lines
  uint64_t source_hash;
  int32_t bingo_bonus;
  uint32_t game_variant;
} OpeningBookInfo;

// Ranks full racks: the rank of a rack is its position among every rack of
// RACK_SIZE tiles the letter distribution can deal, ordered by their tiles
// sorted by machine letter. ways[ml][size] counts the racks of `size` tiles
// drawn from machine letters ml and up.
typedef struct OpeningBookRanker {
  int dist_size;
  int counts[MAX_ALPHABET_SIZE];
  uint64_t ways[MAX_ALPHABET_SIZE + 1][RACK_SIZE + 1];
} OpeningBookRanker;

void opening_book_ranker_init(OpeningBookRanker *ranker,
                              const LetterDistribution *ld);
uint64_t opening_book_ranker_get_num_racks(const OpeningBookRanker *ranker);
// Sets `rank` and returns true for a rack of RACK_SIZE tiles that the
// distribution can deal; returns false for any other.
bool opening_book_ranker_rank(const OpeningBookRanker *ranker, const Rack *rack,
                              uint32_t *rank);
// Sets `rack` (of the ranker's distribution size) to the rack of rank `rank`,
// which must be less than the number of racks.
void opening_book_ranker_unrank(const OpeningBookRanker *ranker, uint32_t rank,
                                Rack *rack);

typedef struct OpeningBook OpeningBook;

// Loads data/books/<name>.obk from `data_paths`, mapping its records.
OpeningBook *opening_book_create(const char *data_paths, const char *name,
                                 ErrorStack *error_stack);
void opening_book_destroy(OpeningBook *book);

const char *opening_book_get_name(const OpeningBook *book);
const OpeningBookInfo *opening_book_get_info(const OpeningBook *book);
// The pooled file's first line: a JSON object of the job and the pooling.
const char *opening_book_get_settings(const OpeningBook *book);

// Whether the book was made for player `player_index` of `game`: the same
// word graph, letter distribution, board layout, bingo bonus and variant.
// This hashes the word graph, so a caller checks once per setup.
bool opening_book_matches_game(const OpeningBook *book, const Game *game,
                               int player_index);

// The record of the rack of rank `rank`, or NULL when it is out of range or
// the record has no plays.
const OpeningBookRecord *opening_book_get_record(const OpeningBook *book,
                                                 uint32_t rank);

// The record of `rack`, a full rack of a game the book matches, or NULL.
const OpeningBookRecord *opening_book_lookup(const OpeningBook *book,
                                             const LetterDistribution *ld,
                                             const Rack *rack);

int opening_book_record_get_num_moves(const OpeningBookRecord *record);
int opening_book_record_get_num_sims(const OpeningBookRecord *record);
int opening_book_record_get_top_votes(const OpeningBookRecord *record);
int opening_book_record_get_runner_up_votes(const OpeningBookRecord *record);
bool opening_book_record_has_no_consensus(const OpeningBookRecord *record);
int opening_book_record_get_num_ranked(const OpeningBookRecord *record);
const OpeningBookMove *
opening_book_record_get_move(const OpeningBookRecord *record, int move_index);

const OpeningMove *
opening_book_move_get_opening(const OpeningBookMove *book_move);

// Decodes `book_move`'s play into `move`, leaving its equity to the caller,
// and returns true when the tiles it places or exchanges are on `rack`; only
// a corrupt book makes it return false.
bool opening_book_move_decode(const OpeningBookMove *book_move,
                              const Rack *rack, Move *move);
uint32_t opening_book_move_get_iterations(const OpeningBookMove *book_move);
double opening_book_move_get_win_pct(const OpeningBookMove *book_move);
double opening_book_move_get_utility(const OpeningBookMove *book_move);
Equity opening_book_move_get_equity(const OpeningBookMove *book_move);
double opening_book_move_get_ply_score(const OpeningBookMove *book_move,
                                       int ply_index);
double opening_book_move_get_ply_bingo_pct(const OpeningBookMove *book_move,
                                           int ply_index);
int opening_book_move_get_votes(const OpeningBookMove *book_move);

// Fills `book_move`'s statistics. Returns false, leaving them unset, for a
// value its field cannot hold: a percentage outside 0 to 100, a utility
// outside 0 to 1, an average score outside 0 to 655.35, an equity outside
// int32 millipoints, or more than 255 votes.
bool opening_book_move_set_stats(
    OpeningBookMove *book_move, uint32_t iterations, double win_pct,
    double utility, double equity_points,
    const double ply_scores[OPENING_BOOK_PLIES],
    const double ply_bingo_pcts[OPENING_BOOK_PLIES], int votes);

// Writes a book of info->num_racks records to `filename`.
void opening_book_write(const char *filename, const OpeningBookInfo *info,
                        const char *settings, const OpeningBookRecord *records,
                        ErrorStack *error_stack);

#endif
