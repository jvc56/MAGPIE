#include "data_fetch.h"

#include "../compat/cfile.h"
#include "../compat/chttp.h"
#include "../compat/cpath.h"
#include "../compat/sha256/sha256.h"
#include "../ent/board_layout.h"
#include "../ent/data_filepaths.h"
#include "../util/gzip_reader.h"
#include "../util/hash.h"
#include "../util/http_client.h"
#include "../util/io_util.h"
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
  // A book's download is reported every this many percent of it.
  DATA_FETCH_BOOK_REPORT_PERCENT = 10,
  // Room to spare beyond a book's download and the book, while both are on
  // disk.
  DATA_FETCH_BOOK_SPARE_BYTES = 64 * 1048576,
  // How long a book's download may make no progress before it fails.
  DATA_FETCH_BOOK_STALL_SECONDS = 120,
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
  // Room on disk a fetch asks for: the compressed tarball while it unpacks
  // (341 MB) and its contents (457 MB), and some to spare.
  DATA_FETCH_MIN_FREE_BYTES = 850 * 1048576,
  DATA_FETCH_COPY_BUFFER_BYTES = 65536,
  DATA_FETCH_MB = 1024 * 1024,
};

// What DATA_FETCH_VERSION_FILENAME holds while a fetch unpacks, in place of a
// version, so that one that never finished is known for what it is.
#define DATA_FETCH_INCOMPLETE "incomplete"

typedef struct DataFetchChunk {
  const char *suffix;
  int64_t bytes;
  const char *sha256;
} DataFetchChunk;

// The chunks of data-DATA_FETCH_VERSION.tgz at MAGPIE-DATA commit
// DATA_FETCH_COMMIT, in order. Update with either (sha256sum
// data-<version>.tgz.* at that commit).
static const DataFetchChunk data_fetch_chunks[] = {
    {"aa", 41943040,
     "2e38a2e8ca09d2a49738bbcc85f6a274d5b2dd5f540421a37f4fd40ef6fab7c1"},
    {"ab", 41943040,
     "9c88e6e6c0618fa0f1cc4e9f3bd7fdcda14acd6593778f972f780effda127588"},
    {"ac", 41943040,
     "44367939360d7430e0befb05a45b73b5eade2e97451dd17cf266f47713bdf016"},
    {"ad", 41943040,
     "9fd7672122256b128b5cb5a2a5d443b76f39fa7482b13072384c39b9dba9257d"},
    {"ae", 41943040,
     "8a03196980dad88f2ba8de086ef32c62bb70b8c2d3df60a7e277bafae25fd599"},
    {"af", 41943040,
     "7634a588bf1f878274a32405fa00dfdc0146782f5d4f22fc940dab14d9d9a86b"},
    {"ag", 41943040,
     "38e4ddaebad2a881a1835d8501cdbd6daaa55adccd5c0b783199cc83f87a4061"},
    {"ah", 41943040,
     "20dd7187d6ae706e124c6e13b5383466eb35f7979823345c41096fa27fabcb7b"},
    {"ai", 5876111,
     "6d080e2bf1d3114d00c0beebf36786c621ee26eca5e2097116c650076dab8efc"},
};

typedef struct DataFetchBook {
  // The book's name, a lexicon: books/<name>.obk.
  const char *name;
  // The MAGPIE-DATA release it is attached to, as <name>.obk.gz.
  const char *release_tag;
  int64_t download_bytes;
  const char *download_sha256;
  int64_t book_bytes;
  const char *book_sha256;
} DataFetchBook;

// The opening books, as download_data.sh's OPENING_BOOKS pins them (CI checks
// that the two agree). Update with it.
static const DataFetchBook data_fetch_books[] = {
    {"CSW24", "book-CSW24-20261206", 663017081,
     "289b870c0ce57d461f2ce67287db8691a058b3f9608c70eb526f522b1ca5eb6d",
     1305489072,
     "009265ae35d60012bf4b49c956391112b1034dd9234d15044a8ee7cd8916f888"},
};

static void data_fetch_report(data_fetch_report_t report, void *context,
                              char *message) {
  if (report) {
    report(context, message);
  }
  free(message);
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

// Downloads one chunk, checks it, and appends it to `archive`.
static void data_fetch_chunk(HttpClient *client, const char *url,
                             const DataFetchChunk *chunk, FILE *archive,
                             const char *archive_path,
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
  } else if ((int64_t)response.body_length != chunk->bytes ||
             !strings_iequal(received, chunk->sha256)) {
    error_stack_push(error_stack, ERROR_STATUS_DATA_FETCH_FILE_MISMATCH,
                     get_formatted_string(
                         "%s is not the data this MAGPIE expects (%zu "
                         "bytes, SHA-256 %s; expected %" PRId64 " bytes, %s)",
                         url, response.body_length, received, chunk->bytes,
                         chunk->sha256));
  } else if (fwrite(response.body, 1, response.body_length, archive) !=
             response.body_length) {
    error_stack_push(error_stack, ERROR_STATUS_RW_WRITE_ERROR,
                     get_formatted_string("could not write %s: %s",
                                          archive_path, strerror(errno)));
  }
  free(received);
  chttp_response_destroy(&response);
}

// Downloads the chunks one after another into `archive_path`.
static void data_fetch_download(const char *base_url, const char *archive_path,
                                data_fetch_report_t report,
                                void *report_context, ErrorStack *error_stack) {
  FILE *archive = fopen_safe(archive_path, "wb", error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  HttpClient *client = http_client_create("", NULL, NULL);
  const int chunk_count =
      (int)(sizeof(data_fetch_chunks) / sizeof(data_fetch_chunks[0]));
  for (int chunk_idx = 0;
       chunk_idx < chunk_count && error_stack_is_empty(error_stack);
       chunk_idx++) {
    const DataFetchChunk *chunk = &data_fetch_chunks[chunk_idx];
    char *url = get_formatted_string("%s/data-%s.tgz.%s", base_url,
                                     DATA_FETCH_VERSION, chunk->suffix);
    data_fetch_report(report, report_context,
                      get_formatted_string("downloading the data, part %d of "
                                           "%d (%" PRId64 " MB)",
                                           chunk_idx + 1, chunk_count,
                                           chunk->bytes / DATA_FETCH_MB));
    data_fetch_chunk(client, url, chunk, archive, archive_path, error_stack);
    free(url);
  }
  http_client_destroy(client);
  if (fclose(archive) != 0 && error_stack_is_empty(error_stack)) {
    error_stack_push(error_stack, ERROR_STATUS_RW_WRITE_ERROR,
                     get_formatted_string("could not write %s: %s",
                                          archive_path, strerror(errno)));
  }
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

// The data version `data_dir` records (DATA_FETCH_INCOMPLETE while a fetch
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
  data_fetch_state_t state = DATA_FETCH_STATE_CURRENT;
  if (version && strings_equal(version, DATA_FETCH_INCOMPLETE)) {
    state = DATA_FETCH_STATE_INCOMPLETE;
  } else if (!data_fetch_has_layout(data_dir)) {
    state = DATA_FETCH_STATE_MISSING;
  } else if (!version) {
    state = DATA_FETCH_STATE_UNVERSIONED;
  } else if (!strings_equal(version, DATA_FETCH_VERSION)) {
    state = DATA_FETCH_STATE_OUTDATED;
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
  if (!chttp_is_available()) {
    error_stack_push(
        error_stack, ERROR_STATUS_HTTP_UNAVAILABLE,
        string_duplicate("this build of MAGPIE cannot download files"));
    return;
  }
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
  HttpClient *client = http_client_create("", NULL, NULL);
  http_client_set_abort_check(client, data_fetch_files_aborted, &abort_state);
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
      if (error_stack_is_empty(error_stack)) {
        char *url = get_formatted_string("%s/%s", base_url, file->source);
        data_fetch_one_file(client, url, destination, file, error_stack);
        free(url);
      }
    }
    free(destination);
    abort_state.files_done++;
    abort_state.bytes_done += file->bytes;
  }
  http_client_destroy(client);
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

static bool data_fetch_download_sink(void *context, const unsigned char *bytes,
                                     size_t length) {
  DataFetchStream *stream = context;
  if (!data_fetch_stream_take(stream, bytes, length)) {
    return false;
  }
  return !stream->progress ||
         stream->progress(stream->context, 0, stream->bytes);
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

// Downloads `url` to `gz_path`, checking its SHA-256.
static void data_fetch_gzip_download(const char *url, const char *gz_path,
                                     const char *gz_sha256,
                                     data_fetch_files_progress_t progress,
                                     void *context, ErrorStack *error_stack) {
  DataFetchStream stream = {.output = fopen_safe(gz_path, "wb", error_stack),
                            .bytes = 0,
                            .written = true,
                            .progress = progress,
                            .context = context};
  if (!error_stack_is_empty(error_stack)) {
    return;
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

void data_fetch(const char *base_url, const char *data_dir,
                data_fetch_report_t report, void *report_context,
                ErrorStack *error_stack) {
  if (data_fetch_get_state(data_dir) == DATA_FETCH_STATE_CURRENT) {
    data_fetch_report(report, report_context,
                      get_formatted_string("%s already holds data version %s",
                                           data_dir, DATA_FETCH_VERSION));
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
  int64_t free_bytes = 0;
  if (cfile_free_bytes(data_dir, &free_bytes) &&
      free_bytes < DATA_FETCH_MIN_FREE_BYTES) {
    error_stack_push(
        error_stack, ERROR_STATUS_RW_WRITE_ERROR,
        get_formatted_string("the data needs about %d MB free beside %s, and "
                             "there are %" PRId64 " MB",
                             DATA_FETCH_MIN_FREE_BYTES / DATA_FETCH_MB,
                             data_dir, free_bytes / DATA_FETCH_MB));
    return;
  }
  char *archive_path = get_formatted_string("%s/.data-%s.tgz.download",
                                            data_dir, DATA_FETCH_VERSION);
  data_fetch_download(base_url ? base_url : DATA_FETCH_DEFAULT_BASE_URL,
                      archive_path, report, report_context, error_stack);
  // From here until the version is recorded, the directory says that what
  // it holds is incomplete: a fetch cut short leaves old files and new.
  if (error_stack_is_empty(error_stack)) {
    data_fetch_record_version(data_dir, DATA_FETCH_INCOMPLETE, error_stack);
  }
  if (error_stack_is_empty(error_stack)) {
    data_fetch_unpack(archive_path, data_dir, report, report_context,
                      error_stack);
  }
  (void)remove(archive_path);
  free(archive_path);
  if (error_stack_is_empty(error_stack)) {
    data_fetch_record_version(data_dir, DATA_FETCH_VERSION, error_stack);
  }
  if (error_stack_is_empty(error_stack)) {
    data_fetch_report(report, report_context,
                      get_formatted_string("data version %s is ready in %s",
                                           DATA_FETCH_VERSION, data_dir));
  }
}

// Opening books

static int data_fetch_book_count(void) {
  return (int)(sizeof(data_fetch_books) / sizeof(data_fetch_books[0]));
}

static const DataFetchBook *data_fetch_find_book(const char *name) {
  for (int book_idx = 0; book_idx < data_fetch_book_count(); book_idx++) {
    if (strings_equal(data_fetch_books[book_idx].name, name)) {
      return &data_fetch_books[book_idx];
    }
  }
  return NULL;
}

bool data_fetch_is_known_book(const char *name) {
  return name && data_fetch_find_book(name) != NULL;
}

char *data_fetch_known_books(void) {
  StringBuilder *names = string_builder_create();
  for (int book_idx = 0; book_idx < data_fetch_book_count(); book_idx++) {
    string_builder_add_formatted_string(names, "%s%s", book_idx > 0 ? ", " : "",
                                        data_fetch_books[book_idx].name);
  }
  return string_builder_dump_and_destroy(names, NULL);
}

static char *data_fetch_hex(const uint8_t digest[SHA256_BLOCK_SIZE]) {
  char *hex = malloc_or_die(2 * SHA256_BLOCK_SIZE + 1);
  for (int byte_idx = 0; byte_idx < SHA256_BLOCK_SIZE; byte_idx++) {
    (void)snprintf(hex + (ptrdiff_t)2 * byte_idx, 3, "%02x", digest[byte_idx]);
  }
  return hex;
}

// Where a stream of bytes goes: a file, hashed and counted on the way.
typedef struct DataFetchWriter {
  FILE *stream;
  SHA256_CTX hash;
  int64_t bytes;
  // For a download: progress, every DATA_FETCH_BOOK_REPORT_PERCENT of
  // `expected_bytes`.
  int64_t expected_bytes;
  int reported_percent;
  const char *name;
  data_fetch_report_t report;
  void *report_context;
} DataFetchWriter;

static bool data_fetch_write(void *context, const unsigned char *bytes,
                             size_t length) {
  DataFetchWriter *writer = (DataFetchWriter *)context;
  if (fwrite(bytes, 1, length, writer->stream) != length) {
    return false;
  }
  sha256_update(&writer->hash, bytes, length);
  writer->bytes += (int64_t)length;
  if (writer->report && writer->expected_bytes > 0) {
    const int64_t percent = writer->bytes * 100 / writer->expected_bytes;
    if (percent >= writer->reported_percent + DATA_FETCH_BOOK_REPORT_PERCENT &&
        percent < 100) {
      writer->reported_percent =
          (int)(percent / DATA_FETCH_BOOK_REPORT_PERCENT *
                DATA_FETCH_BOOK_REPORT_PERCENT);
      data_fetch_report(writer->report, writer->report_context,
                        get_formatted_string("  %d%% of the %s opening book",
                                             writer->reported_percent,
                                             writer->name));
    }
  }
  return true;
}

// The SHA-256 the writer saw. The caller frees.
static char *data_fetch_writer_digest(DataFetchWriter *writer) {
  uint8_t digest[SHA256_BLOCK_SIZE];
  sha256_final(&writer->hash, digest);
  return data_fetch_hex(digest);
}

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
                     get_formatted_string("%s is not the opening book this "
                                          "MAGPIE expects (SHA-256 %s; "
                                          "expected %s)",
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
                                          "is not the one this MAGPIE "
                                          "expects (SHA-256 %s; expected %s)",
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
  if (error_stack_is_empty(errors) && size == book->book_bytes) {
    char *digest = sha256_hash_file(book_path, errors);
    current = digest && strings_iequal(digest, book->book_sha256);
    free(digest);
  }
  error_stack_destroy(errors);
  return current;
}

// Downloads `book`'s .obk.gz from `url` into `download_path`, checking its
// size; the SHA-256 is checked as it is installed.
static void data_fetch_download_book(const DataFetchBook *book, const char *url,
                                     const char *download_path,
                                     data_fetch_report_t report,
                                     void *report_context,
                                     ErrorStack *error_stack) {
  DataFetchWriter writer = {0};
  writer.stream = fopen_safe(download_path, "wb", error_stack);
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  sha256_init(&writer.hash);
  writer.expected_bytes = book->download_bytes;
  writer.name = book->name;
  writer.report = report;
  writer.report_context = report_context;
  ChttpRequest request = {0};
  request.method = CHTTP_GET;
  request.url = url;
  request.timeout_seconds = DATA_FETCH_BOOK_STALL_SECONDS;
  request.sink = data_fetch_write;
  request.sink_context = &writer;
  ChttpResponse response = {0};
  chttp_request(&request, &response, error_stack);
  const bool closed = fclose(writer.stream) == 0;
  if (!error_stack_is_empty(error_stack)) {
    return;
  }
  if (response.status_code != 200) {
    error_stack_push(error_stack, ERROR_STATUS_HTTP_REQUEST_FAILED,
                     get_formatted_string("downloading %s returned HTTP %ld",
                                          url, response.status_code));
  } else if (!closed) {
    error_stack_push(error_stack, ERROR_STATUS_RW_WRITE_ERROR,
                     get_formatted_string("could not write %s: %s",
                                          download_path, strerror(errno)));
  } else if (writer.bytes != book->download_bytes) {
    error_stack_push(error_stack, ERROR_STATUS_DATA_FETCH_FILE_MISMATCH,
                     get_formatted_string("%s is not the opening book this "
                                          "MAGPIE expects (%" PRId64
                                          " bytes; expected %" PRId64 ")",
                                          url, writer.bytes,
                                          book->download_bytes));
  }
  chttp_response_destroy(&response);
}

static void data_fetch_one_book(const DataFetchBook *book, const char *base_url,
                                const char *data_dir,
                                data_fetch_report_t report,
                                void *report_context, ErrorStack *error_stack) {
  char *book_path =
      get_filepath(data_dir, book->name, DATA_FILEPATH_TYPE_OPENING_BOOK);
  if (data_fetch_book_is_current(book, book_path)) {
    data_fetch_report(report, report_context,
                      get_formatted_string("the %s opening book in %s is up "
                                           "to date",
                                           book->name, book_path));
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
  const int64_t needed_bytes = book->download_bytes + book->book_bytes +
                               (int64_t)DATA_FETCH_BOOK_SPARE_BYTES;
  int64_t free_bytes = 0;
  if (error_stack_is_empty(error_stack) &&
      cfile_free_bytes(books_dir, &free_bytes) && free_bytes < needed_bytes) {
    error_stack_push(
        error_stack, ERROR_STATUS_RW_WRITE_ERROR,
        get_formatted_string("the %s opening book needs about %" PRId64
                             " MB free in %s, and there are %" PRId64 " MB",
                             book->name, needed_bytes / DATA_FETCH_MB,
                             books_dir, free_bytes / DATA_FETCH_MB));
  }
  char *download_path =
      get_formatted_string("%s/.%s.obk.gz.download", books_dir, book->name);
  if (error_stack_is_empty(error_stack)) {
    char *url = get_formatted_string("%s/%s/%s.obk.gz", base_url,
                                     book->release_tag, book->name);
    data_fetch_report(
        report, report_context,
        get_formatted_string("downloading the %s opening book (%s, %" PRId64
                             " MB; %" PRId64 " MB unpacked)",
                             book->name, book->release_tag,
                             book->download_bytes / DATA_FETCH_MB,
                             book->book_bytes / DATA_FETCH_MB));
    data_fetch_download_book(book, url, download_path, report, report_context,
                             error_stack);
    free(url);
  }
  if (error_stack_is_empty(error_stack)) {
    data_fetch_report(
        report, report_context,
        get_formatted_string("unpacking the %s opening book", book->name));
    data_fetch_install_book(download_path, book_path, book->download_sha256,
                            book->book_sha256, error_stack);
  }
  (void)remove(download_path);
  if (error_stack_is_empty(error_stack)) {
    data_fetch_report(report, report_context,
                      get_formatted_string("the %s opening book is ready in %s",
                                           book->name, book_path));
  }
  free(download_path);
  free(books_dir);
  free(book_path);
}

void data_fetch_book(const char *name, const char *base_url,
                     const char *data_dir, data_fetch_report_t report,
                     void *report_context, ErrorStack *error_stack) {
  if (name && !data_fetch_is_known_book(name)) {
    char *known = data_fetch_known_books();
    error_stack_push(error_stack, ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG,
                     get_formatted_string("there is no opening book called "
                                          "'%s' to download (there is: %s)",
                                          name, known));
    free(known);
    return;
  }
  if (!chttp_is_available()) {
    error_stack_push(
        error_stack, ERROR_STATUS_HTTP_UNAVAILABLE,
        string_duplicate("this build of MAGPIE cannot download files"));
    return;
  }
  for (int book_idx = 0;
       book_idx < data_fetch_book_count() && error_stack_is_empty(error_stack);
       book_idx++) {
    const DataFetchBook *book = &data_fetch_books[book_idx];
    if (!name || strings_equal(book->name, name)) {
      data_fetch_one_book(
          book, base_url ? base_url : DATA_FETCH_DEFAULT_RELEASE_BASE_URL,
          data_dir, report, report_context, error_stack);
    }
  }
}
