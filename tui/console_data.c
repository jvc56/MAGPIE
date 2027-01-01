#include "console_data.h"

#include "../src/compat/cfile.h"
#include "../src/def/board_defs.h"
#include "../src/def/cross_set_defs.h"
#include "../src/def/players_data_defs.h"
#include "../src/ent/board_layout.h"
#include "../src/ent/data_filepaths.h"
#include "../src/ent/inference_temperatures.h"
#include "../src/ent/kwg.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/pat.h"
#include "../src/ent/peg_adjust.h"
#include "../src/ent/players_data.h"
#include "../src/util/fileproxy.h"
#include "../src/util/io_util.h"
#include "console.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct {
  uint32_t all;
  // Words of at most BOARD_DIM letters, which fit on the board.
  uint32_t playable;
} WordCount;

// Counts the words below node list `list_idx` of a DAWG, each node that
// accepts ending one, `depth` being the length of the words its list's
// nodes end. A list the DAWG shares with the GADDAG can hold the
// GADDAG's separator, which isn't a letter of any word.
static void count_list_words(const KWG *kwg, uint32_t list_idx, int depth,
                             WordCount *count) {
  for (uint32_t node_idx = list_idx;; node_idx++) {
    const uint32_t node = kwg_node(kwg, node_idx);
    if (kwg_node_tile(node) != SEPARATION_MACHINE_LETTER) {
      if (kwg_node_accepts(node)) {
        count->all++;
        if (depth <= BOARD_DIM) {
          count->playable++;
        }
      }
      const uint32_t arc_idx = kwg_node_arc_index(node);
      if (arc_idx != 0) {
        count_list_words(kwg, arc_idx, depth + 1, count);
      }
    }
    if (kwg_node_is_end(node)) {
      break;
    }
  }
}

static WordCount kwg_word_count(const KWG *kwg) {
  WordCount count = {0};
  const uint32_t root = kwg_get_dawg_root_node_index(kwg);
  if (root != 0) {
    count_list_words(kwg, root, 1, &count);
  }
  return count;
}

// `value` with thousands separators: 280887 as "280,887".
static void format_thousands(uint32_t value, char *out, size_t out_size) {
  char digits[16];
  const int digit_count = snprintf(digits, sizeof(digits), "%u", value);
  size_t used = 0;
  for (int digit_idx = 0; digit_idx < digit_count && used + 2 < out_size;
       digit_idx++) {
    if (digit_idx > 0 && (digit_count - digit_idx) % 3 == 0) {
      out[used++] = ',';
    }
    out[used++] = digits[digit_idx];
  }
  out[used] = '\0';
}

// `bytes` as "812 B", "48.2 KB", "5.1 MB" or "1.3 GB", with a no-break
// space before the unit so the Console doesn't wrap between them.
static void format_bytes(int64_t bytes, char *out, size_t out_size) {
  static const char *const units[] = {"KB", "MB", "GB"};
  if (bytes < 1000) {
    (void)snprintf(out, out_size,
                   "%d\xc2\xa0"
                   "B",
                   (int)bytes);
    return;
  }
  double scaled = (double)bytes / 1000.0;
  int unit_idx = 0;
  while (scaled >= 1000.0 && unit_idx < 2) {
    scaled /= 1000.0;
    unit_idx++;
  }
  (void)snprintf(out, out_size, "%.1f\xc2\xa0%s", scaled, units[unit_idx]);
}

// Adds a line for data file `name` of `type`, found in `data_paths`, with
// its size.
static void add_file(TuiConsole *console, const char *data_paths,
                     const char *name, data_filepath_t type) {
  ErrorStack *err = error_stack_create();
  char *path =
      data_filepaths_get_readable_filename(data_paths, name, type, err);
  if (error_stack_is_empty(err) && path != NULL) {
    char size[16] = "?";
    FILE *stream = stream_from_filename(path, err);
    int64_t bytes = 0;
    if (error_stack_is_empty(err) && stream != NULL) {
      if (cfile_stream_size(stream, &bytes)) {
        format_bytes(bytes, size, sizeof(size));
      }
      fclose_or_die(stream);
    }
    char line[TUI_CONSOLE_LINE_MAX];
    (void)snprintf(line, sizeof(line), "%s \xc2\xb7 %s", path, size);
    tui_console_add(console, TUI_CONSOLE_LINE_TEXT, line);
  }
  free(path);
  error_stack_destroy(err);
}

void tui_console_add_data_report(TuiConsole *console,
                                 const PlayersData *players_data,
                                 const char *data_paths, const char *lexicon,
                                 const LetterDistribution *ld,
                                 const char *win_pct_name) {
  const KWG *kwg =
      players_data_get_data(players_data, PLAYERS_DATA_TYPE_KWG, 0);
  char line[TUI_CONSOLE_LINE_MAX];
  if (kwg != NULL) {
    const WordCount count = kwg_word_count(kwg);
    char playable[16];
    format_thousands(count.playable, playable, sizeof(playable));
    if (count.all == count.playable) {
      (void)snprintf(line, sizeof(line), "%s \xc2\xb7 %s words", lexicon,
                     playable);
    } else {
      char all[16];
      format_thousands(count.all, all, sizeof(all));
      (void)snprintf(line, sizeof(line),
                     "%s \xc2\xb7 %s words (%s with longer)", lexicon, playable,
                     all);
    }
  } else {
    (void)snprintf(line, sizeof(line), "%s", lexicon);
  }
  tui_console_add(console, TUI_CONSOLE_LINE_HEADING, line);

  add_file(console, data_paths, lexicon, DATA_FILEPATH_TYPE_KWG);
  if (players_data_get_data(players_data, PLAYERS_DATA_TYPE_WMP, 0) != NULL) {
    add_file(console, data_paths, lexicon, DATA_FILEPATH_TYPE_WORDMAP);
  }
  add_file(console, data_paths, lexicon, DATA_FILEPATH_TYPE_KLV);
  if (players_data_get_data(players_data, PLAYERS_DATA_TYPE_RIT, 0) != NULL) {
    add_file(console, data_paths, lexicon, DATA_FILEPATH_TYPE_RACK_INFO_TABLE);
  }
  const PATWeights *pat = players_data_get_pat(players_data, 0);
  if (pat != NULL) {
    add_file(console, data_paths, pat_get_name(pat), DATA_FILEPATH_TYPE_PAT);
  }
  const PegAdjust *peg_adjust = players_data_get_peg_adjust(players_data, 0);
  if (peg_adjust != NULL) {
    add_file(console, data_paths, peg_adjust_get_name(peg_adjust),
             DATA_FILEPATH_TYPE_PEG_ADJUST);
  }
  const InferenceTemperatures *temperatures =
      players_data_get_inference_temperatures(players_data, 0);
  if (temperatures != NULL) {
    add_file(console, data_paths, inference_temperatures_get_name(temperatures),
             DATA_FILEPATH_TYPE_INFERENCE_TEMPERATURES);
  }
  add_file(console, data_paths, ld_get_name(ld), DATA_FILEPATH_TYPE_LD);
  char *layout_name = board_layout_get_default_name();
  add_file(console, data_paths, layout_name, DATA_FILEPATH_TYPE_LAYOUT);
  free(layout_name);
  if (win_pct_name != NULL) {
    add_file(console, data_paths, win_pct_name, DATA_FILEPATH_TYPE_WIN_PCT);
  }
}
