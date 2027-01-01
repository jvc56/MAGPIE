#ifndef IO_UTIL_H
#define IO_UTIL_H

#include "../compat/cformat.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef enum {
  ERROR_STATUS_SUCCESS,
  // Config load errors
  ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG,
  ERROR_STATUS_CONFIG_LOAD_DUPLICATE_ARG,
  ERROR_STATUS_CONFIG_LOAD_MISPLACED_COMMAND,
  ERROR_STATUS_CONFIG_LOAD_AMBIGUOUS_COMMAND,
  ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG,
  ERROR_STATUS_CONFIG_LOAD_MALFORMED_PLAYER_NAME,
  ERROR_STATUS_CONFIG_LOAD_MALFORMED_DOUBLE_ARG,
  ERROR_STATUS_CONFIG_LOAD_INT_ARG_OUT_OF_BOUNDS,
  ERROR_STATUS_CONFIG_LOAD_DOUBLE_ARG_OUT_OF_BOUNDS,
  ERROR_STATUS_CONFIG_LOAD_MOVE_COORDS_OUT_OF_BOUNDS,
  ERROR_STATUS_CONFIG_LOAD_LEXICON_MISSING,
  ERROR_STATUS_CONFIG_LOAD_INSUFFICIENT_NUMBER_OF_VALUES,
  ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_GAME_VARIANT,
  ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_EXEC_MODE,
  ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_CREATE_DATA_TYPE,
  ERROR_STATUS_CONFIG_LOAD_MALFORMED_MOVE_SORT_TYPE,
  ERROR_STATUS_CONFIG_LOAD_MALFORMED_MOVE_RECORD_TYPE,
  ERROR_STATUS_CONFIG_LOAD_MALFORMED_SAMPLING_RULE,
  ERROR_STATUS_CONFIG_LOAD_MALFORMED_THRESHOLD,
  ERROR_STATUS_CONFIG_LOAD_MALFORMED_BOOL_ARG,
  ERROR_STATUS_CONFIG_LOAD_MALFORMED_RACK_ARG,
  ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_BOARD_COLOR,
  ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_BOARD_TILES,
  ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_BOARD_BORDER,
  ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_BOARD_COLUMNS,
  ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ON_TURN_MARKER,
  ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ON_TURN_COLOR,
  ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ON_TURN_SCORE_STYLE,
  ERROR_STATUS_CONFIG_LOAD_RACK_NOT_IN_BAG,
  ERROR_STATUS_CONFIG_LOAD_MISSING_ARG,
  ERROR_STATUS_CONFIG_LOAD_INCOMPATIBLE_LEXICONS,
  ERROR_STATUS_CONFIG_LOAD_INCOMPATIBLE_LETTER_DISTRIBUTION,
  ERROR_STATUS_CONFIG_LOAD_INCOMPATIBLE_RACK_VALUE_TABLE,
  ERROR_STATUS_CONFIG_LOAD_BOARD_LAYOUT_ERROR,
  ERROR_STATUS_CONFIG_LOAD_WIN_PCT_ERROR,
  ERROR_STATUS_CONFIG_LOAD_GAME_HISTORY_ERROR,
  ERROR_STATUS_CONFIG_LOAD_GAME_DATA_MISSING,
  // CGP load errors
  ERROR_STATUS_CGP_PARSE_MISSING_REQUIRED_FIELDS,
  ERROR_STATUS_CGP_PARSE_INVALID_NUMBER_OF_BOARD_ROWS,
  ERROR_STATUS_CGP_PARSE_INVALID_NUMBER_OF_BOARD_COLUMNS,
  ERROR_STATUS_CGP_PARSE_INVALID_NUMBER_OF_PLAYER_RACKS,
  ERROR_STATUS_CGP_PARSE_INVALID_NUMBER_OF_PLAYER_SCORES,
  ERROR_STATUS_CGP_PARSE_MALFORMED_BOARD_LETTERS,
  ERROR_STATUS_CGP_PARSE_MALFORMED_SCORES,
  ERROR_STATUS_CGP_PARSE_MALFORMED_RACK_LETTERS,
  ERROR_STATUS_CGP_PARSE_MALFORMED_CONSECUTIVE_ZEROS,
  ERROR_STATUS_CGP_PARSE_MALFORMED_CGP_OPCODE_BINGO_BONUS,
  ERROR_STATUS_CGP_PARSE_MALFORMED_CGP_OPCODE_CHALLENGE_BONUS,
  ERROR_STATUS_CGP_PARSE_MALFORMED_CGP_OPCODE_BOARD_NAME,
  ERROR_STATUS_CGP_PARSE_MALFORMED_CGP_OPCODE_GAME_VARIANT,
  ERROR_STATUS_CGP_PARSE_BOARD_LETTERS_NOT_IN_BAG,
  ERROR_STATUS_CGP_PARSE_RACK_LETTERS_NOT_IN_BAG,
  ERROR_STATUS_CGP_PARSE_RACK_TOO_MANY_LETTERS,
  // Leavegen error
  ERROR_STATUS_LEAVE_GEN_DIFFERENT_LEXICA_OR_LEAVES,
  ERROR_STATUS_PAT_GEN_UNSHARED_DATA,
  // Inference errors
  ERROR_STATUS_INFERENCE_NO_TILES_PLAYED,
  ERROR_STATUS_INFERENCE_RACK_OVERFLOW,
  ERROR_STATUS_INFERENCE_TARGET_LETTERS_NOT_IN_BAG,
  ERROR_STATUS_INFERENCE_BOTH_PLAY_AND_EXCHANGE,
  ERROR_STATUS_INFERENCE_EXCHANGE_SCORE_NOT_ZERO,
  ERROR_STATUS_INFERENCE_EXCHANGE_NOT_ALLOWED,
  ERROR_STATUS_INFERENCE_EMPTY_GAME_HISTORY,
  // Autoplay errors
  ERROR_STATUS_AUTOPLAY_EMPTY_OPTIONS,
  ERROR_STATUS_AUTOPLAY_INVALID_OPTIONS,
  ERROR_STATUS_AUTOPLAY_MALFORMED_MINIMUM_LEAVE_TARGETS,
  ERROR_STATUS_AUTOPLAY_MALFORMED_NUM_GAMES,
  ERROR_STATUS_AUTOPLAY_FORCE_RACKS_MALFORMED_RACK,
  ERROR_STATUS_AUTOPLAY_FORCE_RACKS_DUPLICATE_RACK,
  // Board layout errors
  ERROR_STATUS_BOARD_LAYOUT_MALFORMED_START_COORDS,
  ERROR_STATUS_BOARD_LAYOUT_OUT_OF_BOUNDS_START_COORDS,
  ERROR_STATUS_BOARD_LAYOUT_INVALID_NUMBER_OF_ROWS,
  ERROR_STATUS_BOARD_LAYOUT_INVALID_NUMBER_OF_COLS,
  ERROR_STATUS_BOARD_LAYOUT_INVALID_BONUS_SQUARE,
  // Convert errors
  ERROR_STATUS_CONVERT_INPUT_FILE_ERROR,
  ERROR_STATUS_CONVERT_OUTPUT_FILE_NOT_WRITABLE,
  ERROR_STATUS_CONVERT_KWG_TOO_LARGE_FOR_FORMAT,
  ERROR_STATUS_CONVERT_TEXT_CONTAINS_INVALID_LETTER,
  ERROR_STATUS_CONVERT_TEXT_CONTAINS_WORD_TOO_LONG,
  ERROR_STATUS_CONVERT_TEXT_CONTAINS_WORD_TOO_SHORT,
  ERROR_STATUS_CONVERT_MALFORMED_KWG,
  ERROR_STATUS_CONVERT_UNRECOGNIZED_CONVERSION_TYPE,
  ERROR_STATUS_CONVERT_UNIMPLEMENTED_CONVERSION_TYPE,
  // A row of a rackequity2klv CSV that is not `rack,count,equity_sum` with a
  // full RACK_SIZE rack, or a file that does not cover every full rack exactly
  // once.
  ERROR_STATUS_CONVERT_MALFORMED_RACK_EQUITY_ROW,
  ERROR_STATUS_CONVERT_INCOMPLETE_RACK_EQUITY_CSV,
  // A pooled openings file (opening_book_builder.h) that is malformed, holds a
  // play that is not legal for its rack, or was made for another game.
  ERROR_STATUS_CONVERT_MALFORMED_OPENINGS,
  // Create data errors
  ERROR_STATUS_CREATE_DATA_MISSING_LETTER_DISTRIBUTION,
  // GCG Parse errors
  ERROR_STATUS_GCG_PARSE_LEXICON_NOT_SPECIFIED,
  ERROR_STATUS_GCG_PARSE_DUPLICATE_NAMES,
  ERROR_STATUS_GCG_PARSE_DUPLICATE_NICKNAMES,
  ERROR_STATUS_GCG_PARSE_PRAGMA_SUCCEEDED_EVENT,
  ERROR_STATUS_GCG_PARSE_MISPLACED_ENCODING,
  ERROR_STATUS_GCG_PARSE_PLAYER_DOES_NOT_EXIST,
  ERROR_STATUS_GCG_PARSE_PLAYER_NUMBER_REDUNDANT,
  ERROR_STATUS_GCG_PARSE_UNSUPPORTED_CHARACTER_ENCODING,
  ERROR_STATUS_GCG_PARSE_GCG_EMPTY,
  ERROR_STATUS_GCG_PARSE_NOTE_PRECEDENT_EVENT,
  ERROR_STATUS_GCG_PARSE_NO_MATCHING_TOKEN,
  ERROR_STATUS_GCG_PARSE_PHONY_TILES_RETURNED_WITHOUT_PLAY,
  ERROR_STATUS_GCG_PARSE_PHONY_TILES_RETURNED_MISMATCH,
  ERROR_STATUS_GCG_PARSE_CHALLENGE_BONUS_WITHOUT_PLAY,
  ERROR_STATUS_GCG_PARSE_INVALID_CHALLENGE_BONUS_PLAYER_INDEX,
  ERROR_STATUS_GCG_PARSE_INVALID_PHONY_TILES_PLAYER_INDEX,
  ERROR_STATUS_GCG_PARSE_PLAYED_LETTERS_NOT_IN_RACK,
  ERROR_STATUS_GCG_PARSE_RACK_MALFORMED,
  ERROR_STATUS_GCG_PARSE_MOVE_SCORE_MALFORMED,
  ERROR_STATUS_GCG_PARSE_RACK_NOT_IN_BAG,
  ERROR_STATUS_GCG_PARSE_RACK_TOO_MANY_LETTERS,
  ERROR_STATUS_GCG_PARSE_RACK_END_POINTS_INCORRECT,
  ERROR_STATUS_GCG_PARSE_END_RACK_PENALTY_INCORRECT,
  ERROR_STATUS_GCG_PARSE_UNRECOGNIZED_GAME_VARIANT,
  ERROR_STATUS_GCG_PARSE_GAME_EVENT_BEFORE_PLAYER,
  ERROR_STATUS_GCG_PARSE_REDUNDANT_PRAGMA,
  ERROR_STATUS_GCG_PARSE_EVENT_AFTER_LAST_RACK,
  ERROR_STATUS_GCG_PARSE_GAME_EVENTS_OVERFLOW,
  ERROR_STATUS_GCG_PARSE_GAME_EVENT_OFF_TURN,
  ERROR_STATUS_GCG_PARSE_MOVE_EVENT_AFTER_GAME_END,
  ERROR_STATUS_GCG_PARSE_END_GAME_EVENT_BEFORE_GAME_END,
  ERROR_STATUS_GCG_PARSE_PREMATURE_TIME_PENALTY,
  ERROR_STATUS_GCG_PARSE_MOVE_SCORING_ERROR,
  ERROR_STATUS_GCG_PARSE_CUMULATIVE_SCORING_ERROR,
  ERROR_STATUS_GCG_PARSE_CONFIG_LOAD_ERROR,
  ERROR_STATUS_GCG_PARSE_MOVE_VALIDATION_ERROR,
  ERROR_STATUS_GCG_PARSE_GAME_EVENT_OVERFLOW,
  ERROR_STATUS_GCG_PARSE_GAME_REDUNDANT_END_RACK_POINTS,
  ERROR_STATUS_GCG_PARSE_GAME_REDUNDANT_END_RACK_PENALTY,
  ERROR_STATUS_GCG_PARSE_GAME_REDUNDANT_TIME_PENALTY,
  // Game history navigation errors
  ERROR_STATUS_GAME_HISTORY_INDEX_OUT_OF_RANGE,
  // Simmer errors
  ERROR_STATUS_SIM_NO_MOVES,
  ERROR_STATUS_SIM_GAME_OVER,
  ERROR_STATUS_SIM_AVOID_PRUNE_MOVE_NOT_FOUND,
  ERROR_STATUS_SIM_OPP_RACK_NOT_IN_BAG,
  ERROR_STATUS_SIM_CENSUS_WITH_PAT,
  ERROR_STATUS_LAMC_BAD_FEATURE_SET,
  ERROR_STATUS_RLAMC_BAD_OPTION,
  // Move validation errors
  ERROR_STATUS_MOVE_VALIDATION_GAME_NOT_LOADED,
  ERROR_STATUS_MOVE_VALIDATION_EMPTY_MOVE,
  ERROR_STATUS_MOVE_VALIDATION_INVALID_PLAYER_INDEX,
  ERROR_STATUS_MOVE_VALIDATION_EMPTY_MOVE_TYPE_OR_POSITION,
  ERROR_STATUS_MOVE_VALIDATION_EMPTY_TILES_PLAYED,
  ERROR_STATUS_MOVE_VALIDATION_NONEXCHANGE_NUMERIC_TILES,
  ERROR_STATUS_MOVE_VALIDATION_EXCHANGE_INSUFFICIENT_TILES,
  ERROR_STATUS_MOVE_VALIDATION_INVALID_TILES_PLAYED,
  ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_NOT_IN_RACK,
  ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_OUT_OF_BOUNDS,
  ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_OVER_BRICK,
  ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_OVERFLOW,
  ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_BOARD_MISMATCH,
  ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_DISCONNECTED,
  ERROR_STATUS_MOVE_VALIDATION_INVALID_TILE_PLACEMENT_POSITION,
  ERROR_STATUS_MOVE_VALIDATION_INVALID_START_COORDS,
  ERROR_STATUS_MOVE_VALIDATION_INCOMPLETE_TILE_PLACEMENT,
  ERROR_STATUS_MOVE_VALIDATION_EXCESS_FIELDS,
  ERROR_STATUS_MOVE_VALIDATION_MISSING_FIELDS,
  ERROR_STATUS_MOVE_VALIDATION_EXCESS_PASS_FIELDS,
  ERROR_STATUS_MOVE_VALIDATION_PHONY_WORD_FORMED,
  // Command
  ERROR_STATUS_COMMAND_STILL_RUNNING,
  ERROR_STATUS_COMMAND_NOTHING_TO_STOP,
  // Data filepaths
  ERROR_STATUS_FILEPATH_NULL_PATH,
  ERROR_STATUS_FILEPATH_FILE_NOT_FOUND,
  ERROR_STATUS_FILEPATH_NULL_FILENAME,
  ERROR_STATUS_FILEPATH_FILE_NOT_WRITABLE,
  ERROR_STATUS_FILEPATH_DIRECTORY_NOT_WRITABLE,
  ERROR_STATUS_FILEPATH_NO_MATCHING_FILES,
  ERROR_STATUS_FILEPATH_FAILED_TO_CREATE_DIRECTORY,
  // Letter distribution
  ERROR_STATUS_LD_INVALID_ROW,
  ERROR_STATUS_LD_LEXICON_DEFAULT_NOT_FOUND,
  ERROR_STATUS_LD_NAME_NOT_FOUND,
  ERROR_STATUS_LD_UNSUPPORTED_BOARD_DIM_DEFAULT,
  // Read Write errors
  ERROR_STATUS_RW_FAILED_TO_OPEN_STREAM,
  ERROR_STATUS_RW_MEMORY_ALLOCATION_ERROR,
  ERROR_STATUS_RW_READ_ERROR,
  ERROR_STATUS_RW_WRITE_ERROR,
  // Win Percentage
  ERROR_STATUS_WIN_PCT_NO_DATA_FOUND,
  ERROR_STATUS_WIN_PCT_INVALID_NUMBER_OF_COLUMNS,
  ERROR_STATUS_WIN_PCT_INVALID_SPREAD,
  ERROR_STATUS_WIN_PCT_INVALID_TOTAL_GAMES,
  ERROR_STATUS_WIN_PCT_INVALID_TOTAL_WINS,
  // WMP errors
  ERROR_STATUS_WMP_UNSUPPORTED_VERSION,
  ERROR_STATUS_WMP_INCOMPATIBLE_BOARD_DIM,
  // PAT errors
  ERROR_STATUS_PAT_INVALID_HEADER,
  ERROR_STATUS_PAT_UNSUPPORTED_VERSION,
  ERROR_STATUS_PAT_INVALID_ROW,
  ERROR_STATUS_PAT_POSITIVE_WEIGHT,
  ERROR_STATUS_PAT_WRONG_NUMBER_OF_ROWS,
  ERROR_STATUS_PAT_INVALID_CLASSES_ARG,
  // KLV errors
  ERROR_STATUS_KLV_LINE_EXCEEDS_MAX_LENGTH,
  ERROR_STATUS_KLV_DUPLICATE_LEAVE,
  ERROR_STATUS_KLV_INVALID_LEAVE,
  ERROR_STATUS_KLV_INVALID_ROW,
  // String conversion errors
  ERROR_STATUS_STRING_TO_INT_CONVERSION_FAILED,
  ERROR_STATUS_STRING_TO_DOUBLE_CONVERSION_FAILED,
  ERROR_STATUS_FOUND_SIGN_FOR_UNSIGNED_INT,
  // Load errors
  ERROR_STATUS_XT_URL_MALFORMED,
  ERROR_STATUS_XT_ID_MALFORMED,
  ERROR_STATUS_WOOGLES_URL_MALFORMED,
  ERROR_STATUS_WOOGLES_ID_MALFORMED,
  ERROR_STATUS_INVALID_GCG_URL,
  ERROR_STATUS_INVALID_WOOGLES_GCG_RESPONSE,
  ERROR_STATUS_INVALID_GCG_SOURCE,
  // Endgame errors
  ERROR_STATUS_ENDGAME_BAG_NOT_EMPTY,
  ERROR_STATUS_ENDGAME_PV_INDEX_OUT_OF_RANGE,
  // Pre-endgame (PEG) errors
  ERROR_STATUS_PEG_BAG_OUT_OF_RANGE,
  ERROR_STATUS_PEG_INVALID_STAGE_COUNTS,
  ERROR_STATUS_PEG_INVALID_BAG_ORDER,
  ERROR_STATUS_PEG_EMPTY_NO_MOVES,
  // Commit errors
  ERROR_STATUS_COMMIT_MOVE_INDEX_OUT_OF_RANGE,
  ERROR_STATUS_COMMIT_WAITING_FOR_PASS_OR_CHALLENGE_BONUS,
  ERROR_STATUS_COMMIT_INVALID_PASS_OUT_RACK,
  ERROR_STATUS_COMMIT_PASS_OUT_RACK_NOT_IN_BAG,
  ERROR_STATUS_COMMIT_EXTRANEOUS_ARG,
  ERROR_STATUS_COMMIT_MISSING_EXCHANGE_OR_PLAY,
  ERROR_STATUS_COMMIT_PREVIOUS_PASS_NOT_FOUND,
  ERROR_STATUS_COMMIT_EMPTY_RACK,
  ERROR_STATUS_COMMIT_GAME_OVER,
  // Challenge errors
  ERROR_STATUS_CHALLENGE_NO_PREVIOUS_MOVE,
  ERROR_STATUS_CHALLENGE_ALREADY_CHALLENGED,
  ERROR_STATUS_CHALLENGE_NO_PREVIOUS_TILE_PLACEMENT_MOVE,
  ERROR_STATUS_CHALLENGE_CANNOT_UNCHALLENGE_PHONY_TILES_RETURNED,
  ERROR_STATUS_CHALLENGE_NO_PREVIOUS_CHALLENGE_BONUS,
  // Time penalty errors
  ERROR_STATUS_TIME_PENALTY_UNRECOGNIZED_PLAYER_NICKNAME,
  ERROR_STATUS_TIME_PENALTY_INVALID_VALUE,
  ERROR_STATUS_TIME_PENALTY_NO_PREVIOUS_CUMULATIVE_SCORE,
  // Export errors
  ERROR_STATUS_EXPORT_NO_GAME_EVENTS,
  // Note errors
  ERROR_STATUS_NOTE_NO_GAME_EVENTS,
  ERROR_STATUS_NOTE_NO_MOVES_TO_INTERPOLATE,
  ERROR_STATUS_NOTE_MOVE_INDEX_OUT_OF_RANGE,
  // Show errors
  ERROR_STATUS_NO_MOVES_TO_SHOW,
  ERROR_STATUS_NO_INFERENCE_TO_SHOW,
  ERROR_STATUS_NO_ENDGAME_TO_SHOW,
  ERROR_STATUS_NO_PEG_TO_SHOW,
  // Heat map errors
  ERROR_STATUS_NO_HEAT_MAP_TO_SHOW,
  ERROR_STATUS_HEAT_MAP_MOVE_INDEX_OUT_OF_RANGE,
  ERROR_STATUS_EXTRANEOUS_HEAT_MAP_ARG,
  ERROR_STATUS_HEAT_MAP_PLY_INDEX_OUT_OF_RANGE,
  ERROR_STATUS_HEAT_MAP_UNRECOGNIZED_TYPE,
  // Command API errors
  ERROR_STATUS_CMD_API_UNINITIALIZED,
  // Appended rather than grouped so that no existing code changes value.
  ERROR_STATUS_CONFIG_WIN_PCT_TOO_SMALL,
  ERROR_STATUS_WIN_PCT_INVALID_HEADER,
  ERROR_STATUS_WIN_PCT_INVALID_ROW,
  // Contribution client errors
  ERROR_STATUS_HTTP_UNAVAILABLE,
  ERROR_STATUS_HTTP_REQUEST_FAILED,
  ERROR_STATUS_RANDOM_UNAVAILABLE,
  ERROR_STATUS_FILE_PERMISSIONS_FAILED,
  ERROR_STATUS_JSON_PARSE_FAILED,
  ERROR_STATUS_JSON_FIELD_MISSING,
  ERROR_STATUS_JSON_FIELD_WRONG_TYPE,
  ERROR_STATUS_CONTRIBUTE_SETTINGS_MISSING,
  ERROR_STATUS_CONTRIBUTE_SETTINGS_MALFORMED,
  ERROR_STATUS_CONTRIBUTE_SERVER_ERROR,
  // A wordmap built here does not have the SHA-256 the
  // claimed job pins for it. Handled by handing the claim back with reason
  // "derived_mismatch" rather than by submitting a failed result: the task is
  // fine, this build cannot reproduce the file, and the server needs to see
  // both hashes.
  ERROR_STATUS_CONTRIBUTE_DERIVED_MISMATCH,
  // A stop request arrived while this worker waited for another process to
  // finish building a derived file it needs. The task is handed back.
  ERROR_STATUS_CONTRIBUTE_INTERRUPTED,
  // An endgame or pre-endgame solve chose no move for an autoplay player.
  ERROR_STATUS_AUTOPLAY_SOLVER_NO_MOVE,
  // A player's endgame / pre-endgame settings are out of range.
  ERROR_STATUS_AUTOPLAY_INVALID_SOLVER_SETTINGS,
  ERROR_STATUS_PAT_UTILITY_WIN_PCT,
  ERROR_STATUS_ENDGAME_INVALID_ACTUAL_MOVE,
  ERROR_STATUS_CMD_API_WORD_MAP,
  ERROR_STATUS_PEG_MEMORY_BUDGET_TOO_SMALL,
  // `data fetch`: the manifest is malformed or names a path outside the data
  // directory, or a downloaded file's size or SHA-256 is not the listed one.
  ERROR_STATUS_DATA_FETCH_MANIFEST_INVALID,
  ERROR_STATUS_DATA_FETCH_FILE_MISMATCH,
  ERROR_STATUS_WMP_RESULT_TOO_LARGE,
  // peg's first argument is not a candidate set, `peg only` has no moves,
  // `peg resume` has some, a move list holds an exchange, or -pnoprune (which
  // was removed) was given.
  ERROR_STATUS_PEG_INVALID_CANDIDATE_SET,
  ERROR_STATUS_PEG_ONLY_NEEDS_MOVES,
  ERROR_STATUS_PEG_RESUME_TAKES_NO_MOVES,
  ERROR_STATUS_PEG_EXCHANGE_IN_MOVE_LIST,
  ERROR_STATUS_PEG_NOPRUNE_REMOVED,
  // Census errors
  ERROR_STATUS_CENSUS_INVALID_LATTICE,
  ERROR_STATUS_CENSUS_MALFORMED_RECIPE,
  ERROR_STATUS_CENSUS_UNSUPPORTED_GAME,
  // Pass inference errors
  ERROR_STATUS_PASS_INFERENCE_UNSUPPORTED_GAME,
  ERROR_STATUS_PASS_INFERENCE_TABLE_MISMATCH,
  ERROR_STATUS_LEAVE_BLEND_INVALID_WEIGHT,
  // Threats errors
  ERROR_STATUS_THREATS_UNSUPPORTED_GAME,
  ERROR_STATUS_THREATS_OPP_RACK_NOT_IN_BAG,
  ERROR_STATUS_THREATS_EXTRANEOUS_ARG,
  // A pre-endgame adjustment file has a malformed row, an index out of range
  // or an index given twice.
  ERROR_STATUS_PEG_ADJUST_INVALID_ROW,
  // pegfit was asked to fit while the players have different pre-endgame
  // adjustments loaded.
  ERROR_STATUS_PEG_FIT_DIFFERENT_TABLES,
  // An inference temperature file has a malformed row, a temperature out of
  // range, bags not in ascending order or an exchange row given twice.
  ERROR_STATUS_INFERENCE_TEMPERATURES_INVALID_ROW,
  // inftempfit's self-play gave no tile placements to fit to.
  ERROR_STATUS_INFERENCE_TEMPERATURE_FIT_NO_PLAYS,
  // p1 or p2 gave a player the other player's name or nickname, which a GCG
  // can't hold.
  ERROR_STATUS_DUPLICATE_PLAYER_NAMES,
  // A game record's exchange given by its count alone ("-5") throws in no
  // tiles, or more than a rack holds.
  ERROR_STATUS_MOVE_VALIDATION_UNKNOWN_EXCHANGE_COUNT,
  // A game record's rack with unknown tiles ('_') lacks letters its move
  // uses, more of them than it has unknown tiles.
  ERROR_STATUS_GCG_PARSE_UNKNOWN_TILES_EXCEEDED,
  // A build whose RACK_SIZE is over SMALL_MOVE_MAX_TILES was asked for a solve
  // that a small move can't hold the plays of.
  ERROR_STATUS_ENDGAME_RACK_TOO_LARGE,
  ERROR_STATUS_PEG_RACK_SIZE_UNSUPPORTED,
  // A letter distribution has more letters than a big wordmap can tell apart.
  ERROR_STATUS_WMP_TOO_MANY_LETTERS,
  // A big wordmap's words are of other letters than the letter distribution's.
  ERROR_STATUS_WMP_DIFFERENT_LETTERS,
  // A big wordmap was made from another word graph than the lexicon's.
  ERROR_STATUS_WMP_OTHER_LEXICON,
  // contribute was asked for in a big build, whose results are not known to be
  // the ones that the server compares them with.
  ERROR_STATUS_CONTRIBUTE_BIG_BUILD,
  // A player of a WordSmog game in a big build has neither a wordmap nor a
  // lexicon of alphagrams to take its words from.
  ERROR_STATUS_CONFIG_LOAD_WORDSMOG_WITHOUT_WORDS,
  // If Only's notation in a game of another variant, a swap that the board or
  // the rack does not allow, entries for a play's blanks that do not fit them,
  // and a flip in a play that scores too little for one.
  ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_NOT_ALLOWED,
  ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP,
  ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS,
  ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_SCORE_TOO_LOW,
  // The entries for the blanks on an If Only CGP's board do not fit them.
  ERROR_STATUS_CGP_PARSE_IF_ONLY_BLANKS,
  // A solver or an inference was asked for in a game of a variant whose words
  // or moves it does not know, or PAT weights for WordSmog, which a big build
  // plays without them.
  ERROR_STATUS_ENDGAME_UNSUPPORTED_VARIANT,
  ERROR_STATUS_PEG_UNSUPPORTED_VARIANT,
  ERROR_STATUS_INFERENCE_UNSUPPORTED_VARIANT,
  ERROR_STATUS_PAT_GEN_UNSUPPORTED_VARIANT,
} error_code_t;

typedef enum {
  LOG_TRACE,
  LOG_DEBUG,
  LOG_INFO,
  LOG_WARN,
  LOG_FATAL,
} log_level_t;

#define log_trace(...) log_with_info(LOG_TRACE, __FILE__, __LINE__, __VA_ARGS__)
#define log_debug(...) log_with_info(LOG_DEBUG, __FILE__, __LINE__, __VA_ARGS__)
#define log_info(...) log_with_info(LOG_INFO, __FILE__, __LINE__, __VA_ARGS__)
#define log_warn(...) log_with_info(LOG_WARN, __FILE__, __LINE__, __VA_ARGS__)
#define log_fatal(...) log_with_info(LOG_FATAL, __FILE__, __LINE__, __VA_ARGS__)

void log_with_info(log_level_t log_level, const char *caller_filename,
                   int caller_line, const char *format, ...)
    CFORMAT_PRINTF(4, 5);

FILE *get_stream_out(void);
FILE *get_stream_err(void);
FILE *get_stream_in(void);
void write_to_stream_out(const char *fmt, ...) CFORMAT_PRINTF(1, 2);
void write_to_stream_err(const char *fmt, ...) CFORMAT_PRINTF(1, 2);
void write_to_stream(FILE *stream, const char *fmt, ...) CFORMAT_PRINTF(2, 3);
int64_t getline_ignore_carriage_return(char **lineptr, size_t *n, FILE *stream);
// A line from `stream` without its line end (\n or \r\n), which the caller
// frees, or NULL at its end.
char *read_line_from_stream(FILE *stream);
char *read_line_from_stream_in(void);

// Has io_wait_before_close read its line through `reader` (the caller frees
// what it returns) rather than from the input stream itself: the command
// loop's input reader sets it, so that a read it already has under way gets
// the Enter rather than taking it first.
void io_set_line_reader(char *(*reader)(void));

// If this process owns its console window (cterm_owns_console), asks the user
// to press Enter and waits, so that the last thing printed (an error, say)
// stays on screen rather than vanishing with the window. Does nothing
// otherwise. log_fatal calls it before aborting.
void io_wait_before_close(void);

// WARNING: This function should only be called once at startup or for testing
void log_set_level(log_level_t new_log_level);

// WARNING: This function should only be used for testing
void io_set_stream_out(FILE *stream);

// WARNING: This function should only be used for testing
void io_reset_stream_out(void);

// WARNING: This function should only be used for testing
void io_set_stream_err(FILE *stream);

// WARNING: This function should only be used for testing
void io_reset_stream_err(void);

// WARNING: This function should only be used for testing
void io_set_stream_in(FILE *stream);

// WARNING: This function should only be used for testing
void io_reset_stream_in(void);

char *format_string_with_va_list(const char *format, va_list *args);
char *get_formatted_string(const char *format, ...) CFORMAT_PRINTF(1, 2);
void fflush_or_die(FILE *stream);
void snprintf_or_die(char *buf, size_t buf_size, const char *format, ...)
    CFORMAT_PRINTF(3, 4);
void *malloc_or_die(size_t size);
void *calloc_or_die(size_t num, size_t size);
void *realloc_or_die(void *realloc_target, size_t size);

typedef struct ErrorStack ErrorStack;

ErrorStack *error_stack_create(void);
void error_stack_destroy(ErrorStack *error_stack);
void error_stack_push(ErrorStack *error_stack, error_code_t error_code,
                      char *msg);
error_code_t error_stack_top(ErrorStack *error_stack);
char *error_stack_get_string_and_reset(ErrorStack *error_stack);
void error_stack_print_and_reset(ErrorStack *error_stack);
bool error_stack_is_empty(const ErrorStack *error_stack);

void error_stack_reset(ErrorStack *error_stack);

void fseek_or_die(FILE *stream, int64_t offset, int whence);
char *get_string_from_file_handle(FILE *file_handle, const char *filename,
                                  ErrorStack *error_stack);
char *get_string_from_file(const char *filename, ErrorStack *error_stack);
void write_string_to_file(const char *filename, const char *mode,
                          const char *string, ErrorStack *error_stack);
void append_string_to_file(const char *filename, const char *string,
                           ErrorStack *error_stack);
FILE *fopen_or_die(const char *filename, const char *mode);
// Creates `filename` with `mode` ("w" or "wb"), failing with an error if it
// already exists: C11's "x" mode, which C99 lacks (see cfile_open).
FILE *fopen_exclusive_safe(const char *filename, const char *mode,
                           ErrorStack *error_stack);
FILE *fopen_safe(const char *filename, const char *mode,
                 ErrorStack *error_stack);
void fclose_or_die(FILE *stream);
void fwrite_or_die(const void *ptr, size_t size, size_t nmemb, FILE *stream,
                   const char *description);
void fprintf_or_die(FILE *stream, const char *format, ...) CFORMAT_PRINTF(2, 3);

bool path_is_directory(const char *path);

// Identity of a file's *contents*, as far as the filesystem can report it:
// size, mtime, inode and ctime, the times to the nanosecond where the
// filesystem records them. Two calls return the same string only if nothing
// has written to or replaced the file in between. Returns NULL if the file
// cannot be stat'ed; the caller frees.
char *get_file_identity(const char *path);

// Removes what unfinished writes of `filename` left beside it -- a process
// killed while writing a 1.9 GB table leaves its whole temporary behind, and
// nothing else would ever remove it -- once untouched for an hour, so not a
// write still under way. Best effort: a failure here costs disk, never the
// write.
void remove_stale_temporary_siblings(const char *filename);

// A name beside `filename` for writing it in full before renaming it into
// place -- `<filename>.<pid>-<n>-<ns>.tmp` -- so that no reader, and no other
// process writing the same file, ever sees half of it. Open it exclusively
// (fopen_exclusive_safe): two containers sharing a volume can both be PID 1.
// Calls remove_stale_temporary_siblings first. The caller frees.
char *temporary_sibling(const char *filename);

// Renames `temporary` over `filename`, or removes it and pushes an error
// naming `what` if it cannot. Frees nothing.
void rename_into_place(const char *temporary, const char *filename,
                       const char *what, ErrorStack *error_stack);

// Returns a sorted, heap-allocated array of filenames ending with suffix found
// in dir_path. *num_files is set to the count. Caller frees each string and
// the array. On error, pushes to error_stack and returns NULL.
char **get_files_in_directory(const char *dir_path, const char *suffix,
                              int *num_files, ErrorStack *error_stack);

#endif
