#ifndef DATA_FETCH_H
#define DATA_FETCH_H

#include "../util/io_util.h"
#include <stdbool.h>
#include <stdint.h>

// `data fetch`: downloads MAGPIE's data into a data directory with nothing but
// MAGPIE itself (no bash, curl or tar, which a Windows user does not have).
//
// It fetches the same versioned tarball download_data.sh does, from
// MAGPIE-DATA, in the same chunks, checks each chunk against the size and
// SHA-256 pinned in data_fetch.c, and unpacks it into the directory. Each
// file is written in one step, so an interrupted fetch leaves no partial
// file, and the directory records that it is incomplete until the last one
// is out. The tarball's symlinks are written as copies of what they point to:
// Windows cannot make links without privilege, and no loader depends on a
// file being a link.

// The data version this MAGPIE goes with: download_data.sh's DATA_VERSION,
// which CI checks it matches.
#define DATA_FETCH_VERSION "20260925"

// The MAGPIE-DATA commit whose chunks data_fetch.c pins: download_data.sh's
// DATA_COMMIT, which CI checks it matches. MAGPIE-DATA rebuilds a data
// version in place, so its main branch moves under a released MAGPIE and
// fails the pinned checksums; a commit does not move.
#define DATA_FETCH_COMMIT "3b1623500183f37d7b2374a8532ea3c93ae915cf"

// Where the chunks are published, each at <base url>/data-<version>.tgz.<aa..>.
#define DATA_FETCH_DEFAULT_BASE_URL                                            \
  "https://raw.githubusercontent.com/jvc56/MAGPIE-DATA/" DATA_FETCH_COMMIT     \
  "/versioned-tarballs"

// Where a fetch records, in the data directory, the data version it unpacked
// there (or that it is still unpacking).
#define DATA_FETCH_VERSION_FILENAME ".data-version"

// Called with a line of progress to show the user.
typedef void (*data_fetch_report_t)(void *context, const char *message);

// `data fetch book`: the opening books, which are too big for the data
// tarball. Each is a gzipped .obk attached to a MAGPIE-DATA release, pinned in
// data_fetch.c by release tag and the size and SHA-256 of both the download
// and the book, as download_data.sh --book pins them (CI checks the two
// agree).
#define DATA_FETCH_DEFAULT_RELEASE_BASE_URL                                    \
  "https://github.com/jvc56/MAGPIE-DATA/releases/download"

// Whether data_fetch_book knows a book called `name` (a lexicon, "CSW24").
bool data_fetch_is_known_book(const char *name);

// The names of the books data_fetch_book knows, ", "-separated. The caller
// frees.
char *data_fetch_known_books(void);

// Downloads opening book `name`, or every book it knows for NULL, from
// `base_url` (NULL for DATA_FETCH_DEFAULT_RELEASE_BASE_URL; the book is at
// <base url>/<release tag>/<name>.obk.gz) into `data_dir`'s books/, unless
// the book there is already the pinned one. The download is checked, then
// unpacked and the book checked, before it replaces anything, so a fetch that
// fails or is cut short leaves what was there. Not retried: run it again.
// Pushes onto `error_stack` and stops at the first failure. `report` may be
// NULL.
void data_fetch_book(const char *name, const char *base_url,
                     const char *data_dir, data_fetch_report_t report,
                     void *report_context, ErrorStack *error_stack);

// The second half of data_fetch_book, for a download already on disk:
// unpacks the gzipped book at `download_path` into `book_path` if the
// download's SHA-256 is `download_sha256` and the book's is `book_sha256`,
// and otherwise leaves `book_path` as it was.
void data_fetch_install_book(const char *download_path, const char *book_path,
                             const char *download_sha256,
                             const char *book_sha256, ErrorStack *error_stack);

// Fetches data version DATA_FETCH_VERSION from `base_url` (NULL for
// DATA_FETCH_DEFAULT_BASE_URL) into `data_dir`, creating it as needed, unless
// `data_dir` already records that version. Pushes onto `error_stack` and stops
// at the first failure. `report` may be NULL.
void data_fetch(const char *base_url, const char *data_dir,
                data_fetch_report_t report, void *report_context,
                ErrorStack *error_stack);

// The second half of data_fetch, for a data tarball already on disk: unpacks
// the .tgz at `archive_path` into `data_dir`, writing its symlinks as copies.
// The archive is not checked against the pinned SHA-256s.
void data_fetch_unpack_archive(const char *archive_path, const char *data_dir,
                               ErrorStack *error_stack);

// Creates `directory` and every directory on the way to it, splitting it at
// either separator on Windows. Returns whether it is there afterwards, with
// errno set if not.
bool data_fetch_make_directories(const char *directory);

// One file of a per-file download: where it goes, relative to the data
// directory, where it is, relative to the base URL, and what it holds.
typedef struct DataFetchFile {
  const char *path;
  const char *source;
  const char *sha256;
  int64_t bytes;
} DataFetchFile;

// Called before each file and once at the end, with the files and bytes done
// so far (a file already there counts as done); returns false to cancel.
typedef bool (*data_fetch_files_progress_t)(void *context, int files_done,
                                            int64_t bytes_done);

// Downloads each of `files` from `base_url` into `data_dir`, creating its
// folders, unless the file there already has the expected SHA-256. Each is
// checked against its size and SHA-256 and written in one step, so a failed
// or cancelled download leaves no partial file. Pushes onto `error_stack` and
// stops at the first failure or a cancel.
void data_fetch_files(const char *base_url, const char *data_dir,
                      const DataFetchFile *files, int count,
                      data_fetch_files_progress_t progress, void *context,
                      ErrorStack *error_stack);

// Downloads the gzipped file at `url`, streaming it to disk beside
// `destination` (no larger than memory need be), checks it against
// `gz_sha256`, and unpacks it to `destination` in one step, checked against
// `sha256`, creating its folder. `progress` gets the compressed bytes so far
// (files_done 0) and may cancel. Pushes onto `error_stack` on any failure,
// leaving nothing behind.
void data_fetch_gzipped_file(const char *url, const char *gz_sha256,
                             const char *destination, const char *sha256,
                             data_fetch_files_progress_t progress,
                             void *context, ErrorStack *error_stack);

// What a data directory holds, as far as starting MAGPIE goes.
typedef enum {
  // No data: no board layout, which every game needs. What tells a first run
  // apart from a typo.
  DATA_FETCH_STATE_MISSING,
  // A fetch started unpacking here and did not finish, so the files are a
  // mix of versions, or some are missing.
  DATA_FETCH_STATE_INCOMPLETE,
  // Data fetched for another MAGPIE, of another data version.
  DATA_FETCH_STATE_OUTDATED,
  // Data put there some other way (download_data.sh, by hand), which records
  // no version.
  DATA_FETCH_STATE_UNVERSIONED,
  // Data version DATA_FETCH_VERSION, fetched.
  DATA_FETCH_STATE_CURRENT,
} data_fetch_state_t;

data_fetch_state_t data_fetch_get_state(const char *data_dir);

#endif
