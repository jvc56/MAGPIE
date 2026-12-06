#ifndef DATA_FILEPATHS_H
#define DATA_FILEPATHS_H

#include "../util/io_util.h"
#include "../util/string_util.h"

#define KWG_EXTENSION ".kwg"
#define DAWG_PACKED_EXTENSION ".pdawg"
#define WORDMAP_EXTENSION ".wmp"
#define KLV_EXTENSION ".klv2"
#define RACK_INFO_TABLE_EXTENSION ".rit"
#define RACK_VALUE_TABLE_EXTENSION ".rvt"
#define PAT_EXTENSION ".pat"
#define TXT_EXTENSION ".txt"
#define CSV_EXTENSION ".csv"
#define GCG_EXTENSION ".gcg"
#define LEXICON_EXTENSION ".txt"
#define OPENINGS_EXTENSION ".openings.tsv"
#define POOLED_OPENINGS_EXTENSION ".pooled.jsonl"
#define OPENING_BOOK_EXTENSION ".obk"

typedef enum {
  DATA_FILEPATH_TYPE_KWG,
  DATA_FILEPATH_TYPE_KLV,
  DATA_FILEPATH_TYPE_LAYOUT,
  DATA_FILEPATH_TYPE_WIN_PCT,
  DATA_FILEPATH_TYPE_LD,
  DATA_FILEPATH_TYPE_GCG,
  DATA_FILEPATH_TYPE_LEAVES,
  DATA_FILEPATH_TYPE_LEXICON,
  DATA_FILEPATH_TYPE_WORDMAP,
  DATA_FILEPATH_TYPE_RACK_INFO_TABLE,
  DATA_FILEPATH_TYPE_DAWG_PACKED,
  DATA_FILEPATH_TYPE_PAT,
  DATA_FILEPATH_TYPE_PEG_ADJUST,
  DATA_FILEPATH_TYPE_INFERENCE_TEMPERATURES,
  DATA_FILEPATH_TYPE_RACK_VALUE_TABLE,
  // The best opening play of each full rack, in books/ (rit_openings.h).
  DATA_FILEPATH_TYPE_OPENINGS,
  // Every full rack's pooled sim results, in books/ (opening_book_builder.h).
  DATA_FILEPATH_TYPE_POOLED_OPENINGS,
  // The opening book built from them, in books/ (opening_book.h).
  DATA_FILEPATH_TYPE_OPENING_BOOK,
} data_filepath_t;

char *get_filepath(const char *data_path, const char *data_name,
                   data_filepath_t type);
char *data_filepaths_get_readable_filename(const char *data_paths,
                                           const char *data_name,
                                           data_filepath_t type,
                                           ErrorStack *error_stack);
char *data_filepaths_get_writable_filename(const char *data_path,
                                           const char *data_name,
                                           data_filepath_t type,
                                           ErrorStack *error_stack);
StringList *data_filepaths_get_all_data_path_names(const char *data_paths,
                                                   data_filepath_t type,
                                                   ErrorStack *error_stack);

// True if a data name from an untrusted source (a birdtest task request) is
// safe to join into a path: one or two runs of [A-Za-z0-9_-], joined by a
// single '.' (a rack info table is named after its lexicon and its leaves,
// "NWL23.CSW21"). Nothing that could climb out of a data directory or name an
// absolute path passes.
bool data_filepaths_is_safe_name(const char *name);

#endif
