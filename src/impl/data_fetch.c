#include "data_fetch.h"

#include "../compat/cdir.h"
#include "../compat/cfile.h"
#include "../compat/chttp.h"
#include "../compat/cpath.h"
#include "../compat/ctime.h"
#include "../compat/sha256/sha256.h"
#include "../ent/board_layout.h"
#include "../ent/data_filepaths.h"
#include "../util/gzip_reader.h"
#include "../util/hash.h"
#include "../util/http_client.h"
#include "../util/io_util.h"
#include "../util/json.h"
#include "../util/string_util.h"
#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  // A download is reported every this many percent of it.
  DATA_FETCH_REPORT_PERCENT = 10,
  // Room to spare beyond a book's download and the book, while both are on
  // disk.
  DATA_FETCH_BOOK_SPARE_BYTES = 64 * 1048576,
  // How long a download may make no progress before it fails.
  DATA_FETCH_STALL_SECONDS = 120,
  // How long the manifest's download may make no progress before it fails.
  DATA_FETCH_MANIFEST_TIMEOUT_SECONDS = 30,
  // How many times a download is tried, and how long after the first time. (A
  // file that goes through HttpClient has that client's retries instead.)
  DATA_FETCH_MAX_ATTEMPTS = 2,
  DATA_FETCH_RETRY_SECONDS = 3,
  // A SHA-256 in hex.
  DATA_FETCH_SHA256_HEX_LENGTH = 64,
  // ustar (POSIX.1-1988) headers and records.
  TAR_BLOCK_BYTES = 512,
  TAR_NAME_OFFSET = 0,
  TAR_NAME_BYTES = 100,
  TAR_SIZE_OFFSET = 124,
  TAR_SIZE_BYTES = 12,
  TAR_CHECKSUM_OFFSET = 148,
  TAR_CHECKSUM_BYTES = 8,
  TAR_TYPE_OFFSET = 156,
  TAR_LINK_OFFSET = 157,
  TAR_LINK_BYTES = 100,
  TAR_PREFIX_OFFSET = 345,
  TAR_PREFIX_BYTES = 155,
  // Two zero blocks in a row end the archive.
  TAR_END_ZERO_BLOCKS = 2,
  // The most a pax header may hold; MAGPIE-DATA's hold a time or a comment.
  TAR_PAX_MAX_BYTES = 65536,
  // Room on disk a fetch asks for, in tenths of the tarball's size: the
  // tarball while it unpacks and its contents, over twice as large with its
  // links written as copies (446 MB and 1011 MB for data-20261226), and some to
  // spare.
  DATA_FETCH_FREE_TENTHS_OF_TARBALL = 35,
  DATA_FETCH_COPY_BUFFER_BYTES = 65536,
  DATA_FETCH_MB = 1024 * 1024,
};

// What DATA_FETCH_VERSION_FILENAME holds while a fetch unpacks, in place of a
// version, so that one that never finished is known for what it is.
#define DATA_FETCH_INCOMPLETE "incomplete"

static void data_fetch_report(data_fetch_report_t report, void *context,
                              char *message) {
  if (report) {
    report(context, message);
  }
  free(message);
}

// Whether the server may answer the same request if it is made again: this
// time the exchange failed, or the server said that it had.
static bool data_fetch_may_answer_later(long status_code,
                                        const ErrorStack *error_stack) {
  return !error_stack_is_empty(error_stack) || status_code >= 500;
}

// Whether to try a download again, after attempt number `attempt_idx` (from 0)
// failed. If so, says so, forgets the failure and waits.
static bool data_fetch_tries_again(int attempt_idx, bool may_answer_later,
                                   data_fetch_report_t report,
                                   void *report_context,
                                   ErrorStack *error_stack) {
  if (!may_answer_later || attempt_idx + 1 >= DATA_FETCH_MAX_ATTEMPTS) {
    return false;
  }
  error_stack_reset(error_stack);
  data_fetch_report(report, report_context,
                    string_duplicate("the download failed; trying once more"));
  ctime_nap(DATA_FETCH_RETRY_SECONDS);
  return true;
}

// Whether `path` is a relative, '/'-separated path that stays where it is put:
// no leading '/', no empty, "." or ".." components, and only the characters
// data file names use.
static bool data_fetch_is_safe_path(const char *path) {
  if (!path || !path[0] || path[0] == '/') {
    return false;
  }
  const char *component = path;
  for (const char *character = path;; character++) {
    if (*character == '/' || *character == '\0') {
      const size_t length = (size_t)(character - component);
      if (length == 0 || (length == 1 && component[0] == '.') ||
          (length == 2 && component[0] == '.' && component[1] == '.')) {
        return false;
      }
      if (*character == '\0') {
        return true;
      }
      component = character + 1;
      continue;
    }
    const char c = *character;
    const bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                         (c >= '0' && c <= '9') || c == '.' || c == '_' ||
                         c == '-';
    if (!allowed) {
      return false;
    }
  }
}

// Works back from the end, so a part that already exists and cannot be made
// (a drive, "\\server\share") is never made.
bool data_fetch_make_directories(const char *directory) {
  if (!directory[0]) {
    errno = ENOENT;
    return false;
  }
  if (cfile_is_directory(directory)) {
    return true;
  }
  size_t parent_length = strlen(directory);
  while (parent_length > 0 &&
         !cpath_is_separator(directory[parent_length - 1])) {
    parent_length--;
  }
  while (parent_length > 0 &&
         cpath_is_separator(directory[parent_length - 1])) {
    parent_length--;
  }
  if (parent_length > 0) {
    char *parent = get_formatted_string("%.*s", (int)parent_length, directory);
    const bool made_parent = data_fetch_make_directories(parent);
    free(parent);
    if (!made_parent) {
      return false;
    }
  }
  return cfile_mkdir(directory) == 0 ||
         (errno == EEXIST && cfile_is_directory(directory));
}

// Writes `destination` as a copy of `source`, in one step, replacing what is
// at `destination` rather than writing through it if it is a link.
static void data_fetch_copy(const char *source, const char *destination,
                            ErrorStack *error_stack) {
  FILE *stream = fopen_safe(source, "rb", error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  CFileAtomicWrite atomic_write;
  FILE *output = cfile_atomic_replace_begin(&atomic_write, destination);
  if (!output) {
    error_stack_push(error_stack, ERROR_STATUS_RW_WRITE_ERROR,
                     get_formatted_string("could not create %s: %s",
                                          destination, strerror(errno)));
    fclose_or_die(stream);
    return;
  }
  char *buffer = malloc_or_die(DATA_FETCH_COPY_BUFFER_BYTES);
  bool copied = true;
  size_t count;
  while (copied &&
         (count = fread(buffer, 1, DATA_FETCH_COPY_BUFFER_BYTES, stream)) > 0) {
    copied = fwrite(buffer, 1, count, output) == count;
  }
  free(buffer);
  copied = copied && !ferror(stream);
  fclose_or_die(stream);
  if (!cfile_atomic_write_end(&atomic_write, copied) || !copied) {
    error_stack_push(
        error_stack, ERROR_STATUS_RW_WRITE_ERROR,
        get_formatted_string("could not copy %s to %s", source, destination));
  }
}

// Unpacks a MAGPIE-DATA tarball into a data directory, a decompressed window
// at a time. It reads what GNU tar writes for that data and nothing more:
// regular files, directories and symlinks under data/, in ustar headers with
// checked checksums, and pax headers that change nothing it reads. Anything
// else -- a hard link, a device, a GNU long name, a base-256 size, a pax path
// or size -- stops it with a message rather than unpacking something other
// than what the archive holds. The download is pinned by SHA-256, so a new
// data version is the only way to meet one, and the check that the version
// unpacks (CI's windows-data job) would fail first.
//
// It unpacks over what is already there as tar does: a link where the archive
// has a file or a directory is replaced, never written through, so the
// directory's earlier contents cannot send a write outside it.
typedef struct TarExtractor {
  const char *data_dir;
  unsigned char header[TAR_BLOCK_BYTES];
  size_t header_used;
  // Bytes of the current entry's contents still to come, and of the padding
  // after them.
  uint64_t remaining;
  uint64_t padding;
  bool writing;
  CFileAtomicWrite file;
  char *file_path;
  // A pax header's records, gathered to be checked once they are all in.
  char *pax;
  size_t pax_used;
  // Zero blocks in a row so far.
  int zero_blocks;
  // The data/-relative paths of the regular files unpacked: what a link may
  // name.
  StringList *files;
  // Symlinks, written as copies of their targets once everything is out.
  StringList *link_paths;
  StringList *link_targets;
  ErrorStack *error_stack;
} TarExtractor;

// The field at `offset`, up to `bytes` long, NUL-terminated or not.
static char *tar_field(const unsigned char *header, size_t offset,
                       size_t bytes) {
  size_t length = 0;
  while (length < bytes && header[offset + length] != '\0') {
    length++;
  }
  char *field = malloc_or_die(length + 1);
  memcpy(field, header + offset, length);
  field[length] = '\0';
  return field;
}

// Reads the octal number in the `bytes` at `field`: spaces, then at least
// one octal digit, then only NULs or spaces. Returns false for anything else,
// a base-256 number included.
static bool tar_octal(const unsigned char *field, size_t bytes,
                      uint64_t *value) {
  size_t index = 0;
  while (index < bytes && field[index] == ' ') {
    index++;
  }
  const size_t first_digit = index;
  *value = 0;
  while (index < bytes && field[index] >= '0' && field[index] <= '7') {
    if (*value > (UINT64_MAX >> 3)) {
      return false;
    }
    *value = (*value << 3) | (uint64_t)(field[index] - '0');
    index++;
  }
  if (index == first_digit) {
    return false;
  }
  for (; index < bytes; index++) {
    if (field[index] != '\0' && field[index] != ' ') {
      return false;
    }
  }
  return true;
}

// Whether the header's checksum field matches its bytes, summed with that
// field as spaces: as unsigned bytes (POSIX) or signed ones (some old tars).
static bool tar_checksum_matches(const unsigned char *header) {
  uint64_t recorded = 0;
  if (!tar_octal(header + TAR_CHECKSUM_OFFSET, TAR_CHECKSUM_BYTES, &recorded)) {
    return false;
  }
  uint64_t unsigned_sum = 0;
  int64_t signed_sum = 0;
  for (size_t index = 0; index < TAR_BLOCK_BYTES; index++) {
    const bool in_checksum = index >= TAR_CHECKSUM_OFFSET &&
                             index < TAR_CHECKSUM_OFFSET + TAR_CHECKSUM_BYTES;
    const unsigned char byte = in_checksum ? ' ' : header[index];
    unsigned_sum += byte;
    signed_sum += byte < 0x80 ? (int64_t)byte : (int64_t)byte - 0x100;
  }
  return recorded == unsigned_sum ||
         (signed_sum >= 0 && recorded == (uint64_t)signed_sum);
}

static bool tar_fail(TarExtractor *tar, char *message) {
  error_stack_push(tar->error_stack, ERROR_STATUS_DATA_FETCH_FILE_MISMATCH,
                   message);
  return false;
}

// Finishes the file being written, committing it if it is complete.
static bool tar_finish_file(TarExtractor *tar, bool commit) {
  if (!tar->writing) {
    return true;
  }
  tar->writing = false;
  const bool written = cfile_atomic_write_end(&tar->file, commit);
  bool finished = true;
  if (!written && commit) {
    finished =
        tar_fail(tar, get_formatted_string("could not write %s: %s",
                                           tar->file_path, strerror(errno)));
  }
  free(tar->file_path);
  tar->file_path = NULL;
  return finished;
}

// Makes the directory `relative` (within data/, "" for data/ itself) and the
// directories on the way to it, replacing a link anywhere on that way with a
// directory, as tar does.
static bool tar_make_directory(TarExtractor *tar, const char *relative) {
  for (size_t end = 1; relative[0] && relative[end - 1]; end++) {
    if (relative[end] != '/' && relative[end] != '\0') {
      continue;
    }
    char *path =
        get_formatted_string("%s/%.*s", tar->data_dir, (int)end, relative);
    const bool made =
        (!cfile_is_symlink(path) || cfile_remove_symlink(path) == 0) &&
        (cfile_is_directory(path) || cfile_mkdir(path) == 0);
    if (!made) {
      (void)tar_fail(tar, get_formatted_string("could not create directory "
                                               "%s: %s",
                                               path, strerror(errno)));
    }
    free(path);
    if (!made) {
      return false;
    }
  }
  return true;
}

// Makes the directory that holds `relative`, within data/.
static bool tar_make_parent_directory(TarExtractor *tar, const char *relative) {
  const char *slash = strrchr(relative, '/');
  if (!slash) {
    return true;
  }
  char *parent =
      get_formatted_string("%.*s", (int)(slash - relative), relative);
  const bool made = tar_make_directory(tar, parent);
  free(parent);
  return made;
}

// Records a symlink at `relative` (within data/) to the target in its header
// (relative to the link's directory), to be written as a copy.
static bool tar_add_link(TarExtractor *tar, const char *relative,
                         const char *destination) {
  char *target = tar_field(tar->header, TAR_LINK_OFFSET, TAR_LINK_BYTES);
  const char *slash = strrchr(relative, '/');
  char *target_relative =
      slash ? get_formatted_string("%.*s/%s", (int)(slash - relative), relative,
                                   target)
            : string_duplicate(target);
  bool added = true;
  if (!data_fetch_is_safe_path(target_relative)) {
    added =
        tar_fail(tar, get_formatted_string("the data tarball links %s outside "
                                           "its data: %s",
                                           relative, target));
  } else if (tar_make_parent_directory(tar, relative)) {
    string_list_add_string(tar->link_paths, destination);
    string_list_add_string(tar->link_targets, target_relative);
  } else {
    added = false;
  }
  free(target_relative);
  free(target);
  return added;
}

static bool tar_start_file(TarExtractor *tar, const char *relative,
                           const char *destination, uint64_t size) {
  if (!tar_make_parent_directory(tar, relative)) {
    return false;
  }
  if (!cfile_atomic_replace_begin(&tar->file, destination)) {
    return tar_fail(tar, get_formatted_string("could not create %s: %s",
                                              destination, strerror(errno)));
  }
  tar->writing = true;
  tar->file_path = string_duplicate(destination);
  string_list_add_string(tar->files, relative);
  return size > 0 || tar_finish_file(tar, true);
}

// The entry's path within data/ ("" for data/ itself), or NULL if it is not
// under data/ or is not a safe path.
static const char *tar_relative_path(const char *path) {
  if (strcmp(path, "data") == 0) {
    return "";
  }
  if (strncmp(path, "data/", 5) == 0 && data_fetch_is_safe_path(path + 5)) {
    return path + 5;
  }
  return NULL;
}

// Checks a pax header's records ("<length> <key>=<value>\n" each) once they
// are all in: one that would change what the next entry is called, links to
// or holds stops the unpacking, since this reader takes those from the ustar
// header; the rest (times, owners, comments) do not matter here.
static bool tar_check_pax(TarExtractor *tar) {
  const char *record = tar->pax;
  const char *end = tar->pax + tar->pax_used;
  bool readable = true;
  while (readable && record < end) {
    char *after_length = NULL;
    const unsigned long length = strtoul(record, &after_length, 10);
    const char *key = after_length + 1;
    readable = after_length > record && *after_length == ' ' && length > 0 &&
               length <= (size_t)(end - record) && record[length - 1] == '\n';
    if (readable) {
      const char *equals = memchr(key, '=', (size_t)(record + length - key));
      readable = equals != NULL;
      const size_t key_length = readable ? (size_t)(equals - key) : 0;
      const bool sets_path = (key_length == 4 && !strncmp(key, "path", 4)) ||
                             (key_length == 8 && !strncmp(key, "linkpath", 8));
      const bool sets_size = key_length == 4 && !strncmp(key, "size", 4);
      const bool sparse = key_length >= 10 && !strncmp(key, "GNU.sparse", 10);
      if (readable && (sets_path || sets_size || sparse)) {
        return tar_fail(
            tar, get_formatted_string("the data tarball has a pax %.*s, which "
                                      "MAGPIE does not unpack",
                                      (int)key_length, key));
      }
      record += length;
    }
  }
  return readable ||
         tar_fail(tar, string_duplicate("the data tarball has a pax header "
                                        "MAGPIE cannot read"));
}

// What an entry of the type `type` is, for a message refusing it.
static const char *tar_type_name(char type) {
  switch (type) {
  case '1':
    return "hard link";
  case '3':
  case '4':
    return "device";
  case '6':
    return "FIFO";
  case 'K':
  case 'L':
    return "GNU long name";
  default:
    return "entry of an unknown type";
  }
}

static bool tar_start_entry(TarExtractor *tar) {
  bool all_zero = true;
  for (size_t index = 0; index < TAR_BLOCK_BYTES && all_zero; index++) {
    all_zero = tar->header[index] == 0;
  }
  if (all_zero) {
    tar->zero_blocks++;
    return true;
  }
  if (tar->zero_blocks > 0) {
    return tar_fail(tar, string_duplicate("the data tarball is corrupt: a "
                                          "zero block inside it"));
  }
  if (!tar_checksum_matches(tar->header)) {
    return tar_fail(tar, string_duplicate("the data tarball is corrupt: a "
                                          "header's checksum is wrong"));
  }
  uint64_t size = 0;
  if (!tar_octal(tar->header + TAR_SIZE_OFFSET, TAR_SIZE_BYTES, &size)) {
    return tar_fail(tar, string_duplicate("the data tarball has a size "
                                          "MAGPIE cannot read"));
  }
  tar->remaining = size;
  tar->padding = (TAR_BLOCK_BYTES - size % TAR_BLOCK_BYTES) % TAR_BLOCK_BYTES;
  const char type = (char)tar->header[TAR_TYPE_OFFSET];
  // A pax header, for the next entry ('x') or the whole archive ('g', which
  // git archive writes as pax_global_header), is checked whatever it is
  // called, and its contents are not unpacked.
  if (type == 'x' || type == 'g') {
    if (size > TAR_PAX_MAX_BYTES) {
      return tar_fail(tar, string_duplicate("the data tarball has a pax "
                                            "header too large to read"));
    }
    tar->pax = malloc_or_die((size_t)size + 1);
    tar->pax_used = 0;
    return size > 0 || tar_check_pax(tar);
  }
  char *name = tar_field(tar->header, TAR_NAME_OFFSET, TAR_NAME_BYTES);
  char *prefix = tar_field(tar->header, TAR_PREFIX_OFFSET, TAR_PREFIX_BYTES);
  char *path = prefix[0] ? get_formatted_string("%s/%s", prefix, name)
                         : string_duplicate(name);
  free(prefix);
  free(name);
  size_t length = strlen(path);
  while (length > 0 && path[length - 1] == '/') {
    path[--length] = '\0';
  }
  if (type != '0' && type != '\0' && type != '5' && type != '2') {
    const bool started = tar_fail(
        tar, get_formatted_string("the data tarball has a %s (%s), which "
                                  "MAGPIE does not unpack",
                                  tar_type_name(type), path));
    free(path);
    return started;
  }
  // Every other entry is data/ or under it; anything else is not a MAGPIE
  // data tarball.
  const char *relative = tar_relative_path(path);
  if (!relative) {
    const bool started = tar_fail(
        tar, get_formatted_string("the data tarball has an unexpected entry: "
                                  "%s",
                                  path));
    free(path);
    return started;
  }
  char *destination =
      relative[0] ? get_formatted_string("%s/%s", tar->data_dir, relative)
                  : string_duplicate(tar->data_dir);
  bool started = true;
  if (type == '5') {
    started = tar_make_directory(tar, relative);
  } else if (type == '2') {
    started = tar_add_link(tar, relative, destination);
  } else {
    started = tar_start_file(tar, relative, destination, size);
  }
  free(destination);
  free(path);
  return started;
}

// Takes `count` bytes of the current entry's contents.
static bool tar_take_contents(TarExtractor *tar, const unsigned char *bytes,
                              size_t count) {
  if (tar->writing && fwrite(bytes, 1, count, tar->file.stream) != count) {
    return tar_fail(tar, get_formatted_string("could not write %s: %s",
                                              tar->file_path, strerror(errno)));
  }
  if (tar->pax) {
    memcpy(tar->pax + tar->pax_used, bytes, count);
    tar->pax_used += count;
  }
  tar->remaining -= count;
  if (tar->remaining > 0) {
    return true;
  }
  if (tar->pax) {
    const bool readable = tar_check_pax(tar);
    free(tar->pax);
    tar->pax = NULL;
    return readable;
  }
  return tar_finish_file(tar, true);
}

static bool tar_sink(void *context, const unsigned char *bytes, size_t length) {
  TarExtractor *tar = (TarExtractor *)context;
  size_t used = 0;
  while (used < length) {
    if (tar->zero_blocks >= TAR_END_ZERO_BLOCKS) {
      // Past the end of the archive: what follows is tar's padding.
      return true;
    }
    const size_t available = length - used;
    if (tar->remaining > 0) {
      const size_t count =
          tar->remaining < available ? (size_t)tar->remaining : available;
      if (!tar_take_contents(tar, bytes + used, count)) {
        return false;
      }
      used += count;
    } else if (tar->padding > 0) {
      const size_t count =
          tar->padding < available ? (size_t)tar->padding : available;
      tar->padding -= count;
      used += count;
    } else {
      size_t count = TAR_BLOCK_BYTES - tar->header_used;
      if (count > available) {
        count = available;
      }
      memcpy(tar->header + tar->header_used, bytes + used, count);
      tar->header_used += count;
      used += count;
      if (tar->header_used == TAR_BLOCK_BYTES) {
        tar->header_used = 0;
        if (!tar_start_entry(tar)) {
          return false;
        }
      }
    }
  }
  return true;
}

// Whether `files` holds `path`.
static bool string_list_holds(const StringList *files, const char *path) {
  const int count = string_list_get_count(files);
  for (int file_idx = 0; file_idx < count; file_idx++) {
    if (strings_equal(string_list_get_string(files, file_idx), path)) {
      return true;
    }
  }
  return false;
}

// Unpacks `archive_path` into `data_dir`, then writes its links as copies.
static void data_fetch_unpack(const char *archive_path, const char *data_dir,
                              data_fetch_report_t report, void *report_context,
                              ErrorStack *error_stack) {
  data_fetch_report(
      report, report_context,
      get_formatted_string("unpacking the data into %s", data_dir));
  if (!data_fetch_make_directories(data_dir)) {
    error_stack_push(error_stack, ERROR_STATUS_RW_WRITE_ERROR,
                     get_formatted_string("could not create %s: %s", data_dir,
                                          strerror(errno)));
    return;
  }
  FILE *archive = fopen_safe(archive_path, "rb", error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  TarExtractor tar = {.data_dir = data_dir,
                      .files = string_list_create(),
                      .link_paths = string_list_create(),
                      .link_targets = string_list_create(),
                      .error_stack = error_stack};
  const bool decompressed = gzip_reader_decompress(archive, tar_sink, &tar);
  fclose_or_die(archive);
  (void)tar_finish_file(&tar, false);
  free(tar.pax);
  if (error_stack_is_empty(error_stack) &&
      (!decompressed || tar.zero_blocks < TAR_END_ZERO_BLOCKS)) {
    error_stack_push(error_stack, ERROR_STATUS_DATA_FETCH_FILE_MISMATCH,
                     string_duplicate("the data tarball is corrupt"));
  }
  const int link_count = string_list_get_count(tar.link_paths);
  for (int link_idx = 0;
       link_idx < link_count && error_stack_is_empty(error_stack); link_idx++) {
    const char *target = string_list_get_string(tar.link_targets, link_idx);
    const char *link = string_list_get_string(tar.link_paths, link_idx);
    // Only a file the tarball held: never whatever happens to be on disk
    // there, which may be a link of its own to somewhere else.
    if (!string_list_holds(tar.files, target)) {
      error_stack_push(error_stack, ERROR_STATUS_DATA_FETCH_FILE_MISMATCH,
                       get_formatted_string("the data tarball links %s to %s, "
                                            "which is not a file in it",
                                            link, target));
      break;
    }
    char *target_path = get_formatted_string("%s/%s", data_dir, target);
    data_fetch_copy(target_path, link, error_stack);
    free(target_path);
  }
  if (error_stack_is_empty(error_stack)) {
    data_fetch_report(
        report, report_context,
        get_formatted_string("unpacked %d files",
                             string_list_get_count(tar.files) + link_count));
  }
  string_list_destroy(tar.files);
  string_list_destroy(tar.link_paths);
  string_list_destroy(tar.link_targets);
}

void data_fetch_unpack_archive(const char *archive_path, const char *data_dir,
                               ErrorStack *error_stack) {
  data_fetch_unpack(archive_path, data_dir, NULL, NULL, error_stack);
}

// The release `data_dir` records (DATA_FETCH_INCOMPLETE while a fetch
// unpacks), or NULL if it records none. The caller frees.
static char *data_fetch_recorded_version(const char *data_dir) {
  char *path =
      get_formatted_string("%s/%s", data_dir, DATA_FETCH_VERSION_FILENAME);
  char *version = NULL;
  if (cfile_access(path, CFILE_ACCESS_READ)) {
    ErrorStack *errors = error_stack_create();
    version = get_string_from_file(path, errors);
    if (version) {
      trim_whitespace(version);
    }
    error_stack_destroy(errors);
  }
  free(path);
  return version;
}

static void data_fetch_record_version(const char *data_dir, const char *version,
                                      ErrorStack *error_stack) {
  char *path =
      get_formatted_string("%s/%s", data_dir, DATA_FETCH_VERSION_FILENAME);
  char *contents = get_formatted_string("%s\n", version);
  write_string_to_file(path, "wb", contents, error_stack);
  free(contents);
  free(path);
}

// Whether `data_dir` holds MAGPIE's data, judged by the board layout every
// game needs.
static bool data_fetch_has_layout(const char *data_dir) {
  char *layout_name = board_layout_get_default_name();
  char *layout_path =
      get_filepath(data_dir, layout_name, DATA_FILEPATH_TYPE_LAYOUT);
  const bool present = cfile_access(layout_path, CFILE_ACCESS_READ);
  free(layout_path);
  free(layout_name);
  return present;
}

data_fetch_state_t data_fetch_get_state(const char *data_dir) {
  char *version = data_fetch_recorded_version(data_dir);
  data_fetch_state_t state = DATA_FETCH_STATE_FETCHED;
  if (version && strings_equal(version, DATA_FETCH_INCOMPLETE)) {
    state = DATA_FETCH_STATE_INCOMPLETE;
  } else if (!data_fetch_has_layout(data_dir)) {
    state = DATA_FETCH_STATE_MISSING;
  } else if (!version) {
    state = DATA_FETCH_STATE_UNVERSIONED;
  }
  free(version);
  return state;
}

// Whether `path` holds `file`'s contents already.
static bool data_fetch_file_is_current(const char *path,
                                       const DataFetchFile *file) {
  ErrorStack *errors = error_stack_create();
  char *hash = sha256_hash_file(path, errors);
  const bool current = error_stack_is_empty(errors) && hash &&
                       strings_iequal(hash, file->sha256);
  free(hash);
  error_stack_destroy(errors);
  return current;
}

// A file of the data with `files[file_idx]`'s contents, to put in its place
// rather than download it: a file this download has already put in place
// with the same SHA-256, or a file (not a link) in the folder it goes in with
// its size and SHA-256. The caller frees the path; NULL when there is none.
static char *data_fetch_same_contents(const char *data_dir,
                                      const DataFetchFile *files, int file_idx,
                                      const char *destination) {
  const DataFetchFile *file = &files[file_idx];
  for (int earlier_idx = 0; earlier_idx < file_idx; earlier_idx++) {
    if (!strings_iequal(files[earlier_idx].sha256, file->sha256)) {
      continue;
    }
    char *path =
        get_formatted_string("%s/%s", data_dir, files[earlier_idx].path);
    if (!strings_equal(path, destination) &&
        data_fetch_file_is_current(path, file)) {
      return path;
    }
    free(path);
  }
  char *folder = string_duplicate(destination);
  folder[strlen(folder) - strlen(strrchr(folder, '/'))] = '\0';
  char *found = NULL;
  CDir *dir = cdir_open(folder);
  if (dir) {
    const char *name;
    while (!found && (name = cdir_next(dir)) != NULL) {
      char *path = get_formatted_string("%s/%s", folder, name);
      CFileIdentity identity;
      if (!strings_equal(path, destination) && !cfile_is_symlink(path) &&
          !cfile_is_directory(path) && cfile_identity(path, &identity) &&
          identity.size == file->bytes &&
          data_fetch_file_is_current(path, file)) {
        found = path;
      } else {
        free(path);
      }
    }
    cdir_close(dir);
  }
  free(folder);
  return found;
}

// Puts the contents of `existing` at `destination` in one step, replacing
// what is there: as a hard link where the filesystem has them, so that the
// contents are stored once, and otherwise as a copy. A later update of either
// path replaces that path alone (every write here is a rename into place), and
// removing one leaves the other.
static void data_fetch_place_same_contents(const char *existing,
                                           const char *destination,
                                           ErrorStack *error_stack) {
  char *temporary =
      get_formatted_string("%s.link-%ld", destination, cfile_process_id());
  (void)remove(temporary);
  bool placed = false;
  if (cfile_hard_link(existing, temporary) == 0) {
    placed = cfile_rename(temporary, destination) == 0;
    if (!placed) {
      (void)remove(temporary);
    }
  }
  free(temporary);
  if (!placed) {
    data_fetch_copy(existing, destination, error_stack);
  }
}

// Downloads one file, checks it, and writes it in one step.
static void data_fetch_one_file(HttpClient *client, const char *url,
                                const char *destination,
                                const DataFetchFile *file,
                                ErrorStack *error_stack) {
  ChttpResponse response = {0};
  http_client_get(client, url, &response, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  char *received = sha256_hash_bytes(response.body, response.body_length);
  if (response.status_code != 200) {
    error_stack_push(error_stack, ERROR_STATUS_HTTP_REQUEST_FAILED,
                     get_formatted_string("downloading %s returned HTTP %ld",
                                          url, response.status_code));
  } else if ((int64_t)response.body_length != file->bytes ||
             !strings_iequal(received, file->sha256)) {
    error_stack_push(
        error_stack, ERROR_STATUS_DATA_FETCH_FILE_MISMATCH,
        get_formatted_string("%s is not the file expected (%zu bytes, SHA-256 "
                             "%s; expected %" PRId64 " bytes, %s)",
                             url, response.body_length, received, file->bytes,
                             file->sha256));
  } else {
    CFileAtomicWrite atomic_write;
    FILE *output = cfile_atomic_replace_begin(&atomic_write, destination);
    bool written = output != NULL;
    if (output) {
      written = fwrite(response.body, 1, response.body_length, output) ==
                response.body_length;
      written = cfile_atomic_write_end(&atomic_write, written) && written;
    }
    if (!written) {
      error_stack_push(error_stack, ERROR_STATUS_RW_WRITE_ERROR,
                       get_formatted_string("could not write %s: %s",
                                            destination, strerror(errno)));
    }
  }
  free(received);
  chttp_response_destroy(&response);
}

typedef struct DataFetchAbort {
  data_fetch_files_progress_t progress;
  void *context;
  int files_done;
  int64_t bytes_done;
} DataFetchAbort;

static bool data_fetch_files_aborted(void *context) {
  const DataFetchAbort *abort_state = context;
  return abort_state->progress &&
         !abort_state->progress(abort_state->context, abort_state->files_done,
                                abort_state->bytes_done);
}

void data_fetch_files(const char *base_url, const char *data_dir,
                      const DataFetchFile *files, int count,
                      data_fetch_files_progress_t progress, void *context,
                      ErrorStack *error_stack) {
  for (int file_idx = 0; file_idx < count; file_idx++) {
    if (!data_fetch_is_safe_path(files[file_idx].path) ||
        !data_fetch_is_safe_path(files[file_idx].source)) {
      error_stack_push(error_stack, ERROR_STATUS_DATA_FETCH_FILE_MISMATCH,
                       get_formatted_string("%s is not a data file path",
                                            files[file_idx].path
                                                ? files[file_idx].path
                                                : "(none)"));
      return;
    }
  }
  if (!data_fetch_make_directories(data_dir)) {
    error_stack_push(error_stack, ERROR_STATUS_RW_WRITE_ERROR,
                     get_formatted_string("could not create %s: %s", data_dir,
                                          strerror(errno)));
    return;
  }
  int64_t total_bytes = 0;
  for (int file_idx = 0; file_idx < count; file_idx++) {
    total_bytes += files[file_idx].bytes;
  }
  int64_t free_bytes = 0;
  if (cfile_free_bytes(data_dir, &free_bytes) &&
      free_bytes < total_bytes + DATA_FETCH_MB) {
    error_stack_push(
        error_stack, ERROR_STATUS_RW_WRITE_ERROR,
        get_formatted_string("the files need %" PRId64
                             " MB free in %s, and there are %" PRId64 " MB",
                             total_bytes / DATA_FETCH_MB + 1, data_dir,
                             free_bytes / DATA_FETCH_MB));
    return;
  }
  DataFetchAbort abort_state = {.progress = progress,
                                .context = context,
                                .files_done = 0,
                                .bytes_done = 0};
  // Made for the first file to download: files the data already holds need
  // no way to download.
  HttpClient *client = NULL;
  for (int file_idx = 0; file_idx < count && error_stack_is_empty(error_stack);
       file_idx++) {
    if (data_fetch_files_aborted(&abort_state)) {
      error_stack_push(error_stack, ERROR_STATUS_HTTP_REQUEST_FAILED,
                       string_duplicate("the download was cancelled"));
      break;
    }
    const DataFetchFile *file = &files[file_idx];
    char *destination = get_formatted_string("%s/%s", data_dir, file->path);
    if (!data_fetch_file_is_current(destination, file)) {
      char *directory = string_duplicate(destination);
      directory[strlen(directory) - strlen(strrchr(destination, '/'))] = '\0';
      if (!data_fetch_make_directories(directory)) {
        error_stack_push(error_stack, ERROR_STATUS_RW_WRITE_ERROR,
                         get_formatted_string("could not create %s: %s",
                                              directory, strerror(errno)));
      }
      free(directory);
      char *same =
          error_stack_is_empty(error_stack)
              ? data_fetch_same_contents(data_dir, files, file_idx, destination)
              : NULL;
      if (same) {
        data_fetch_place_same_contents(same, destination, error_stack);
        free(same);
      } else if (error_stack_is_empty(error_stack) && !chttp_is_available()) {
        error_stack_push(
            error_stack, ERROR_STATUS_HTTP_UNAVAILABLE,
            string_duplicate("this build of MAGPIE cannot download files"));
      } else if (error_stack_is_empty(error_stack)) {
        if (!client) {
          client = http_client_create("", NULL, NULL);
          http_client_set_abort_check(client, data_fetch_files_aborted,
                                      &abort_state);
        }
        char *url = get_formatted_string("%s/%s", base_url, file->source);
        data_fetch_one_file(client, url, destination, file, error_stack);
        free(url);
      }
    }
    free(destination);
    abort_state.files_done++;
    abort_state.bytes_done += file->bytes;
  }
  if (client) {
    http_client_destroy(client);
  }
  if (error_stack_is_empty(error_stack) && progress) {
    (void)progress(context, abort_state.files_done, abort_state.bytes_done);
  }
}

// The state of a streamed download or its decompression: where the bytes
// go, their running hash and count, and the progress to report.
typedef struct DataFetchStream {
  FILE *output;
  SHA256_CTX hash;
  int64_t bytes;
  bool written;
  bool cancelled;
  data_fetch_files_progress_t progress;
  void *context;
} DataFetchStream;

static bool data_fetch_stream_take(DataFetchStream *stream, const void *bytes,
                                   size_t length) {
  sha256_update(&stream->hash, bytes, length);
  stream->bytes += (int64_t)length;
  if (fwrite(bytes, 1, length, stream->output) != length) {
    stream->written = false;
    return false;
  }
  return true;
}

// Whether the caller has cancelled the download. Asked as bytes arrive and, as
// none may, when a try has failed and when the wait for the next is over.
static bool data_fetch_is_cancelled(data_fetch_files_progress_t progress,
                                    void *context, int64_t bytes) {
  return progress && !progress(context, 0, bytes);
}

static bool data_fetch_download_sink(void *context, const unsigned char *bytes,
                                     size_t length) {
  DataFetchStream *stream = context;
  if (!data_fetch_stream_take(stream, bytes, length)) {
    return false;
  }
  stream->cancelled =
      data_fetch_is_cancelled(stream->progress, stream->context, stream->bytes);
  return !stream->cancelled;
}

static bool data_fetch_gunzip_sink(void *context, const unsigned char *bytes,
                                   size_t length) {
  return data_fetch_stream_take(context, bytes, length);
}

// The hex digest of a stream's bytes so far. The caller frees.
static char *data_fetch_stream_digest(DataFetchStream *stream) {
  uint8_t digest[SHA256_BLOCK_SIZE];
  sha256_final(&stream->hash, digest);
  return sha256_hex_digest(digest);
}

// Tries once to download `url` to `gz_path`, checking its SHA-256. Returns
// whether, if it failed, another try might not.
static bool data_fetch_try_gzip_download(const char *url, const char *gz_path,
                                         const char *gz_sha256,
                                         data_fetch_files_progress_t progress,
                                         void *context,
                                         ErrorStack *error_stack) {
  DataFetchStream stream = {.output = fopen_safe(gz_path, "wb", error_stack),
                            .bytes = 0,
                            .written = true,
                            .cancelled = false,
                            .progress = progress,
                            .context = context};
  if (!error_stack_is_empty(error_stack)) {
    return false;
  }
  sha256_init(&stream.hash);
  const ChttpRequest request = {.method = CHTTP_GET,
                                .url = url,
                                .headers = NULL,
                                .num_headers = 0,
                                .body = NULL,
                                .body_length = 0,
                                .timeout_seconds = 60,
                                .sink = data_fetch_download_sink,
                                .sink_context = &stream};
  ChttpResponse response = {0};
  chttp_request(&request, &response, error_stack);
  const long status = response.status_code;
  chttp_response_destroy(&response);
  const bool closed = fclose(stream.output) == 0;
  const bool may_answer_later =
      stream.written && closed && !stream.cancelled &&
      data_fetch_may_answer_later(status, error_stack) &&
      !data_fetch_is_cancelled(progress, context, stream.bytes);
  char *received = data_fetch_stream_digest(&stream);
  if (error_stack_is_empty(error_stack)) {
    if (!stream.written || !closed) {
      error_stack_push(error_stack, ERROR_STATUS_RW_WRITE_ERROR,
                       get_formatted_string("could not write %s: %s", gz_path,
                                            strerror(errno)));
    } else if (status != 200) {
      error_stack_push(error_stack, ERROR_STATUS_HTTP_REQUEST_FAILED,
                       get_formatted_string("downloading %s returned HTTP %ld",
                                            url, status));
    } else if (!strings_iequal(received, gz_sha256)) {
      error_stack_push(error_stack, ERROR_STATUS_DATA_FETCH_FILE_MISMATCH,
                       get_formatted_string("%s is not the file expected "
                                            "(SHA-256 %s; expected %s)",
                                            url, received, gz_sha256));
    }
  }
  free(received);
  return may_answer_later;
}

// Downloads `url` to `gz_path`, checking its SHA-256.
static void data_fetch_gzip_download(const char *url, const char *gz_path,
                                     const char *gz_sha256,
                                     data_fetch_files_progress_t progress,
                                     void *context, ErrorStack *error_stack) {
  for (int attempt_idx = 0; attempt_idx < DATA_FETCH_MAX_ATTEMPTS;
       attempt_idx++) {
    const bool may_answer_later = data_fetch_try_gzip_download(
        url, gz_path, gz_sha256, progress, context, error_stack);
    if (!data_fetch_tries_again(attempt_idx, may_answer_later, NULL, NULL,
                                error_stack)) {
      return;
    }
    if (data_fetch_is_cancelled(progress, context, 0)) {
      error_stack_push(error_stack, ERROR_STATUS_HTTP_REQUEST_FAILED,
                       string_duplicate("the download was cancelled"));
      return;
    }
  }
}

void data_fetch_gzipped_file(const char *url, const char *gz_sha256,
                             const char *destination, const char *sha256,
                             data_fetch_files_progress_t progress,
                             void *context, ErrorStack *error_stack) {
  if (!chttp_is_available()) {
    error_stack_push(
        error_stack, ERROR_STATUS_HTTP_UNAVAILABLE,
        string_duplicate("this build of MAGPIE cannot download files"));
    return;
  }
  char *directory = string_duplicate(destination);
  char *last_separator = directory;
  for (char *cursor = directory; *cursor; cursor++) {
    if (cpath_is_separator(*cursor)) {
      last_separator = cursor;
    }
  }
  *last_separator = '\0';
  if (directory[0] && !data_fetch_make_directories(directory)) {
    error_stack_push(error_stack, ERROR_STATUS_RW_WRITE_ERROR,
                     get_formatted_string("could not create %s: %s", directory,
                                          strerror(errno)));
  }
  free(directory);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  char *gz_path = get_formatted_string("%s.gz.download", destination);
  data_fetch_gzip_download(url, gz_path, gz_sha256, progress, context,
                           error_stack);
  if (error_stack_is_empty(error_stack)) {
    FILE *input = fopen_safe(gz_path, "rb", error_stack);
    CFileAtomicWrite atomic_write;
    DataFetchStream stream = {.output = NULL, .bytes = 0, .written = true};
    sha256_init(&stream.hash);
    if (input) {
      stream.output = cfile_atomic_replace_begin(&atomic_write, destination);
    }
    if (input && !stream.output) {
      error_stack_push(error_stack, ERROR_STATUS_RW_WRITE_ERROR,
                       get_formatted_string("could not create %s: %s",
                                            destination, strerror(errno)));
    }
    if (input && stream.output) {
      const bool unpacked =
          gzip_reader_decompress(input, data_fetch_gunzip_sink, &stream);
      char *received = data_fetch_stream_digest(&stream);
      const bool matches = strings_iequal(received, sha256);
      if (!unpacked || !stream.written) {
        error_stack_push(error_stack, ERROR_STATUS_RW_WRITE_ERROR,
                         get_formatted_string("could not unpack %s", url));
      } else if (!matches) {
        error_stack_push(error_stack, ERROR_STATUS_DATA_FETCH_FILE_MISMATCH,
                         get_formatted_string("%s unpacks to other contents "
                                              "(SHA-256 %s; expected %s)",
                                              url, received, sha256));
      }
      free(received);
      if (!cfile_atomic_write_end(&atomic_write,
                                  unpacked && stream.written && matches) &&
          error_stack_is_empty(error_stack)) {
        error_stack_push(
            error_stack, ERROR_STATUS_RW_WRITE_ERROR,
            get_formatted_string("could not write %s", destination));
      }
    }
    if (input) {
      fclose_or_die(input);
    }
  }
  (void)remove(gz_path);
  free(gz_path);
}

// The release manifest

// A name a manifest gives that becomes part of a path or a URL: a release's
// tag, a file of it, a lexicon.
static bool data_fetch_is_safe_name(const char *name) {
  return data_fetch_is_safe_path(name) && !strchr(name, '/');
}

static bool data_fetch_is_sha256(const char *text) {
  if (strlen(text) != DATA_FETCH_SHA256_HEX_LENGTH) {
    return false;
  }
  for (const char *character = text; *character; character++) {
    const char c = *character;
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
          (c >= 'A' && c <= 'F'))) {
      return false;
    }
  }
  return true;
}

void data_fetch_manifest_destroy(DataFetchManifest *manifest) {
  if (!manifest) {
    return;
  }
  for (int book_idx = 0; book_idx < manifest->book_count; book_idx++) {
    DataFetchBook *book = &manifest->books[book_idx];
    free(book->lexicon);
    free(book->tag);
    free(book->source);
    free(book->gz_sha256);
    free(book->sha256);
  }
  free(manifest->books);
  free(manifest->tag);
  free(manifest->base_url);
  free(manifest->tarball_source);
  free(manifest->tarball_sha256);
  free(manifest);
}

// The string `key` of `object`, copied, or "" with an error on `fields`.
static char *data_fetch_manifest_string(const JsonValue *object,
                                        const char *key, ErrorStack *fields) {
  return string_duplicate(json_get_string(object, key, fields));
}

// Checks a field the manifest gave, pushing onto `fields` if it isn't right.
static void data_fetch_check_field(bool valid, const char *what,
                                   const char *value, ErrorStack *fields) {
  if (!valid && error_stack_is_empty(fields)) {
    error_stack_push(fields, ERROR_STATUS_DATA_FETCH_MANIFEST_INVALID,
                     get_formatted_string("its %s is '%s'", what, value));
  }
}

static void data_fetch_parse_book(const JsonValue *lexicon,
                                  const JsonValue *object, DataFetchBook *book,
                                  ErrorStack *fields) {
  book->lexicon = data_fetch_manifest_string(lexicon, "name", fields);
  book->tag = data_fetch_manifest_string(object, "tag", fields);
  book->source = data_fetch_manifest_string(object, "source", fields);
  book->gz_sha256 = data_fetch_manifest_string(object, "gzSha256", fields);
  book->gz_bytes = json_get_int(object, "gzBytes", fields);
  book->sha256 = data_fetch_manifest_string(object, "sha256", fields);
  book->bytes = json_get_int(object, "bytes", fields);
  data_fetch_check_field(data_fetch_is_safe_name(book->lexicon), "lexicon",
                         book->lexicon, fields);
  data_fetch_check_field(data_fetch_is_safe_name(book->tag), "book's tag",
                         book->tag, fields);
  data_fetch_check_field(data_fetch_is_safe_name(book->source), "book's file",
                         book->source, fields);
  data_fetch_check_field(data_fetch_is_sha256(book->gz_sha256) &&
                             data_fetch_is_sha256(book->sha256),
                         "book's SHA-256", book->gz_sha256, fields);
  data_fetch_check_field(book->gz_bytes > 0 && book->bytes > 0, "book's size",
                         book->tag, fields);
}

// The format a manifest declares, or pushes why it can't be read.
static bool data_fetch_manifest_format_is_read(const JsonValue *root,
                                               ErrorStack *error_stack) {
  const JsonValue *field =
      json_is_object(root) ? json_object_get(root, "format") : NULL;
  double format = 0;
  if (!field || !json_number(field, &format)) {
    error_stack_push(error_stack, ERROR_STATUS_DATA_FETCH_MANIFEST_INVALID,
                     string_duplicate("the data manifest has no format: it "
                                      "is not a MAGPIE data manifest"));
    return false;
  }
  if (format > DATA_FETCH_FORMAT) {
    error_stack_push(
        error_stack, ERROR_STATUS_DATA_FETCH_MANIFEST_INVALID,
        get_formatted_string("this data needs a newer MAGPIE: its manifest is "
                             "format %.0f, and this MAGPIE reads format %d",
                             format, DATA_FETCH_FORMAT));
    return false;
  }
  if (format != DATA_FETCH_FORMAT) {
    error_stack_push(
        error_stack, ERROR_STATUS_DATA_FETCH_MANIFEST_INVALID,
        get_formatted_string("the data manifest is format %g, which this "
                             "MAGPIE does not read (it reads format %d)",
                             format, DATA_FETCH_FORMAT));
    return false;
  }
  return true;
}

DataFetchManifest *data_fetch_manifest_parse(const char *text,
                                             ErrorStack *error_stack) {
  const JsonValue *root = json_parse(text, error_stack);
  if (!root) {
    error_stack_push(error_stack, ERROR_STATUS_DATA_FETCH_MANIFEST_INVALID,
                     string_duplicate("the data manifest is not JSON"));
    return NULL;
  }
  if (!data_fetch_manifest_format_is_read(root, error_stack)) {
    json_destroy(root);
    return NULL;
  }
  DataFetchManifest *manifest = calloc_or_die(1, sizeof(DataFetchManifest));
  ErrorStack *fields = error_stack_create();
  manifest->tag = data_fetch_manifest_string(root, "tag", fields);
  manifest->base_url = data_fetch_manifest_string(root, "baseUrl", fields);
  const JsonValue *tarball = json_object_get(root, "tarball");
  if (!tarball || !json_is_object(tarball)) {
    error_stack_push(fields, ERROR_STATUS_DATA_FETCH_MANIFEST_INVALID,
                     string_duplicate("it names no tarball"));
    manifest->tarball_source = string_duplicate("");
    manifest->tarball_sha256 = string_duplicate("");
  } else {
    manifest->tarball_source =
        data_fetch_manifest_string(tarball, "source", fields);
    manifest->tarball_sha256 =
        data_fetch_manifest_string(tarball, "sha256", fields);
    manifest->tarball_bytes = json_get_int(tarball, "bytes", fields);
  }
  data_fetch_check_field(data_fetch_is_safe_name(manifest->tag), "tag",
                         manifest->tag, fields);
  data_fetch_check_field(has_prefix("https://", manifest->base_url) ||
                             has_prefix("http://", manifest->base_url),
                         "base URL", manifest->base_url, fields);
  data_fetch_check_field(data_fetch_is_safe_name(manifest->tarball_source),
                         "tarball", manifest->tarball_source, fields);
  data_fetch_check_field(data_fetch_is_sha256(manifest->tarball_sha256),
                         "tarball's SHA-256", manifest->tarball_sha256, fields);
  data_fetch_check_field(manifest->tarball_bytes > 0, "tarball",
                         manifest->tarball_source, fields);
  const JsonValue *lexica = json_object_get(root, "lexica");
  const int lexicon_count =
      lexica && json_is_array(lexica) ? json_array_length(lexica) : 0;
  manifest->books = calloc_or_die(
      (size_t)(lexicon_count > 0 ? lexicon_count : 1), sizeof(DataFetchBook));
  for (int lexicon_idx = 0; lexicon_idx < lexicon_count; lexicon_idx++) {
    const JsonValue *lexicon = json_array_get(lexica, lexicon_idx);
    const JsonValue *book =
        json_is_object(lexicon) ? json_object_get(lexicon, "book") : NULL;
    if (book && !json_is_null(book)) {
      data_fetch_parse_book(lexicon, book,
                            &manifest->books[manifest->book_count++], fields);
    }
  }
  json_destroy(root);
  if (!error_stack_is_empty(fields)) {
    char *why = error_stack_get_string_and_reset(fields);
    error_stack_push(error_stack, ERROR_STATUS_DATA_FETCH_MANIFEST_INVALID,
                     get_formatted_string("the data manifest is not one this "
                                          "MAGPIE can read: %s",
                                          trim(why)));
    free(why);
    data_fetch_manifest_destroy(manifest);
    manifest = NULL;
  }
  error_stack_destroy(fields);
  return manifest;
}

// Where the manifest is: see data_fetch_get_manifest. The caller frees.
static char *data_fetch_manifest_url(const char *base_url,
                                     const char *release) {
  if (base_url) {
    return get_formatted_string("%s/manifest.json", base_url);
  }
  if (release) {
    return get_formatted_string("%s/download/%s/manifest.json",
                                DATA_FETCH_RELEASES_URL, release);
  }
  return string_duplicate(DATA_FETCH_RELEASES_URL
                          "/latest/download/manifest.json");
}

DataFetchManifest *data_fetch_get_manifest(const char *base_url,
                                           const char *release,
                                           ErrorStack *error_stack) {
  if (release && !data_fetch_is_safe_name(release)) {
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG,
                     get_formatted_string("'%s' is not a data release's tag "
                                          "(data-YYYYMMDD)",
                                          release));
    return NULL;
  }
  if (!chttp_is_available()) {
    error_stack_push(
        error_stack, ERROR_STATUS_HTTP_UNAVAILABLE,
        string_duplicate("this build of MAGPIE cannot download files"));
    return NULL;
  }
  char *url = data_fetch_manifest_url(base_url, release);
  const char *const headers[] = {"User-Agent: MAGPIE"};
  const ChttpRequest request = {
      .method = CHTTP_GET,
      .url = url,
      .headers = headers,
      .num_headers = 1,
      .timeout_seconds = DATA_FETCH_MANIFEST_TIMEOUT_SECONDS,
  };
  ChttpResponse response = {0};
  chttp_request(&request, &response, error_stack);
  for (int attempt_idx = 0; data_fetch_tries_again(
           attempt_idx,
           data_fetch_may_answer_later(response.status_code, error_stack), NULL,
           NULL, error_stack);
       attempt_idx++) {
    chttp_response_destroy(&response);
    chttp_request(&request, &response, error_stack);
  }
  DataFetchManifest *manifest = NULL;
  if (!error_stack_is_empty(error_stack)) {
    error_stack_push(
        error_stack, ERROR_STATUS_HTTP_REQUEST_FAILED,
        get_formatted_string("could not reach MAGPIE-DATA for %s", url));
  } else if (response.status_code == 404) {
    error_stack_push(
        error_stack, ERROR_STATUS_HTTP_REQUEST_FAILED,
        release && !base_url
            ? get_formatted_string("MAGPIE-DATA has no data release %s",
                                   release)
            : get_formatted_string("there is no data manifest at %s", url));
  } else if (response.status_code != 200) {
    error_stack_push(error_stack, ERROR_STATUS_HTTP_REQUEST_FAILED,
                     get_formatted_string("downloading %s returned HTTP %ld",
                                          url, response.status_code));
  } else {
    manifest = data_fetch_manifest_parse(response.body, error_stack);
  }
  chttp_response_destroy(&response);
  free(url);
  return manifest;
}

// Where a stream of bytes goes: a file, hashed and counted on the way.
typedef struct DataFetchWriter {
  FILE *stream;
  SHA256_CTX hash;
  int64_t bytes;
  bool write_failed;
  // For a download: progress, every DATA_FETCH_REPORT_PERCENT of
  // `expected_bytes`, of `what` ("the data").
  int64_t expected_bytes;
  int reported_percent;
  const char *what;
  data_fetch_report_t report;
  void *report_context;
} DataFetchWriter;

static bool data_fetch_write(void *context, const unsigned char *bytes,
                             size_t length) {
  DataFetchWriter *writer = (DataFetchWriter *)context;
  if (fwrite(bytes, 1, length, writer->stream) != length) {
    writer->write_failed = true;
    return false;
  }
  sha256_update(&writer->hash, bytes, length);
  writer->bytes += (int64_t)length;
  if (writer->report && writer->expected_bytes > 0) {
    const int64_t percent = writer->bytes * 100 / writer->expected_bytes;
    if (percent >= writer->reported_percent + DATA_FETCH_REPORT_PERCENT &&
        percent < 100) {
      writer->reported_percent = (int)(percent / DATA_FETCH_REPORT_PERCENT *
                                       DATA_FETCH_REPORT_PERCENT);
      data_fetch_report(writer->report, writer->report_context,
                        get_formatted_string("  %d%% of %s",
                                             writer->reported_percent,
                                             writer->what));
    }
  }
  return true;
}

// The SHA-256 the writer saw. The caller frees.
static char *data_fetch_writer_digest(DataFetchWriter *writer) {
  uint8_t digest[SHA256_BLOCK_SIZE];
  sha256_final(&writer->hash, digest);
  return sha256_hex_digest(digest);
}

// Tries once to do what data_fetch_download_to_file does. Returns whether, if
// it failed, another try might not.
static bool
data_fetch_try_download_to_file(const char *url, const char *download_path,
                                int64_t expected_bytes, const char *what,
                                data_fetch_report_t report,
                                void *report_context, ErrorStack *error_stack) {
  DataFetchWriter writer = {0};
  writer.stream = fopen_safe(download_path, "wb", error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return false;
  }
  sha256_init(&writer.hash);
  writer.expected_bytes = expected_bytes;
  writer.what = what;
  writer.report = report;
  writer.report_context = report_context;
  const char *const headers[] = {"User-Agent: MAGPIE"};
  ChttpRequest request = {0};
  request.method = CHTTP_GET;
  request.url = url;
  request.headers = headers;
  request.num_headers = 1;
  request.timeout_seconds = DATA_FETCH_STALL_SECONDS;
  request.sink = data_fetch_write;
  request.sink_context = &writer;
  ChttpResponse response = {0};
  chttp_request(&request, &response, error_stack);
  const bool closed = fclose(writer.stream) == 0;
  const bool may_answer_later =
      !writer.write_failed && closed &&
      data_fetch_may_answer_later(response.status_code, error_stack);
  if (error_stack_is_empty(error_stack)) {
    if (response.status_code != 200) {
      error_stack_push(error_stack, ERROR_STATUS_HTTP_REQUEST_FAILED,
                       get_formatted_string("downloading %s returned HTTP %ld",
                                            url, response.status_code));
    } else if (!closed) {
      error_stack_push(error_stack, ERROR_STATUS_RW_WRITE_ERROR,
                       get_formatted_string("could not write %s: %s",
                                            download_path, strerror(errno)));
    } else if (writer.bytes != expected_bytes) {
      error_stack_push(error_stack, ERROR_STATUS_DATA_FETCH_FILE_MISMATCH,
                       get_formatted_string("%s is not what MAGPIE-DATA's "
                                            "manifest lists (%" PRId64
                                            " bytes; expected %" PRId64 ")",
                                            url, writer.bytes, expected_bytes));
    }
  }
  chttp_response_destroy(&response);
  return may_answer_later;
}

// Downloads `url` into `download_path`, streamed to disk, reporting progress
// as `what`, and checks that it is `expected_bytes` long; its SHA-256 is
// checked as it is installed. A second try starts the file again.
static void
data_fetch_download_to_file(const char *url, const char *download_path,
                            int64_t expected_bytes, const char *what,
                            data_fetch_report_t report, void *report_context,
                            ErrorStack *error_stack) {
  for (int attempt_idx = 0; attempt_idx < DATA_FETCH_MAX_ATTEMPTS;
       attempt_idx++) {
    const bool may_answer_later = data_fetch_try_download_to_file(
        url, download_path, expected_bytes, what, report, report_context,
        error_stack);
    if (!data_fetch_tries_again(attempt_idx, may_answer_later, report,
                                report_context, error_stack)) {
      return;
    }
  }
}

// Whether data recorded as `recorded` is release `tag`: MAGPIEs before
// releases recorded data-20260925 as 20260925.
static bool data_fetch_tag_matches(const char *recorded, const char *tag) {
  return strings_equal(recorded, tag) ||
         (has_prefix("data-", tag) && strings_equal(recorded, tag + 5));
}

void data_fetch_install_tarball(const char *archive_path,
                                const DataFetchManifest *manifest,
                                const char *data_dir,
                                data_fetch_report_t report,
                                void *report_context, ErrorStack *error_stack) {
  FILE *stream = fopen_safe(archive_path, "rb", error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  int64_t size = -1;
  (void)cfile_stream_size(stream, &size);
  fclose_or_die(stream);
  char *digest = sha256_hash_file(archive_path, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    free(digest);
    return;
  }
  const bool matches = size == manifest->tarball_bytes &&
                       strings_iequal(digest, manifest->tarball_sha256);
  if (!matches) {
    error_stack_push(
        error_stack, ERROR_STATUS_DATA_FETCH_FILE_MISMATCH,
        get_formatted_string("%s is not the data %s's manifest lists (%" PRId64
                             " bytes, SHA-256 %s; expected %" PRId64
                             " bytes, %s), so the data in %s is as it was",
                             archive_path, manifest->tag, size, digest,
                             manifest->tarball_bytes, manifest->tarball_sha256,
                             data_dir));
  }
  free(digest);
  if (!matches) {
    return;
  }
  if (!data_fetch_make_directories(data_dir)) {
    error_stack_push(error_stack, ERROR_STATUS_RW_WRITE_ERROR,
                     get_formatted_string("could not create %s: %s", data_dir,
                                          strerror(errno)));
    return;
  }
  // From here until the release is recorded, the directory says that what
  // it holds is incomplete: a fetch cut short leaves old files and new.
  data_fetch_record_version(data_dir, DATA_FETCH_INCOMPLETE, error_stack);
  if (error_stack_is_empty(error_stack)) {
    data_fetch_unpack(archive_path, data_dir, report, report_context,
                      error_stack);
  }
  if (error_stack_is_empty(error_stack)) {
    data_fetch_record_version(data_dir, manifest->tag, error_stack);
  }
  if (error_stack_is_empty(error_stack)) {
    data_fetch_report(report, report_context,
                      get_formatted_string("data %s is ready in %s",
                                           manifest->tag, data_dir));
  }
}

void data_fetch_from_manifest(const DataFetchManifest *manifest,
                              const char *data_dir, data_fetch_report_t report,
                              void *report_context, ErrorStack *error_stack) {
  char *recorded = data_fetch_recorded_version(data_dir);
  const bool current = recorded &&
                       data_fetch_tag_matches(recorded, manifest->tag) &&
                       data_fetch_has_layout(data_dir);
  free(recorded);
  if (current) {
    data_fetch_report(report, report_context,
                      get_formatted_string("%s already holds data %s", data_dir,
                                           manifest->tag));
    return;
  }
  if (!chttp_is_available()) {
    error_stack_push(
        error_stack, ERROR_STATUS_HTTP_UNAVAILABLE,
        string_duplicate("this build of MAGPIE cannot download files"));
    return;
  }
  if (!data_fetch_make_directories(data_dir)) {
    error_stack_push(error_stack, ERROR_STATUS_RW_WRITE_ERROR,
                     get_formatted_string("could not create %s: %s", data_dir,
                                          strerror(errno)));
    return;
  }
  const int64_t needed_bytes =
      manifest->tarball_bytes * DATA_FETCH_FREE_TENTHS_OF_TARBALL / 10;
  int64_t free_bytes = 0;
  if (cfile_free_bytes(data_dir, &free_bytes) && free_bytes < needed_bytes) {
    error_stack_push(
        error_stack, ERROR_STATUS_RW_WRITE_ERROR,
        get_formatted_string("the data needs about %" PRId64
                             " MB free beside %s, and there are %" PRId64 " MB",
                             needed_bytes / DATA_FETCH_MB, data_dir,
                             free_bytes / DATA_FETCH_MB));
    return;
  }
  char *archive_path = get_formatted_string("%s/.%s.download", data_dir,
                                            manifest->tarball_source);
  char *url = get_formatted_string("%s/%s", manifest->base_url,
                                   manifest->tarball_source);
  data_fetch_report(report, report_context,
                    get_formatted_string(
                        "downloading data %s (%" PRId64 " MB)", manifest->tag,
                        manifest->tarball_bytes / DATA_FETCH_MB));
  data_fetch_download_to_file(url, archive_path, manifest->tarball_bytes,
                              "the data", report, report_context, error_stack);
  free(url);
  if (error_stack_is_empty(error_stack)) {
    data_fetch_install_tarball(archive_path, manifest, data_dir, report,
                               report_context, error_stack);
  }
  (void)remove(archive_path);
  free(archive_path);
}

void data_fetch(const char *base_url, const char *release, const char *data_dir,
                data_fetch_report_t report, void *report_context,
                ErrorStack *error_stack) {
  DataFetchManifest *manifest =
      data_fetch_get_manifest(base_url, release, error_stack);
  if (!manifest) {
    // With the status of the failure it follows, which says what it was.
    error_stack_push(
        error_stack, error_stack_top(error_stack),
        get_formatted_string("the data in %s is as it was", data_dir));
    return;
  }
  data_fetch_from_manifest(manifest, data_dir, report, report_context,
                           error_stack);
  data_fetch_manifest_destroy(manifest);
}

// Opening books

void data_fetch_install_book(const char *download_path, const char *book_path,
                             const char *download_sha256,
                             const char *book_sha256, ErrorStack *error_stack) {
  char *received = sha256_hash_file(download_path, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  const bool download_matches = strings_iequal(received, download_sha256);
  if (!download_matches) {
    error_stack_push(error_stack, ERROR_STATUS_DATA_FETCH_FILE_MISMATCH,
                     get_formatted_string("%s is not the opening book "
                                          "MAGPIE-DATA's manifest lists "
                                          "(SHA-256 %s; expected %s)",
                                          download_path, received,
                                          download_sha256));
  }
  free(received);
  if (!download_matches) {
    return;
  }
  FILE *download = fopen_safe(download_path, "rb", error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  CFileAtomicWrite atomic_write;
  DataFetchWriter writer = {0};
  writer.stream = cfile_atomic_replace_begin(&atomic_write, book_path);
  if (!writer.stream) {
    error_stack_push(error_stack, ERROR_STATUS_RW_WRITE_ERROR,
                     get_formatted_string("could not create %s: %s", book_path,
                                          strerror(errno)));
    fclose_or_die(download);
    return;
  }
  sha256_init(&writer.hash);
  const bool unpacked =
      gzip_reader_decompress(download, data_fetch_write, &writer);
  fclose_or_die(download);
  char *book_received = data_fetch_writer_digest(&writer);
  const bool book_matches =
      unpacked && strings_iequal(book_received, book_sha256);
  const bool committed = cfile_atomic_write_end(&atomic_write, book_matches);
  if (!unpacked) {
    error_stack_push(
        error_stack, ERROR_STATUS_DATA_FETCH_FILE_MISMATCH,
        get_formatted_string("could not unpack %s into %s: it is corrupt, or "
                             "the disk is full",
                             download_path, book_path));
  } else if (!book_matches) {
    error_stack_push(error_stack, ERROR_STATUS_DATA_FETCH_FILE_MISMATCH,
                     get_formatted_string("the opening book unpacked from %s "
                                          "is not the one MAGPIE-DATA's "
                                          "manifest lists (SHA-256 %s; "
                                          "expected %s)",
                                          download_path, book_received,
                                          book_sha256));
  } else if (!committed) {
    error_stack_push(error_stack, ERROR_STATUS_RW_WRITE_ERROR,
                     get_formatted_string("could not write %s: %s", book_path,
                                          strerror(errno)));
  }
  free(book_received);
}

// Whether `book_path` holds `book` already: its size, then its SHA-256.
static bool data_fetch_book_is_current(const DataFetchBook *book,
                                       const char *book_path) {
  if (!cfile_access(book_path, CFILE_ACCESS_READ)) {
    return false;
  }
  ErrorStack *errors = error_stack_create();
  FILE *stream = fopen_safe(book_path, "rb", errors);
  int64_t size = -1;
  if (stream) {
    (void)cfile_stream_size(stream, &size);
    fclose_or_die(stream);
  }
  bool current = false;
  if (error_stack_is_empty(errors) && size == book->bytes) {
    char *digest = sha256_hash_file(book_path, errors);
    current = digest && strings_iequal(digest, book->sha256);
    free(digest);
  }
  error_stack_destroy(errors);
  return current;
}

static void data_fetch_one_book(const DataFetchBook *book, const char *data_dir,
                                data_fetch_report_t report,
                                void *report_context, ErrorStack *error_stack) {
  char *book_path =
      get_filepath(data_dir, book->lexicon, DATA_FILEPATH_TYPE_OPENING_BOOK);
  if (data_fetch_book_is_current(book, book_path)) {
    data_fetch_report(report, report_context,
                      get_formatted_string("the %s opening book in %s is up "
                                           "to date",
                                           book->lexicon, book_path));
    free(book_path);
    return;
  }
  // books/, as get_filepath names it: what comes before the file name.
  const size_t books_dir_length =
      (size_t)(cpath_basename(book_path) - book_path);
  char *books_dir = get_formatted_string(
      "%.*s", (int)(books_dir_length > 0 ? books_dir_length - 1 : 0),
      book_path);
  if (!data_fetch_make_directories(books_dir)) {
    error_stack_push(error_stack, ERROR_STATUS_RW_WRITE_ERROR,
                     get_formatted_string("could not create %s: %s", books_dir,
                                          strerror(errno)));
  }
  const int64_t needed_bytes =
      book->gz_bytes + book->bytes + (int64_t)DATA_FETCH_BOOK_SPARE_BYTES;
  int64_t free_bytes = 0;
  if (error_stack_is_empty(error_stack) &&
      cfile_free_bytes(books_dir, &free_bytes) && free_bytes < needed_bytes) {
    error_stack_push(
        error_stack, ERROR_STATUS_RW_WRITE_ERROR,
        get_formatted_string("the %s opening book needs about %" PRId64
                             " MB free in %s, and there are %" PRId64 " MB",
                             book->lexicon, needed_bytes / DATA_FETCH_MB,
                             books_dir, free_bytes / DATA_FETCH_MB));
  }
  char *download_path =
      get_formatted_string("%s/.%s.obk.gz.download", books_dir, book->lexicon);
  if (error_stack_is_empty(error_stack)) {
    char *url = get_formatted_string(
        "%s/download/%s/%s", DATA_FETCH_RELEASES_URL, book->tag, book->source);
    char *what = get_formatted_string("the %s opening book", book->lexicon);
    data_fetch_report(
        report, report_context,
        get_formatted_string("downloading the %s opening book (%s, %" PRId64
                             " MB; %" PRId64 " MB unpacked)",
                             book->lexicon, book->tag,
                             book->gz_bytes / DATA_FETCH_MB,
                             book->bytes / DATA_FETCH_MB));
    data_fetch_download_to_file(url, download_path, book->gz_bytes, what,
                                report, report_context, error_stack);
    free(what);
    free(url);
  }
  if (error_stack_is_empty(error_stack)) {
    data_fetch_report(
        report, report_context,
        get_formatted_string("unpacking the %s opening book", book->lexicon));
    data_fetch_install_book(download_path, book_path, book->gz_sha256,
                            book->sha256, error_stack);
  }
  (void)remove(download_path);
  if (error_stack_is_empty(error_stack)) {
    data_fetch_report(report, report_context,
                      get_formatted_string("the %s opening book is ready in %s",
                                           book->lexicon, book_path));
  }
  free(download_path);
  free(books_dir);
  free(book_path);
}

void data_fetch_books_from_manifest(const DataFetchManifest *manifest,
                                    const char *name, const char *data_dir,
                                    data_fetch_report_t report,
                                    void *report_context,
                                    ErrorStack *error_stack) {
  bool found = false;
  for (int book_idx = 0; book_idx < manifest->book_count; book_idx++) {
    found = found || !name ||
            strings_equal(manifest->books[book_idx].lexicon, name);
  }
  if (!found) {
    StringBuilder *known = string_builder_create();
    for (int book_idx = 0; book_idx < manifest->book_count; book_idx++) {
      string_builder_add_formatted_string(known, "%s%s",
                                          book_idx > 0 ? ", " : "",
                                          manifest->books[book_idx].lexicon);
    }
    char *names = string_builder_dump_and_destroy(known, NULL);
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG,
        manifest->book_count == 0
            ? get_formatted_string("MAGPIE-DATA's data %s has no opening books",
                                   manifest->tag)
            : get_formatted_string("there is no opening book for '%s' to "
                                   "download (there is: %s)",
                                   name, names));
    free(names);
    return;
  }
  for (int book_idx = 0;
       book_idx < manifest->book_count && error_stack_is_empty(error_stack);
       book_idx++) {
    const DataFetchBook *book = &manifest->books[book_idx];
    if (!name || strings_equal(book->lexicon, name)) {
      data_fetch_one_book(book, data_dir, report, report_context, error_stack);
    }
  }
}

void data_fetch_book(const char *name, const char *release,
                     const char *data_dir, data_fetch_report_t report,
                     void *report_context, ErrorStack *error_stack) {
  DataFetchManifest *manifest =
      data_fetch_get_manifest(NULL, release, error_stack);
  if (!manifest) {
    return;
  }
  data_fetch_books_from_manifest(manifest, name, data_dir, report,
                                 report_context, error_stack);
  data_fetch_manifest_destroy(manifest);
}
