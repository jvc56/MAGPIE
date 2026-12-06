#include "convert.h"

#include "../def/board_defs.h"
#include "../def/convert_defs.h"
#include "../def/kwg_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/rack_defs.h"
#include "../ent/conversion_results.h"
#include "../ent/data_filepaths.h"
#include "../ent/dawg_packed.h"
#include "../ent/dictionary_word.h"
#include "../ent/klv.h"
#include "../ent/klv_csv.h"
#include "../ent/kwg.h"
#include "../ent/letter_distribution.h"
#include "../ent/rack.h"
#include "../ent/rack_info_table.h"
#include "../ent/win_pct_counts.h"
#include "../ent/wmp.h"
#include "../util/fileproxy.h"
#include "../util/io_util.h"
#include "../util/string_util.h"
#include "kwg_maker.h"
#include "opening_book_builder.h"
#include "rack_info_table_maker.h"
#include "rack_list.h"
#include "rit_openings.h"
#include "win_pct_smoother.h"
#include "wmp_maker.h"
#include "xs_convert.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The largest line a rack equity CSV may contain. A row is a rack, a count and
// a sum: the rack is at most RACK_SIZE multi-character letters, and the two
// numbers are a uint64 and a double in text. Nothing legitimate comes close,
// and the bound is what stops a malformed file from being read into memory a
// gigabyte at a time.
enum { RACK_EQUITY_CSV_MAX_LINE_LENGTH = 512 };

// Builds the KLV a generation's aggregated results imply.
//
// birdtest's server holds one row per full rack -- an occurrence count and a
// sum of equities -- folded from every contribution to a leave-generation
// generation. The individual games are long gone. This is the conversion from
// those aggregates to the leave values they imply, so that the server no
// longer has to carry its own translation of rack_list_write_to_klv and
// generate_leaves and keep it in step by hand (see birdtest's README.md,
// "Leave-generation KLVs").
//
// The input is `lexica/<input_name>.csv`, one `rack,count,equity_sum` row per
// full rack, and the output is `lexica/<output_name>.klv2`. Every full rack
// drawable from `ld` must appear exactly once: a rack the file omits would
// silently contribute a mean of zero to every leave it contains, which is a
// real leave value and indistinguishable from one that was measured, so the
// count is checked rather than assumed.
//
// A rack with a count of zero is not the same as a missing rack. It is a rack
// that was enumerated and never drawn, and it contributes a mean of zero with
// full weight, exactly as it does within a leavegen run. Its equity_sum must
// be zero too, since there is nothing to have summed.
static void convert_rack_equity_to_klv(const LetterDistribution *ld,
                                       const char *data_paths,
                                       const char *input_name,
                                       const char *output_name,
                                       ErrorStack *error_stack) {
  char *csv_filename = data_filepaths_get_readable_filename(
      data_paths, input_name, DATA_FILEPATH_TYPE_LEAVES, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  FILE *stream = stream_from_filename(csv_filename, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    free(csv_filename);
    return;
  }

  // target_rack_count is irrelevant here: it governs which racks stay eligible
  // to be drawn as rare, and nothing in this conversion draws one. Zero forced
  // racks leaves the list unrestricted, which is the cheapest thing to build.
  RackList *rack_list =
      rack_list_create(ld, /*target_rack_count=*/1, NULL, 0, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    fclose_or_die(stream);
    free(csv_filename);
    return;
  }

  // Every rack starts unset, so that a rack the file never mentions is an
  // error rather than a mean of zero nobody asked for.
  rack_list_mark_all_racks_unset(rack_list);

  Rack rack;
  rack_set_dist_size(&rack, ld_get_size(ld));
  char *line = NULL;
  size_t line_capacity = 0;
  int64_t line_length;
  int rows = 0;
  while ((line_length = getline_ignore_carriage_return(&line, &line_capacity,
                                                       stream)) != -1) {
    if (line_length >= RACK_EQUITY_CSV_MAX_LINE_LENGTH) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONVERT_MALFORMED_RACK_EQUITY_ROW,
          get_formatted_string(
              "line %d of rack equity csv file '%s' exceeds max length of %d",
              rows + 1, csv_filename, RACK_EQUITY_CSV_MAX_LINE_LENGTH));
      break;
    }
    // A trailing newline leaves an empty final line, which is not a row.
    if (line_length == 0 || line[0] == '\n') {
      continue;
    }
    char *rack_str = strtok(line, ",");
    char *count_str = strtok(NULL, ",");
    char *equity_sum_str = strtok(NULL, "\n");
    if (rack_str) {
      trim_whitespace(rack_str);
    }
    if (count_str) {
      trim_whitespace(count_str);
    }
    if (equity_sum_str) {
      trim_whitespace(equity_sum_str);
    }
    if (!rack_str || !count_str || !equity_sum_str) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONVERT_MALFORMED_RACK_EQUITY_ROW,
          get_formatted_string("line %d of rack equity csv file '%s' is not "
                               "rack,count,equity_sum",
                               rows + 1, csv_filename));
      break;
    }
    if (rack_set_to_string(ld, &rack, rack_str) < 0) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONVERT_MALFORMED_RACK_EQUITY_ROW,
          get_formatted_string("line %d of rack equity csv file '%s': rack "
                               "equity rows must name full racks of %d tiles "
                               "drawable from this letter distribution, and "
                               "'%s' does not parse as a rack of its letters",
                               rows + 1, csv_filename, (RACK_SIZE), rack_str));
      break;
    }
    const uint64_t count = string_to_uint64(count_str, error_stack);
    const double equity_sum =
        error_stack_is_empty(error_stack)
            ? string_to_double(equity_sum_str, error_stack)
            : 0.0;
    if (!error_stack_is_empty(error_stack)) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONVERT_MALFORMED_RACK_EQUITY_ROW,
          get_formatted_string("line %d of rack equity csv file '%s' has a "
                               "count or equity sum that is not a number: %s",
                               rows + 1, csv_filename, rack_str));
      break;
    }
    // The mean, not the sum, is what a rack contributes. A rack that never
    // occurred has a mean of zero and still carries its full draw weight, as
    // it does within a leavegen run.
    const double mean = count > 0 ? equity_sum / (double)count : 0.0;
    rack_list_set_rack_count_and_mean(rack_list, &rack, count, mean,
                                      error_stack);
    if (!error_stack_is_empty(error_stack)) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONVERT_MALFORMED_RACK_EQUITY_ROW,
          get_formatted_string("line %d of rack equity csv file '%s': %s",
                               rows + 1, csv_filename, rack_str));
      break;
    }
    rows++;
  }
  free(line);
  fclose_or_die(stream);

  // Duplicates are caught as they are read, so an unset rack at this point is
  // one the file left out.
  const int unset = rack_list_get_number_of_unset_racks(rack_list);
  if (error_stack_is_empty(error_stack) && unset != 0) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONVERT_INCOMPLETE_RACK_EQUITY_CSV,
        get_formatted_string(
            "rack equity csv file '%s' has %d rows covering %d of the %d full "
            "racks this letter distribution draws; every one must appear "
            "exactly once",
            csv_filename, rows,
            rack_list_get_number_of_racks(rack_list) - unset,
            rack_list_get_number_of_racks(rack_list)));
  }
  free(csv_filename);

  if (error_stack_is_empty(error_stack)) {
    KLV *klv = klv_create_empty(ld, output_name);
    rack_list_write_to_klv(rack_list, ld, klv);
    klv_write(klv, data_paths, output_name, error_stack);
    klv_destroy(klv);
  }
  rack_list_destroy(rack_list);
}

void convert_from_text_with_dwl(const LetterDistribution *ld,
                                conversion_type_t conversion_type,
                                const char *data_paths, const char *input_name,
                                const char *output_name,
                                DictionaryWordList *strings,
                                ConversionResults *conversion_results,
                                int num_threads, ErrorStack *error_stack) {

  char *input_filename = data_filepaths_get_readable_filename(
      data_paths, input_name, DATA_FILEPATH_TYPE_LEXICON, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  FILE *input_file = stream_from_filename(input_filename, error_stack);
  free(input_filename);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  // Initialize fast converter once for O(1) ASCII lookups
  FastStringConverter fc;
  fast_converter_init(&fc, ld);

  char *line = NULL;
  size_t len = 0;
  int64_t read;
  // Use BOARD_DIM + 2 so we can distinguish "too long" (mls_length ==
  // BOARD_DIM + 1) from "invalid letter" (mls_length == -1). Multi-byte
  // or multichar tiles (e.g. UTF-8, [QU]) mean raw byte length can exceed
  // BOARD_DIM even when the word has <= BOARD_DIM tiles.
  MachineLetter mls[BOARD_DIM + 2];
  while ((read = getline_ignore_carriage_return(&line, &len, input_file)) !=
         -1) {
    if (read > 0 && line[read - 1] == '\n') {
      line[read - 1] = '\0';
      read--;
    }
    const int mls_length =
        fast_str_to_mls(&fc, line, false, mls, BOARD_DIM + 2);
    if (mls_length < 0) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONVERT_TEXT_CONTAINS_INVALID_LETTER,
          get_formatted_string(
              "could not convert word '%s' with invalid letter", line));
      break;
    }
    if (mls_length > BOARD_DIM) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONVERT_TEXT_CONTAINS_WORD_TOO_LONG,
          get_formatted_string(
              "could not convert word '%s' with a length greater than %d", line,
              BOARD_DIM));
      break;
    }
    if (!unblank_machine_letters(mls, mls_length)) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONVERT_TEXT_CONTAINS_INVALID_LETTER,
          get_formatted_string(
              "could not convert word '%s' with invalid letter", line));
      break;
    }
    if (mls_length < 2) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONVERT_TEXT_CONTAINS_WORD_TOO_SHORT,
          get_formatted_string("could not convert word less than length 2: %s",
                               line));
      break;
    }
    dictionary_word_list_add_word(strings, mls, mls_length);
  }
  if (line != NULL) {
    free(line);
  }
  if (!error_stack_is_empty(error_stack)) {
    fclose_or_die(input_file);
    return;
  }

  // Text files carry no ordering guarantee and the DAWG builders require one.
  // Sorting here keeps every convert command safe without charging internal
  // callers, which build ordered lists themselves.
  dictionary_word_list_sort(strings);

  if (conversion_type == CONVERT_TEXT2WORDMAP) {
    char *wmp_output_filename = data_filepaths_get_writable_filename(
        data_paths, output_name, DATA_FILEPATH_TYPE_WORDMAP, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    WMP *wmp = make_wmp_from_words(strings, ld, num_threads);
    wmp_write_to_file(wmp, wmp_output_filename, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONVERT_OUTPUT_FILE_NOT_WRITABLE,
          get_formatted_string("could not write wordmap to output file: %s",
                               wmp_output_filename));
    }
    wmp_destroy(wmp);
    free(wmp_output_filename);
  } else if (conversion_type == CONVERT_TEXT2DAWG_PACKED) {
    char *packed_output_filename = data_filepaths_get_writable_filename(
        data_paths, output_name, DATA_FILEPATH_TYPE_DAWG_PACKED, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    // Build the reorder DAWG, then re-encode it into minimal-width nodes. The
    // CLI default is bit-packed (smallest); the byte-aligned strategy is for
    // callers who decode on hardware that pays for cross-byte shifts.
    KWG *kwg = make_kwg_from_words(strings, KWG_MAKER_OUTPUT_DAWG,
                                   KWG_MAKER_MERGE_TAIL_REORDER);
    DawgPacked *dp = dawg_packed_create_from_kwg(kwg, false);
    dawg_packed_write_to_file(dp, packed_output_filename, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONVERT_OUTPUT_FILE_NOT_WRITABLE,
          get_formatted_string("could not write packed dawg to output file: %s",
                               packed_output_filename));
    } else {
      conversion_results_set_number_of_strings(
          conversion_results, dictionary_word_list_get_count(strings));
    }
    dawg_packed_destroy(dp);
    kwg_destroy(kwg);
    free(packed_output_filename);
  } else {
    char *kwg_output_filename = data_filepaths_get_writable_filename(
        data_paths, output_name, DATA_FILEPATH_TYPE_KWG, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    kwg_maker_output_t output_type = KWG_MAKER_OUTPUT_DAWG_AND_GADDAG;
    if (conversion_type == CONVERT_TEXT2DAWG ||
        conversion_type == CONVERT_TEXT2DAWG_TAIL_REORDER) {
      output_type = KWG_MAKER_OUTPUT_DAWG;
    } else if (conversion_type == CONVERT_TEXT2GADDAG) {
      output_type = KWG_MAKER_OUTPUT_GADDAG;
    }
    kwg_maker_merge_t merge_type = KWG_MAKER_MERGE_EXACT;
    if (conversion_type == CONVERT_TEXT2KWG_TAIL_MERGE) {
      merge_type = KWG_MAKER_MERGE_TAIL;
    } else if (conversion_type == CONVERT_TEXT2DAWG_TAIL_REORDER) {
      merge_type = KWG_MAKER_MERGE_TAIL_REORDER;
    }
    KWG *kwg = make_kwg_from_words(strings, output_type, merge_type);
    kwg_write_to_file(kwg, kwg_output_filename, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      error_stack_push(
          error_stack, ERROR_STATUS_CONVERT_OUTPUT_FILE_NOT_WRITABLE,
          get_formatted_string("could not write kwg to output file: %s",
                               kwg_output_filename));
    } else {
      conversion_results_set_number_of_strings(
          conversion_results, dictionary_word_list_get_count(strings));
    }
    kwg_destroy(kwg);
    free(kwg_output_filename);
  }
}

// Unlike the ordinary readable-file search, do not skip an existing file that
// cannot be opened. In particular, an unreadable future-version file must not
// be mistaken for a missing file and replaced by an output-path override.
// kwg_get_hash of the lexicon `lexicon`'s word graph, or 0 when it cannot be
// loaded: a rack info table built from its wordmap records it.
static uint64_t convert_lexicon_kwg_hash(const char *data_paths,
                                         const char *lexicon) {
  ErrorStack *errors = error_stack_create();
  KWG *kwg = kwg_create(data_paths, lexicon, errors);
  const uint64_t hash = error_stack_is_empty(errors) ? kwg_get_hash(kwg) : 0;
  kwg_destroy(kwg);
  error_stack_destroy(errors);
  return hash;
}

// Attaches data/books/<lexicon>.openings.tsv to `rit` when that file exists.
static void convert_attach_openings_if_present(RackInfoTable *rit,
                                               const char *data_paths,
                                               const char *lexicon,
                                               ErrorStack *error_stack) {
  ErrorStack *missing = error_stack_create();
  char *openings_filename = data_filepaths_get_readable_filename(
      data_paths, lexicon, DATA_FILEPATH_TYPE_OPENINGS, missing);
  const bool present = error_stack_is_empty(missing);
  error_stack_destroy(missing);
  if (present) {
    rit_openings_attach(rit, data_paths, openings_filename, error_stack);
  }
  free(openings_filename);
}

void convert_with_names(const LetterDistribution *ld,
                        conversion_type_t conversion_type,
                        const char *data_paths, const char *input_name,
                        const char *output_name, const char *klv_name,
                        const char *wmp_name, bool attach_openings,
                        ConversionResults *conversion_results, int num_threads,
                        ErrorStack *error_stack) {
  if ((conversion_type == CONVERT_TEXT2DAWG) ||
      (conversion_type == CONVERT_TEXT2GADDAG) ||
      (conversion_type == CONVERT_TEXT2KWG) ||
      (conversion_type == CONVERT_TEXT2KWG_TAIL_MERGE) ||
      (conversion_type == CONVERT_TEXT2DAWG_TAIL_REORDER) ||
      (conversion_type == CONVERT_TEXT2DAWG_PACKED) ||
      (conversion_type == CONVERT_TEXT2WORDMAP)) {
    DictionaryWordList *strings = dictionary_word_list_create();
    convert_from_text_with_dwl(ld, conversion_type, data_paths, input_name,
                               output_name, strings, conversion_results,
                               num_threads, error_stack);
    dictionary_word_list_destroy(strings);
  } else if (conversion_type == CONVERT_DAWG2TEXT) {
    KWG *kwg = kwg_create(data_paths, input_name, error_stack);
    if (error_stack_is_empty(error_stack)) {
      DictionaryWordList *words = dictionary_word_list_create();
      kwg_write_words(kwg, kwg_get_dawg_root_node_index(kwg), words, NULL);
      dictionary_word_list_write_to_file(words, ld, data_paths, output_name,
                                         error_stack);
      dictionary_word_list_destroy(words);
    }
    kwg_destroy(kwg);
  } else if (conversion_type == CONVERT_DAWG2WORDMAP) {
    KWG *kwg = kwg_create(data_paths, input_name, error_stack);
    if (error_stack_is_empty(error_stack)) {
      char *wmp_output_filename = data_filepaths_get_writable_filename(
          data_paths, output_name, DATA_FILEPATH_TYPE_WORDMAP, error_stack);
      if (error_stack_is_empty(error_stack)) {
        WMP *wmp = make_wmp_from_kwg(kwg, ld, num_threads);
        wmp_write_to_file(wmp, wmp_output_filename, error_stack);
        if (!error_stack_is_empty(error_stack)) {
          error_stack_push(
              error_stack, ERROR_STATUS_CONVERT_OUTPUT_FILE_NOT_WRITABLE,
              get_formatted_string("could not write wordmap to output file: %s",
                                   wmp_output_filename));
        }
        wmp_destroy(wmp);
        free(wmp_output_filename);
      }
    }
    kwg_destroy(kwg);
  } else if (conversion_type == CONVERT_CSV2KLV) {
    KLV *klv = klv_read_from_csv(ld, data_paths, input_name, error_stack);
    if (error_stack_is_empty(error_stack)) {
      klv_write(klv, data_paths, output_name, error_stack);
    }
    klv_destroy(klv);
  } else if (conversion_type == CONVERT_KLV2CSV) {
    KLV *klv = klv_create(data_paths, input_name, error_stack);
    if (error_stack_is_empty(error_stack)) {
      klv_write_to_csv(klv, ld, data_paths, output_name, NULL, error_stack);
    }
    klv_destroy(klv);
  } else if (conversion_type == CONVERT_KLVWMP2RIT) {
    KLV *klv =
        klv_create(data_paths, klv_name ? klv_name : input_name, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
    WMP *wmp =
        wmp_create(data_paths, wmp_name ? wmp_name : input_name, error_stack);
    if (!error_stack_is_empty(error_stack)) {
      klv_destroy(klv);
      return;
    }
    char *rit_output_filename = data_filepaths_get_writable_filename(
        data_paths, output_name, DATA_FILEPATH_TYPE_RACK_INFO_TABLE,
        error_stack);
    if (error_stack_is_empty(error_stack)) {
      // Default coverage is the full interval [1, RACK_SIZE]. The rit_sweep
      // on-demand test (test/rack_info_table_test.c) showed that widening
      // coverage from played_size == RACK_SIZE down to played_size == 1
      // monotonically improves CSW24 movegen user time by ~3% while the
      // on-disk file stays flat at ~1.69 GB (entry size is fixed at 560 B
      // regardless of min because playthrough_union is a fixed-size
      // leave_size-indexed array, not variable-length per-slot storage).
      // So there's no lighter variant worth shipping.
      const uint8_t playthrough_min_played_size = 1;
      RackInfoTable *rit = make_rack_info_table(klv, wmp, ld, num_threads,
                                                playthrough_min_played_size);
      // What it is built from, so a load for another lexicon or other leaves
      // refuses it. A lexicon whose word graph is not on disk goes unrecorded.
      rit->klv_hash = klv_get_hash(klv);
      rit->kwg_hash = convert_lexicon_kwg_hash(
          data_paths, wmp_name ? wmp_name : input_name);
      if (attach_openings) {
        convert_attach_openings_if_present(
            rit, data_paths, wmp_name ? wmp_name : input_name, error_stack);
      }
      if (error_stack_is_empty(error_stack)) {
        rack_info_table_write_to_file(rit, rit_output_filename, error_stack);
        if (!error_stack_is_empty(error_stack)) {
          error_stack_push(
              error_stack, ERROR_STATUS_CONVERT_OUTPUT_FILE_NOT_WRITABLE,
              get_formatted_string(
                  "could not write rack info table to output file: %s",
                  rit_output_filename));
        }
      }
      rack_info_table_destroy(rit);
    }
    free(rit_output_filename);
    wmp_destroy(wmp);
    klv_destroy(klv);
  } else if (conversion_type == CONVERT_RACKEQUITY2KLV) {
    convert_rack_equity_to_klv(ld, data_paths, input_name, output_name,
                               error_stack);
  } else {
    error_stack_push(error_stack,
                     ERROR_STATUS_CONVERT_UNIMPLEMENTED_CONVERSION_TYPE,
                     string_duplicate("unimplemented conversion type"));
  }
}

static void convert_win_pct(const char *data_paths, const char *input_name,
                            const char *output_name,
                            ConversionResults *conversion_results,
                            ErrorStack *error_stack) {
  if (output_name == NULL) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONVERT_OUTPUT_FILE_NOT_WRITABLE,
        string_duplicate("the winpct conversion needs an output table name: "
                         "convert winpct <recorded table> <output table>"));
    return;
  }
  char *input_filename = data_filepaths_get_readable_filename(
      data_paths, input_name, DATA_FILEPATH_TYPE_WIN_PCT, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    free(input_filename);
    return;
  }
  char *contents = get_string_from_file(input_filename, error_stack);
  WinPctCounts *counts = NULL;
  if (error_stack_is_empty(error_stack)) {
    counts = win_pct_counts_create_from_string(contents, input_filename,
                                               error_stack);
  }
  free(contents);
  free(input_filename);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  StringBuilder *report = string_builder_create();
  WinPctCounts *smoothed = win_pct_smooth(counts, report, error_stack);
  win_pct_counts_destroy(counts);
  char *output_filename = NULL;
  if (error_stack_is_empty(error_stack)) {
    output_filename = data_filepaths_get_writable_filename(
        data_paths, output_name, DATA_FILEPATH_TYPE_WIN_PCT, error_stack);
  }
  if (error_stack_is_empty(error_stack)) {
    char *smoothed_string = win_pct_counts_get_string(smoothed);
    write_string_to_file(output_filename, "wb", smoothed_string, error_stack);
    free(smoothed_string);
    string_builder_add_formatted_string(report, "wrote %s\n", output_filename);
  }
  free(output_filename);
  win_pct_counts_destroy(smoothed);
  conversion_results_set_report(conversion_results,
                                string_builder_dump(report, NULL));
  string_builder_destroy(report);
}

// Whether the table `rit_name` already holds the plays of the openings file
// `openings_filename`. Maps the table, which is quick, rather than reading it.
static bool convert_rit_holds_openings(const char *data_paths,
                                       const char *rit_name,
                                       const char *openings_filename,
                                       ErrorStack *error_stack) {
  const uint64_t source_hash =
      rit_openings_file_source_hash(openings_filename, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return false;
  }
  RackInfoTable *mapped =
      rack_info_table_create(data_paths, rit_name, true, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return false;
  }
  const bool holds =
      rack_info_table_has_openings(mapped) &&
      rack_info_table_get_openings_info(mapped)->source_hash == source_hash;
  rack_info_table_destroy(mapped);
  return holds;
}

// Attaches the openings file `openings_name` to the rack info table
// `rit_name` and writes the table back in place. A table that already has
// that file's plays is left alone.
static void convert_openings_to_rit(const char *data_paths,
                                    const char *rit_name,
                                    const char *openings_name,
                                    ConversionResults *conversion_results,
                                    ErrorStack *error_stack) {
  char *openings_filename = data_filepaths_get_readable_filename(
      data_paths, openings_name, DATA_FILEPATH_TYPE_OPENINGS, error_stack);
  char *rit_filename = NULL;
  if (error_stack_is_empty(error_stack)) {
    rit_filename = data_filepaths_get_readable_filename(
        data_paths, rit_name, DATA_FILEPATH_TYPE_RACK_INFO_TABLE, error_stack);
  }
  bool holds = false;
  if (error_stack_is_empty(error_stack)) {
    holds = convert_rit_holds_openings(data_paths, rit_name, openings_filename,
                                       error_stack);
  }
  char *report = NULL;
  if (error_stack_is_empty(error_stack) && holds) {
    report = get_formatted_string("%s already holds the openings of %s\n",
                                  rit_filename, openings_filename);
  } else if (error_stack_is_empty(error_stack)) {
    RackInfoTable *rit =
        rack_info_table_create(data_paths, rit_name, false, error_stack);
    int num_plays = 0;
    if (error_stack_is_empty(error_stack)) {
      num_plays =
          rit_openings_attach(rit, data_paths, openings_filename, error_stack);
    }
    if (error_stack_is_empty(error_stack)) {
      rack_info_table_write_to_file(rit, rit_filename, error_stack);
    }
    if (error_stack_is_empty(error_stack)) {
      report = get_formatted_string(
          "attached %d openings (%s) from %s to %s\n", num_plays,
          rack_info_table_get_openings_info(rit)->label, openings_filename,
          rit_filename);
    }
    rack_info_table_destroy(rit);
  }
  if (report != NULL) {
    conversion_results_set_report(conversion_results, report);
  }
  free(rit_filename);
  free(openings_filename);
}

// Builds books/<name>.obk in the first data path from the first
// books/<name>.pooled.jsonl the data paths hold.
static void convert_pooled_to_book(const char *data_paths, const char *name,
                                   ConversionResults *conversion_results,
                                   ErrorStack *error_stack) {
  char *pooled_filename = data_filepaths_get_readable_filename(
      data_paths, name, DATA_FILEPATH_TYPE_POOLED_OPENINGS, error_stack);
  char *book_filename = NULL;
  if (error_stack_is_empty(error_stack)) {
    book_filename = data_filepaths_get_writable_filename(
        data_paths, name, DATA_FILEPATH_TYPE_OPENING_BOOK, error_stack);
  }
  int num_racks = 0;
  if (error_stack_is_empty(error_stack)) {
    num_racks = opening_book_build(data_paths, pooled_filename, book_filename,
                                   error_stack);
  }
  if (error_stack_is_empty(error_stack)) {
    conversion_results_set_report(
        conversion_results,
        get_formatted_string("wrote the opening book %s, %d racks, from %s\n",
                             book_filename, num_racks, pooled_filename));
  }
  free(book_filename);
  free(pooled_filename);
}

conversion_type_t
get_conversion_type_from_string(const char *conversion_type_string) {
  conversion_type_t conversion_type = CONVERT_UNKNOWN;
  if (strings_equal(conversion_type_string, "text2dawg")) {
    conversion_type = CONVERT_TEXT2DAWG;
  } else if (strings_equal(conversion_type_string, "text2gaddag")) {
    conversion_type = CONVERT_TEXT2GADDAG;
  } else if (strings_equal(conversion_type_string, "text2kwg")) {
    conversion_type = CONVERT_TEXT2KWG;
  } else if (strings_equal(conversion_type_string, "text2kwgtailmerge")) {
    conversion_type = CONVERT_TEXT2KWG_TAIL_MERGE;
  } else if (strings_equal(conversion_type_string, "text2dawgtailreorder")) {
    conversion_type = CONVERT_TEXT2DAWG_TAIL_REORDER;
  } else if (strings_equal(conversion_type_string, "text2dawgpacked")) {
    conversion_type = CONVERT_TEXT2DAWG_PACKED;
  } else if (strings_equal(conversion_type_string, "dawg2text")) {
    conversion_type = CONVERT_DAWG2TEXT;
  } else if (strings_equal(conversion_type_string, "gaddag2text")) {
    conversion_type = CONVERT_GADDAG2TEXT;
  } else if (strings_equal(conversion_type_string, "csv2klv")) {
    conversion_type = CONVERT_CSV2KLV;
  } else if (strings_equal(conversion_type_string, "klv2csv")) {
    conversion_type = CONVERT_KLV2CSV;
  } else if (strings_equal(conversion_type_string, "text2wordmap")) {
    conversion_type = CONVERT_TEXT2WORDMAP;
  } else if (strings_equal(conversion_type_string, "dawg2wordmap")) {
    conversion_type = CONVERT_DAWG2WORDMAP;
  } else if (strings_equal(conversion_type_string, "klvwmp2rit")) {
    conversion_type = CONVERT_KLVWMP2RIT;
  } else if (strings_equal(conversion_type_string, "rackequity2klv")) {
    conversion_type = CONVERT_RACKEQUITY2KLV;
  } else if (strings_equal(conversion_type_string, "winpct")) {
    conversion_type = CONVERT_WINPCT;
  } else if (strings_equal(conversion_type_string, "openings2rit")) {
    conversion_type = CONVERT_OPENINGS2RIT;
  } else if (strings_equal(conversion_type_string, "pooled2book")) {
    conversion_type = CONVERT_POOLED2BOOK;
  }
  if (strings_equal(conversion_type_string, "counts2xsw")) {
    conversion_type = CONVERT_COUNTS2XSW;
  } else if (strings_equal(conversion_type_string, "cgp2xsp")) {
    conversion_type = CONVERT_CGP2XSP;
  } else if (strings_equal(conversion_type_string, "xsp2cgp")) {
    conversion_type = CONVERT_XSP2CGP;
  } else if (strings_equal(conversion_type_string, "gcg2xsg")) {
    conversion_type = CONVERT_GCG2XSG;
  } else if (strings_equal(conversion_type_string, "xsg2gcg")) {
    conversion_type = CONVERT_XSG2GCG;
  }
  return conversion_type;
}

void convert(const ConversionArgs *args, ConversionResults *conversion_results,
             ErrorStack *error_stack) {
  const char *conversion_type_string = args->conversion_type_string;
  conversion_type_t conversion_type =
      get_conversion_type_from_string(conversion_type_string);

  if (conversion_type == CONVERT_UNKNOWN) {
    error_stack_push(error_stack,
                     ERROR_STATUS_CONVERT_UNRECOGNIZED_CONVERSION_TYPE,
                     get_formatted_string("unrecognized conversion type: %s",
                                          conversion_type_string));
    return;
  }

  if (args->input_and_output_name == NULL) {
    error_stack_push(error_stack, ERROR_STATUS_CONVERT_INPUT_FILE_ERROR,
                     get_formatted_string("input file name is missing"));
    return;
  }

  if (conversion_type >= CONVERT_COUNTS2XSW &&
      conversion_type <= CONVERT_XSG2GCG) {
    xs_convert(args->input_and_output_name, args->ld_name, args->klv_name,
               args->wmp_name, args->data_paths, conversion_type,
               conversion_results, error_stack);
    return;
  }
  if (conversion_type == CONVERT_WINPCT) {
    // The third argument, a letter distribution for the other conversions,
    // names the output table.
    convert_win_pct(args->data_paths, args->input_and_output_name,
                    args->ld_name, conversion_results, error_stack);
    return;
  }

  if (conversion_type == CONVERT_OPENINGS2RIT) {
    // The third argument names the openings file. It defaults to the table's
    // lexicon, the part of its name before any '.' ("CSW24.CSW21" is CSW24's
    // words with CSW21's leaves).
    char *openings_name = NULL;
    if (args->ld_name != NULL) {
      openings_name = string_duplicate(args->ld_name);
    } else {
      openings_name = string_duplicate(args->input_and_output_name);
      char *dot = strchr(openings_name, '.');
      if (dot != NULL) {
        *dot = '\0';
      }
    }
    convert_openings_to_rit(args->data_paths, args->input_and_output_name,
                            openings_name, conversion_results, error_stack);
    free(openings_name);
    return;
  }

  if (conversion_type == CONVERT_POOLED2BOOK) {
    convert_pooled_to_book(args->data_paths, args->input_and_output_name,
                           conversion_results, error_stack);
    return;
  }

  char *ld_name = NULL;
  if (args->ld_name != NULL) {
    ld_name = string_duplicate(args->ld_name);
  } else {
    ld_name = ld_get_default_name_from_lexicon_name(args->input_and_output_name,
                                                    error_stack);
    if (!error_stack_is_empty(error_stack)) {
      return;
    }
  }

  LetterDistribution *ld = ld_create(args->data_paths, ld_name, error_stack);
  free(ld_name);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }

  convert_with_names(ld, conversion_type, args->data_paths,
                     args->input_and_output_name, args->input_and_output_name,
                     args->klv_name, args->wmp_name, !args->skip_openings,
                     conversion_results, args->num_threads, error_stack);
  ld_destroy(ld);
}
