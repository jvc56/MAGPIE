#include "command_test.h"

#include "../src/compat/cpthread.h"
#include "../src/compat/cpthread_defs.h"
#include "../src/compat/ctime.h"
#include "../src/compat/linenoise.h"
#include "../src/def/exec_defs.h"
#include "../src/def/thread_control_defs.h"
#include "../src/ent/move.h"
#include "../src/ent/thread_control.h"
#include "../src/impl/command_input.h"
#include "../src/impl/config.h"
#include "../src/impl/exec.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_constants.h"
#include "test_platform.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

#define DEFAULT_NAP_TIME 0.01

enum {
  // How long a line editor test waits for the editor's prompt before
  // failing, so that an editor that never reads what was typed fails rather
  // than hangs.
  LINE_EDITOR_TIMEOUT_SECONDS = 30,
};

typedef struct ProcessArgs {
  const char *arg_string;
  const char *output_substr;
  int expected_outerror_line_count;
  const char *outerror_substr;
  // Whether the run keeps the savesettings default rather than turning it
  // off when the command does not set it.
  bool default_save_settings;
  bool finished;
  cpthread_mutex_t finished_mutex;
} ProcessArgs;

typedef struct AsyncArgs {
  Config *config;
  ErrorStack *error_stack;
  const char *cmd;
} AsyncArgs;

typedef struct MainArgs {
  int argc;
  char **argv;
} MainArgs;

ProcessArgs *process_args_create(const char *arg_string,
                                 const char *output_substr,
                                 int expected_outerror_line_count,
                                 const char *outerror_substr) {
  ProcessArgs *process_args = malloc_or_die(sizeof(ProcessArgs));
  process_args->arg_string = arg_string;
  process_args->output_substr = output_substr;
  process_args->expected_outerror_line_count = expected_outerror_line_count;
  process_args->outerror_substr = outerror_substr;
  process_args->default_save_settings = false;
  process_args->finished = false;
  cpthread_mutex_init(&process_args->finished_mutex);
  return process_args;
}

void process_args_destroy(ProcessArgs *process_args) {
  if (!process_args) {
    return;
  }
  // All strings are owned by the caller
  free(process_args);
}

bool get_process_args_finished(ProcessArgs *process_args) {
  bool finished;
  cpthread_mutex_lock(&process_args->finished_mutex);
  finished = process_args->finished;
  cpthread_mutex_unlock(&process_args->finished_mutex);
  return finished;
}

void set_process_args_finished(ProcessArgs *process_args, bool finished) {
  cpthread_mutex_lock(&process_args->finished_mutex);
  process_args->finished = finished;
  cpthread_mutex_unlock(&process_args->finished_mutex);
}

MainArgs *get_main_args_from_string(const char *arg_string) {
  StringSplitter *arg_string_splitter =
      split_string_by_whitespace(arg_string, true);
  MainArgs *main_args = malloc_or_die(sizeof(MainArgs));
  main_args->argc = string_splitter_get_number_of_items(arg_string_splitter);
  main_args->argv = malloc_or_die(sizeof(char *) * main_args->argc);
  for (int i = 0; i < main_args->argc; i++) {
    main_args->argv[i] = get_formatted_string(
        "%s", string_splitter_get_item(arg_string_splitter, i));
  }
  string_splitter_destroy(arg_string_splitter);
  return main_args;
}

void main_args_destroy(MainArgs *main_args) {
  if (!main_args) {
    return;
  }
  for (int i = 0; i < main_args->argc; i++) {
    free(main_args->argv[i]);
  }
  free(main_args->argv);
  free(main_args);
}

void command_test_set_stream_in(FILE *stream) {
  io_set_stream_in(stream);
  linenoise_set_stream_in(stream);
}

void command_test_reset_stream_in(void) {
  io_reset_stream_in();
  linenoise_set_stream_in(NULL);
}

void command_test_set_stream_out(FILE *stream) {
  io_set_stream_out(stream);
  linenoise_set_stream_out(stream);
}

void command_test_reset_stream_out(void) {
  io_reset_stream_out();
  linenoise_set_stream_out(NULL);
}

void command_test_set_stream_err(FILE *stream) { io_set_stream_err(stream); }

void command_test_reset_stream_err(void) { io_reset_stream_err(); }

void block_for_search(const Config *config, int max_seconds) {
  // Poll for the end of the command
  double seconds_elapsed = 0;
  ThreadControl *thread_control = config_get_thread_control(config);
  while (true) {
    if (thread_control_get_status(thread_control) ==
        THREAD_CONTROL_STATUS_FINISHED) {
      break;
    }
    ctime_nap(DEFAULT_NAP_TIME);
    seconds_elapsed += DEFAULT_NAP_TIME;
    if (seconds_elapsed >= (double)max_seconds) {
      log_fatal("Test aborted after searching for %d seconds\n", max_seconds);
    }
  }
}

void block_for_process_command(ProcessArgs *process_args, int max_seconds) {
  // Poll for the end of the process
  double seconds_elapsed = 0;
  while (1) {
    if (get_process_args_finished(process_args)) {
      break;
    }
    ctime_nap(DEFAULT_NAP_TIME);
    seconds_elapsed += DEFAULT_NAP_TIME;
    if (seconds_elapsed >= (double)max_seconds) {
      log_fatal("Test aborted after processing for %d seconds\n", max_seconds);
    }
  }
}

void *sync_cmd_thread_worker(void *uncasted_args) {
  AsyncArgs *args = (AsyncArgs *)uncasted_args;
  execute_command_sync(args->config, args->error_stack, args->cmd);
  return NULL;
}

void assert_command_status_and_output(Config *config, const char *command,
                                      bool should_exit, int seconds_to_wait,
                                      int expected_outerror_line_count) {
  char *test_output_filename = get_test_filename("output");
  char *test_outerror_filename = get_test_filename("outerror");

  // Reset the contents of output
  fclose_or_die(fopen_or_die(test_output_filename, "w"));

  FILE *output_fh = fopen_or_die(test_output_filename, "w");
  FILE *errorout_fh = fopen_or_die(test_outerror_filename, "w");

  command_test_set_stream_out(output_fh);
  command_test_set_stream_err(errorout_fh);

  ErrorStack *error_stack = error_stack_create();

  AsyncArgs async_args;
  async_args.config = config;
  async_args.error_stack = error_stack;
  async_args.cmd = command;
  cpthread_t sync_cmd_thread;
  cpthread_create(&sync_cmd_thread, sync_cmd_thread_worker, &async_args);

  // Let the async command start up
  ctime_nap(DEFAULT_NAP_TIME);

  if (should_exit) {
    char *status_string = command_search_status(config, true);
    free(status_string);
  }
  block_for_search(config, seconds_to_wait);
  // The worker reads async_args, which lives on this stack, and a worker the
  // scheduler starts late can find the previous command's FINISHED status
  // still set, so block_for_search may return before it has run: wait for it.
  cpthread_join(sync_cmd_thread);

  if (!error_stack_is_empty(error_stack)) {
    error_stack_print_and_reset(error_stack);
  }

  fclose_or_die(errorout_fh);

  char *test_outerror = get_string_from_file_or_die(test_outerror_filename);
  int newlines_in_outerror = count_newlines(test_outerror);

  bool fail_test = false;
  if (newlines_in_outerror != expected_outerror_line_count) {
    printf(
        "assert output: error counts do not match %d != %d\nfor command: %s\n",
        newlines_in_outerror, expected_outerror_line_count, command);
    printf("got outerror: >%s<\n", test_outerror);
    fail_test = true;
  }

  if (fail_test) {
    abort();
  }

  free(test_outerror);
  free(test_output_filename);
  free(test_outerror_filename);
  command_test_reset_stream_out();
  command_test_reset_stream_err();
  error_stack_destroy(error_stack);
}

void test_command_execution(void) {
  Config *config = config_create_default_test();

  assert_command_status_and_output(config, "set -printonfinish true", false, 5,
                                   0);

  assert_command_status_and_output(config, "sim -lex CSW21 -it 1000 -plies 2h3",
                                   false, 5, 2);

  assert_command_status_and_output(
      config,
      "cgp 15/15/15/15/15/15/15/15/3ABCDEFG5/15/15/15/15/15/15 "
      "ABC5DF/YXZ 0/0 0 -lex CSW21",
      false, 5, 1);

  // Test load cgp
  assert_command_status_and_output(config, "cgp " ION_OPENING_CGP, false, 5, 0);

  // Sim finishing probabilistically
  // Get moves from just user input
  assert_command_status_and_output(config, "cgp " ZILLION_OPENING_CGP, false, 1,
                                   0);
  assert_command_status_and_output(
      config, "addmoves 8F LIN,8D ZILLION,8F ZILLION", false, 5, 0);

  const MoveList *ml = config_get_move_list(config);
  assert(move_list_get_count(ml) == 3);

  assert_command_status_and_output(
      config,
      "sim -plies 2 -scond 95 -threads 8 -it 100000 -minp 50 -pfreq 5000000",
      false, 60, 0);

  assert(move_list_get_count(ml) == 3);

  assert_command_status_and_output(config, "cgp " ZILLION_OPENING_CGP, false, 5,
                                   0);
  // Confirm that loading a cgp resets the movelist
  assert(move_list_get_count(ml) == 0);

  // Add moves before generating to confirm that the gen command
  // resets the movelist
  assert_command_status_and_output(
      config, "addmoves  8f NIL,8F LIN,8D ZILLION,8F ZILLION", false, 5, 0);

  assert_command_status_and_output(config, "cgp " ZILLION_OPENING_CGP, false, 5,
                                   0);

  // Sim a single iterations
  // Get 18 moves from move gen and confirm movelist was reset.
  assert_command_status_and_output(config, "gen -numplays 18 ", false, 5, 0);
  // Add 4 more moves:
  // 2 already exist
  // 2 are new
  // To get 20 total moves
  assert_command_status_and_output(
      config, "addmoves 8f NIL,8F LIN,8D ZILLION,8F ZILLION", false, 5, 0);
  assert_command_status_and_output(
      config, "sim -plies 2 -scond none -threads 8 -it 1 -pfreq 70", false, 60,
      0);

  // Sim finishes with max iterations
  // Add user input moves that will be
  // cleared by the subsequent movegen command.
  assert_command_status_and_output(config, "r SOI", false, 5, 0);
  assert_command_status_and_output(config, "addmoves ex SOI,ex IO,ex S", false,
                                   5, 0);
  assert_command_status_and_output(config, "cgp " DELDAR_VS_HARSHAN_CGP, false,
                                   5, 0);
  // Get all moves through move gen
  assert_command_status_and_output(config, "gen -numplays 15", false, 5, 0);
  assert_command_status_and_output(
      config, "sim -plies 2 -threads 10 -it 200 -pfreq 60 -scond none ", false,
      60, 0);

  assert_command_status_and_output(config, "cgp " DELDAR_VS_HARSHAN_CGP, false,
                                   5, 0);
  // Sim interrupted by user
  assert_command_status_and_output(config, "gen -numplays 15", false, 5, 0);
  assert_command_status_and_output(
      config, "sim -plies 2 -threads 10 -it 1000000 -pfreq 1000000", true, 5,
      0);

  // Infer finishes normally
  assert_command_status_and_output(config, "cgp " EMPTY_CGP, false, 5, 0);
  assert_command_status_and_output(
      config, "infer 1 MUZAKY 58 -numplays 20 -threads 4 ", false, 60, 0);

  // Infer interrupted
  assert_command_status_and_output(config, "cgp " EMPTY_CGP, false, 5, 0);
  assert_command_status_and_output(config, "infer 1 3 -numplays 20 -threads 3 ",
                                   true, 5, 1);

  // Autoplay finishes normally
  assert_command_status_and_output(
      config,
      "autoplay game 10 -lex CSW21 -s1 equity -s2 equity "
      "-r1 best -r2 best -numplays 1 -threads 3 -gp true",
      false, 30, 0);

  // Autoplay interrupted
  assert_command_status_and_output(
      config,
      "autoplay game 10000000 -lex CSW21 -s1 equity -s2 equity "
      "-r1 best -r2 best -threads 5 -hr false -gp false",
      true, 5, 0);

  assert_command_status_and_output(
      config,
      "autoplay game 10 -lex CSW21 -s1 equity -s2 equity "
      "-r1 best -r2 best -threads 1 -hr false -gp true -pfreq 4",
      false, 30, 0);

  assert_command_status_and_output(
      config,
      "autoplay game 10 -lex CSW21 -s1 equity -s2 equity "
      "-r1 best -r2 best -threads 1 -hr true -gp false -pfreq 0",
      false, 30, 0);

  assert_command_status_and_output(
      config,
      "autoplay game 50 -l1 CSW21 -l2 NWL20 -s1 equity -s2 equity "
      "-r1 best -r2 best -threads 1 -hr true -gp true",
      false, 30, 0);

  // Catalan
  assert_command_status_and_output(config, "cgp " CATALAN_CGP, false, 5, 0);
  assert_command_status_and_output(config, "gen -r1 all -r2 all -numplays 15",
                                   false, 5, 0);
  assert_command_status_and_output(
      config, "sim -plies 2 -threads 10 -it 200 -pfreq 60 -scond none ", false,
      60, 0);
  assert_command_status_and_output(config, "cgp " EMPTY_CATALAN_CGP, false, 5,
                                   0);
  assert_command_status_and_output(
      config, "infer 1 AIMSX 52 -numplays 20 -threads 4 -pfreq 1000000", false,
      60, 0);

  assert_command_status_and_output(
      config,
      "autoplay game 10 -s1 equity -s2 equity -r1 "
      "best -r2 best -numplays 1  -hr false -gp false ",
      false, 30, 0);
  // CSW
  assert_command_status_and_output(config, "cgp " DELDAR_VS_HARSHAN_CGP, false,
                                   5, 0);
  assert_command_status_and_output(config, "gen -r1 all -r2 all -numplays 15",
                                   false, 5, 0);
  assert_command_status_and_output(
      config, "sim -plies 2 -threads 10 -it 200 -pfreq 60 -scond none ", false,
      60, 0);

  assert_command_status_and_output(config, "cgp " EMPTY_CGP, false, 5, 0);
  assert_command_status_and_output(
      config, "infer 1 DGINR 18 -numplays 20 -threads 4 -pfreq 1000000 ", false,
      60, 0);

  assert_command_status_and_output(
      config,
      "autoplay game 10 -lex CSW21 -s1 equity -s2 equity "
      "-r1 best -r2 best -numplays 1 -gp false ",
      false, 30, 0);
  // Polish
  // Turn off word maps for Polish
  assert_command_status_and_output(config, "set -wmp false", false, 5, 0);
  assert_command_status_and_output(config, "cgp " POLISH_CGP, false, 5, 0);
  assert_command_status_and_output(config, "gen -r1 all -r2 all -numplays 15",
                                   false, 5, 0);
  assert_command_status_and_output(
      config, "sim -plies 2 -threads 10 -it 200 -pfreq 60 -scond none ", false,
      60, 0);

  assert_command_status_and_output(config, "cgp " EMPTY_POLISH_CGP, false, 5,
                                   0);
  assert_command_status_and_output(config,
                                   "infer 1 HUJA 20 -numplays 20 -pfreq "
                                   "1000000 -threads 4",
                                   false, 60, 0);

  assert_command_status_and_output(
      config,
      "autoplay game 10 -s1 equity -s2 equity -r1 best "
      "-r2 best -numplays 1 -lex OSPS49 -hr false -gp false",
      false, 30, 0);
  config_destroy(config);
}

// Runs MAGPIE on `arg_string`. Unless `default_save_settings` is true or the
// command sets -savesettings itself, the run neither loads nor saves the test
// settings file, so one test's settings never reach another.
static void run_process_command(const char *arg_string,
                                const char *output_substr,
                                int expected_outerror_line_count,
                                const char *outerror_substr,
                                bool default_save_settings) {

  char *test_output_filename = get_test_filename("output");
  char *test_outerror_filename = get_test_filename("outerror");

  const char *disable_save_settings = "";
  if (!default_save_settings && !has_substring(arg_string, "-saves")) {
    disable_save_settings = " -savesettings false";
  }
  // PAT off, as in the tests' default config (see
  // config_create_default_test): a lexicon would bring its own, and a run
  // with it takes longer than these tests wait for one.
  const char *disable_pat =
      has_substring(arg_string, "-pat") ? "" : " -pat none";
  char *arg_string_with_exec = get_formatted_string(
      "./bin/magpie %s%s%s", arg_string, disable_save_settings, disable_pat);

  // Reset the contents of output
  fclose_or_die(fopen_or_die(test_output_filename, "w"));

  FILE *output_fh = fopen_or_die(test_output_filename, "w");
  FILE *errorout_fh = fopen_or_die(test_outerror_filename, "w");

  command_test_set_stream_out(output_fh);
  command_test_set_stream_err(errorout_fh);

  MainArgs *main_args = get_main_args_from_string(arg_string_with_exec);
  ConfigArgs config_args = {.data_paths = DEFAULT_TEST_DATA_PATH,
                            .settings_filename = DEFAULT_TEST_SETTINGS_FILENAME,
                            .use_wmp = true};

  process_command_with_config_args(main_args->argc, main_args->argv,
                                   &config_args);
  main_args_destroy(main_args);

  char *test_output = get_string_from_file_or_die(test_output_filename);
  char *test_outerror = get_string_from_file_or_die(test_outerror_filename);

  if (!has_substring(test_output, output_substr)) {
    printf("pattern not found in output:\n%s\n***\n%s\n", test_output,
           output_substr);
    printf("***\nerrorout:\n%s\n", test_outerror);
    assert(0);
  }

  if (!has_substring(test_outerror, outerror_substr)) {
    printf("pattern not found in error:\n%s\n***\n%s\n", test_outerror,
           outerror_substr);
    assert(0);
  }

  int newlines_in_outerror = count_newlines(test_outerror);
  if (newlines_in_outerror != expected_outerror_line_count) {
    printf("test process command: error counts do not match %d != %d\nfor "
           "command: %s\n",
           newlines_in_outerror, expected_outerror_line_count, arg_string);
    printf("got:\n%s\n", test_outerror);
    assert(0);
  }

  free(test_output);
  free(test_outerror);
  delete_file(test_output_filename);
  delete_file(test_outerror_filename);
  free(test_output_filename);
  free(test_outerror_filename);
  free(arg_string_with_exec);
  command_test_reset_stream_out();
  command_test_reset_stream_err();
}

void test_process_command(const char *arg_string, const char *output_substr,
                          int expected_outerror_line_count,
                          const char *outerror_substr) {
  run_process_command(arg_string, output_substr, expected_outerror_line_count,
                      outerror_substr, false);
}

void test_exec_single_command(void) {
  char *plies_error_substr = get_formatted_string(
      "error %d", ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG);
  test_process_command("sim -lex CSW21 -it 10 -plies 2h3 -printonfinish true",
                       NULL, 2, plies_error_substr);
  free(plies_error_substr);

  test_process_command("infer 1 MUZAKY 58 -numplays 20 -threads 4 -lex CSW21 "
                       "-printonfinish true",
                       "Total target racks", 0, NULL);
}

void *test_process_command_async(void *uncasted_process_args) {
  ProcessArgs *process_args = (ProcessArgs *)uncasted_process_args;
  run_process_command(process_args->arg_string, process_args->output_substr,
                      process_args->expected_outerror_line_count,
                      process_args->outerror_substr,
                      process_args->default_save_settings);
  set_process_args_finished(process_args, true);
  return NULL;
}

void test_exec_async_command(void) {
  FILE *input_reader = NULL;
  FILE *input_writer = NULL;
  test_platform_open_pipe(&input_reader, &input_writer);
  command_test_set_stream_in(input_reader);

  // Input comes from a pipe rather than a terminal, so a command sent
  // while another runs is queued rather than rejected.
  ProcessArgs *process_args = process_args_create(
      "set -mode async -printonfinish true", "autoplay", 0, "");

  cpthread_t cmd_execution_thread;
  cpthread_create(&cmd_execution_thread, test_process_command_async,
                  process_args);
  cpthread_detach(cmd_execution_thread);

  ctime_nap(1.0);
  fprintf_or_die(input_writer,
                 "set -r1 best -r2 best -it 1 -numplays 1 -threads 1\n");
  fflush_or_die(input_writer);
  ctime_nap(1.0);
  fprintf_or_die(
      input_writer,
      "autoplay game 1 -lex CSW21 -s1 equity -s2 equity -gp false\n");
  fflush_or_die(input_writer);
  ctime_nap(1.0);
  fprintf_or_die(
      input_writer,
      "autoplay game 10000000 -lex CSW21 -s1 equity -s2 equity  -gp false\n");
  fflush_or_die(input_writer);
  // Try to immediately start another command while the previous one
  // is still running. From a pipe this is queued and runs after the stop
  // below.
  fprintf_or_die(
      input_writer,
      "autoplay game 1 -lex CSW21 -s1 equity -s2 equity -gp false\n");
  fflush_or_die(input_writer);
  ctime_nap(1.0);
  // Make sure the status command doesn't crash anything
  fprintf_or_die(input_writer, ASYNC_STATUS_COMMAND_STRING);
  fprintf_or_die(input_writer, "\n");
  fflush_or_die(input_writer);
  ctime_nap(1.0);
  // Interrupt the autoplay which won't finish in 1 second
  fprintf_or_die(input_writer, ASYNC_STOP_COMMAND_STRING);
  fprintf_or_die(input_writer, "\n");
  fflush_or_die(input_writer);
  ctime_nap(1.0);
  fprintf_or_die(input_writer, TERMINATE_KEYWORD "\n");
  fflush_or_die(input_writer);
  ctime_nap(1.0);

  // Wait for magpie to quit
  block_for_process_command(process_args, 5);

  fclose_or_die(input_writer);
  command_input_release_stream(input_reader);
  fclose_or_die(input_reader);
  process_args_destroy(process_args);
  command_test_reset_stream_in();
}

// A script fed from a file (not a terminal) in async mode: lines that
// arrive while a command runs are queued and run in order, not dropped
// as unrecognized async commands.
void test_exec_async_script(void) {
  char *test_input_filename = get_test_filename("input");

  // Reset the contents of input
  delete_file(test_input_filename);

  FILE *input_writer = fopen_or_die(test_input_filename, "w+");
  FILE *input_reader = fopen_or_die(test_input_filename, "r");
  command_test_set_stream_in(input_reader);

  ProcessArgs *process_args = process_args_create(
      "set -mode async -printonfinish true -lex CSW21 -s1 equity -s2 equity "
      "-r1 best -r2 best -numplays 1 -threads 1 -gp false",
      "Games Played: 3", 0, "");

  cpthread_t cmd_execution_thread;
  cpthread_create(&cmd_execution_thread, test_process_command_async,
                  process_args);
  cpthread_detach(cmd_execution_thread);

  write_to_stream(input_writer, "autoplay games 50\n");
  write_to_stream(input_writer, "autoplay games 3\n");
  write_to_stream(input_writer, TERMINATE_KEYWORD "\n");
  fclose_or_die(input_writer);

  // Wait for magpie to quit
  block_for_process_command(process_args, 60);

  command_input_release_stream(input_reader);
  fclose_or_die(input_reader);
  delete_file(test_input_filename);
  process_args_destroy(process_args);
  free(test_input_filename);
  command_test_reset_stream_in();
}

void test_exec_sync_command(void) {
  char *test_input_filename = get_test_filename("input");

  // Reset the contents of input
  delete_file(test_input_filename);

  FILE *input_writer = fopen_or_die(test_input_filename, "w+");
  FILE *input_reader = fopen_or_die(test_input_filename, "r");
  command_test_set_stream_in(input_reader);

  char *initial_command = get_formatted_string(
      "cgp %s -printonfinish true -mode sync -hr false", EMPTY_CGP);

  char *config_load_error_substr = get_formatted_string(
      "error %d", ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG);

  ProcessArgs *process_args = process_args_create(
      initial_command, "autoplay games 20", 1, config_load_error_substr);

  cpthread_t cmd_execution_thread;
  cpthread_create(&cmd_execution_thread, test_process_command_async,
                  process_args);
  cpthread_detach(cmd_execution_thread);

  write_to_stream(input_writer, "infer 1 DGINR 18 -numplays 7 -threads 4 "
                                "-pfreq 1000000 -printonfinish true\n");
  write_to_stream(
      input_writer,
      "set -r1 best -r2 b -nump 1 -threads 4  -printonfinish true\n");
  write_to_stream(input_writer, "autoplay game 10 -lex CSW21 -s1 equity -s2 "
                                "equity -gp true  -printonfinish true\n");
  // Stop should have no effect and appear as an error
  write_to_stream(input_writer, ASYNC_STOP_COMMAND_STRING);
  fprintf_or_die(input_writer, "\n");
  write_to_stream(input_writer, TERMINATE_KEYWORD "\n");
  fclose_or_die(input_writer);

  // Wait for magpie to quit
  block_for_process_command(process_args, 30);

  command_input_release_stream(input_reader);
  fclose_or_die(input_reader);
  delete_file(test_input_filename);
  process_args_destroy(process_args);
  free(config_load_error_substr);
  free(test_input_filename);
  free(initial_command);
  command_test_reset_stream_in();
}

static void run_short_autoplay_with_save_settings(const char *initial_cmd,
                                                  bool default_save_settings) {
  // Run the executable with a single command that doesn't change any settings
  // so that when the process finishes it will write to settings.txt file again
  // with the same settings
  char *test_input_filename = get_test_filename("input");

  // Reset the contents of input
  delete_file(test_input_filename);

  FILE *input_writer = fopen_or_die(test_input_filename, "w+");
  FILE *input_reader = fopen_or_die(test_input_filename, "r");
  command_test_set_stream_in(input_reader);

  ProcessArgs *process_args =
      process_args_create(initial_cmd, "autoplay games 2", 0, "");
  process_args->default_save_settings = default_save_settings;

  cpthread_t cmd_execution_thread;
  cpthread_create(&cmd_execution_thread, test_process_command_async,
                  process_args);
  cpthread_detach(cmd_execution_thread);

  write_to_stream(input_writer, "autoplay games 1\n");
  write_to_stream(input_writer, TERMINATE_KEYWORD "\n");
  fclose_or_die(input_writer);

  // Wait for magpie to quit
  block_for_process_command(process_args, 5);

  command_input_release_stream(input_reader);
  fclose_or_die(input_reader);
  delete_file(test_input_filename);
  process_args_destroy(process_args);
  free(test_input_filename);
  command_test_reset_stream_in();
}

void run_short_autoplay(const char *initial_cmd) {
  run_short_autoplay_with_save_settings(initial_cmd, false);
}

void run_short_autoplay_with_terminate_command(const char *initial_cmd,
                                               const char *terminate_command) {
  char *test_input_filename = get_test_filename("input");

  // Reset the contents of input
  delete_file(test_input_filename);

  FILE *input_writer = fopen_or_die(test_input_filename, "w+");
  FILE *input_reader = fopen_or_die(test_input_filename, "r");
  command_test_set_stream_in(input_reader);

  ProcessArgs *process_args =
      process_args_create(initial_cmd, "autoplay games 2", 0, "");

  cpthread_t cmd_execution_thread;
  cpthread_create(&cmd_execution_thread, test_process_command_async,
                  process_args);
  cpthread_detach(cmd_execution_thread);

  write_to_stream(input_writer, "autoplay games 1\n");
  fprintf_or_die(input_writer, "%s\n", terminate_command);
  fclose_or_die(input_writer);

  // Wait for magpie to quit
  block_for_process_command(process_args, 5);

  command_input_release_stream(input_reader);
  fclose_or_die(input_reader);
  delete_file(test_input_filename);
  process_args_destroy(process_args);
  free(test_input_filename);
  command_test_reset_stream_in();
}

// "exit" and "q" should terminate the sync command loop just like "quit".
void test_exec_quit_aliases(void) {
  run_short_autoplay_with_terminate_command(
      "set -mode sync -lex CSW21 -bb 73 -gp true -hr false",
      TERMINATE_KEYWORD_ALIAS_EXIT);
  run_short_autoplay_with_terminate_command(
      "set -mode sync -lex CSW21 -bb 73 -gp true -hr false",
      TERMINATE_KEYWORD_ALIAS_SHORT);
}

void test_save_settings(void) {
  const int remove_result = remove(DEFAULT_TEST_SETTINGS_FILENAME);
  if (remove_result != 0) {
    printf("no existing test settings file\n");
  } else {
    printf("removed existing test settings file\n");
  }

  run_short_autoplay("set -mode sync -lex CSW21 -bb 73 -gp true "
                     "-savesettings true -hr false");

  char *save1 = get_string_from_file_or_die(DEFAULT_TEST_SETTINGS_FILENAME);
  // The settings that hold for a whole game are saved; those a command
  // tunes, and savesettings itself, are not.
  assert(has_substring(save1, " -l1 CSW21"));
  assert(has_substring(save1, " -bb 73"));
  assert(has_substring(save1, " -hr false"));
  assert(has_substring(save1, " -fileversion "));
  assert(!has_substring(save1, " -plies "));
  assert(!has_substring(save1, " -eplies "));
  assert(!has_substring(save1, " -threads "));
  assert(!has_substring(save1, " -gp "));
  assert(!has_substring(save1, " -savesettings "));

  // Game pairs are not saved, so the second run asks for them again.
  run_short_autoplay("set -savesettings true -gp true");

  char *save2 = get_string_from_file_or_die(DEFAULT_TEST_SETTINGS_FILENAME);

  remove_or_die(DEFAULT_TEST_SETTINGS_FILENAME);

  assert_strings_equal(save1, save2);

  free(save1);
  free(save2);
}

// MAGPIE loads and saves the settings file unless the command line sets
// -savesettings false, and loads only the settings the file keeps.
void test_settings_file_on_by_default(void) {
  delete_file(DEFAULT_TEST_SETTINGS_FILENAME);
  run_short_autoplay_with_save_settings(
      "set -mode sync -lex CSW21 -bb 73 -gp true -hr false -eplies 4", true);
  char *saved = get_string_from_file_or_die(DEFAULT_TEST_SETTINGS_FILENAME);
  assert(has_substring(saved, " -bb 73"));
  assert(!has_substring(saved, " -eplies "));
  free(saved);

  // A value that fails to load is left out with a warning, which also shows
  // whether the file was read; the command still runs.
  FILE *settings_file = fopen_or_die(DEFAULT_TEST_SETTINGS_FILENAME, "w");
  fprintf_or_die(settings_file, "set -bb 2h3\n");
  fclose_or_die(settings_file);
  char *bingo_bonus_warning = get_formatted_string(
      "%s: ignored -bb 2h3: (error %d)", DEFAULT_TEST_SETTINGS_FILENAME,
      ERROR_STATUS_CONFIG_LOAD_MALFORMED_INT_ARG);
  run_process_command("infer 1 MUZAKY 58 -numplays 20 -threads 4 -lex CSW21 "
                      "-printonfinish true",
                      "Total target racks", 1, bingo_bonus_warning, true);
  test_process_command("infer 1 MUZAKY 58 -numplays 20 -threads 4 -lex CSW21 "
                       "-printonfinish true -savesettings false",
                       "Total target racks", 0, NULL);
  free(bingo_bonus_warning);

  // A setting this MAGPIE does not know, as from a newer or much older one,
  // is left out with a warning, and the rest of the file still loads.
  settings_file = fopen_or_die(DEFAULT_TEST_SETTINGS_FILENAME, "w");
  fprintf_or_die(settings_file, "setoptions -oldsetting 3 -bb 2h3 -cb 7\n");
  fclose_or_die(settings_file);
  run_process_command("infer 1 MUZAKY 58 -numplays 20 -threads 4 -lex CSW21 "
                      "-printonfinish true",
                      "Total target racks", 2,
                      "ignored unknown setting -oldsetting 3", true);

  // A setting the file does not keep, as an older MAGPIE saved them, is
  // dropped quietly when the file is loaded.
  settings_file = fopen_or_die(DEFAULT_TEST_SETTINGS_FILENAME, "w");
  fprintf_or_die(settings_file, "set -plies 2h3\n");
  fclose_or_die(settings_file);
  run_process_command("infer 1 MUZAKY 58 -numplays 20 -threads 4 -lex CSW21 "
                      "-printonfinish true",
                      "Total target racks", 0, NULL, true);
  remove_or_die(DEFAULT_TEST_SETTINGS_FILENAME);
}

// While a command runs: any prefix of stop, status or shgame, and "s" alone
// for shgame.
void test_parse_async_command(void) {
  StringBuilder *sb = string_builder_create();
  const char *show_game_inputs[] = {"s", "S", "sh", "shg", "shgame"};
  for (size_t input_idx = 0;
       input_idx < sizeof(show_game_inputs) / sizeof(show_game_inputs[0]);
       input_idx++) {
    assert(parse_async_command(show_game_inputs[input_idx], sb) ==
           ASYNC_SHOW_GAME_COMMAND_TOKEN);
    assert(string_builder_length(sb) == 0);
  }
  assert(parse_async_command("sto", sb) == ASYNC_STOP_COMMAND_TOKEN);
  assert(parse_async_command("stop", sb) == ASYNC_STOP_COMMAND_TOKEN);
  assert(parse_async_command("sta", sb) == ASYNC_STATUS_COMMAND_TOKEN);
  assert(parse_async_command("status", sb) == ASYNC_STATUS_COMMAND_TOKEN);
  assert(string_builder_length(sb) == 0);
  assert(parse_async_command("st", sb) == NUMBER_OF_ASYNC_COMMAND_TOKENS);
  assert(strings_equal(string_builder_peek(sb),
                       "ambiguous async command 'st' could be: stop, status"));
  assert(parse_async_command("sim", sb) == NUMBER_OF_ASYNC_COMMAND_TOKENS);
  assert(string_builder_length(sb) == 0);
  string_builder_destroy(sb);

  // shgame while a command runs only reads the game: none until one exists.
  Config *config = config_create_default_test();
  assert(!config_show_game_while_running(config));
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  char *game_string = config_show_game_while_running(config);
  ErrorStack *error_stack = error_stack_create();
  char *shgame_string = NULL;
  assert(run_str_api_command(config, error_stack, "shgame", &shgame_string));
  assert(error_stack_is_empty(error_stack));
  assert(game_string && strings_equal(game_string, shgame_string));
  free(shgame_string);
  free(game_string);
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// The line editor's two lines, edited on a thread while the test types.
typedef struct EditedLines {
  char *early;
  char *with_status;
} EditedLines;

static void *edit_two_lines(void *uncasted_lines) {
  EditedLines *lines = (EditedLines *)uncasted_lines;
  lines->early = linenoise("first> ");
  lines->with_status = linenoise("second> ");
  return NULL;
}

// Points the line editor at `terminal`, or back at the standard streams for
// NULL.
static void command_test_set_line_editor_terminal(FILE *terminal) {
  linenoise_set_stream_in(terminal);
  linenoise_set_stream_out(terminal);
}

// The line editor keeps what is typed ahead of it. A line typed while a
// command runs is the next line it edits, and a line typed with the one it
// edits, as status is right after sim, is the next line read: switching
// between raw and cooked mode used to throw both away.
static void test_line_editor_keeps_typed_ahead_lines(void) {
  FILE *terminal = NULL;
  int keyboard = -1;
  if (!test_platform_open_terminal(80, &terminal, &keyboard)) {
    printf("skipping the line editor's typed-ahead lines: no "
           "pseudo-terminals here\n");
    return;
  }
  command_test_set_line_editor_terminal(terminal);
  // Typed before the editor starts, while the terminal is cooked: it ends
  // the line with a line feed.
  test_platform_type(keyboard, "early\n");
  EditedLines lines = {NULL, NULL};
  cpthread_t editor;
  cpthread_create(&editor, edit_two_lines, &lines);
  // The second prompt shows once the editor is in raw mode, where Enter is a
  // carriage return; the status line comes in the same burst as sim's.
  assert(test_platform_wait_for_terminal_output(keyboard, "second> ",
                                                LINE_EDITOR_TIMEOUT_SECONDS));
  test_platform_type(keyboard, "sim\rsta\r");
  cpthread_join(editor);
  assert(strings_equal(lines.early, "early"));
  assert(strings_equal(lines.with_status, "sim"));
  // Typed now, a line that a lost status line would let the read return.
  test_platform_type(keyboard, "next\n");
  char *status_line = linenoise_read_plain_line(terminal);
  assert(strings_equal(status_line, "sta"));
  char *next_line = linenoise_read_plain_line(terminal);
  assert(strings_equal(next_line, "next"));
  free(next_line);
  free(status_line);
  free(lines.with_status);
  free(lines.early);
  command_test_set_line_editor_terminal(NULL);
  test_platform_close_terminal(terminal, keyboard);
}

// A prompt as wide as the terminal or wider leaves the line no room, which
// the editor's refresh took for a line of almost SIZE_MAX characters.
static void test_line_editor_prompt_wider_than_terminal(void) {
  FILE *terminal = NULL;
  int keyboard = -1;
  if (!test_platform_open_terminal(5, &terminal, &keyboard)) {
    printf("skipping the line editor's narrow terminal: no "
           "pseudo-terminals here\n");
    return;
  }
  command_test_set_line_editor_terminal(terminal);
  test_platform_type(keyboard, "abc\n");
  char *line = linenoise("magpie> ");
  assert(strings_equal(line, "abc"));
  free(line);
  command_test_set_line_editor_terminal(NULL);
  test_platform_close_terminal(terminal, keyboard);
}

void test_command(void) {
  test_parse_async_command();
  test_exec_single_command();
  test_command_execution();
  test_exec_async_command();
  test_exec_async_script();
  test_exec_sync_command();
  test_exec_quit_aliases();
  test_save_settings();
  test_settings_file_on_by_default();
  test_line_editor_keeps_typed_ahead_lines();
  test_line_editor_prompt_wider_than_terminal();
  command_test_reset_stream_out();
  command_test_reset_stream_err();
  command_test_reset_stream_in();
}