#ifndef DATA_FETCH_H
#define DATA_FETCH_H

#include "../util/io_util.h"
#include <stdbool.h>
#include <stdint.h>

// `data fetch`: downloads MAGPIE's data into a data directory with nothing but
// MAGPIE itself (no bash, curl or tar, which a Windows user does not have).
//
// The data is a MAGPIE-DATA release, tagged data-YYYYMMDD: its manifest.json
// names the release's tarball with its size and SHA-256, and each lexicon's
// opening book, if it has one. `data fetch` reads the latest release's
// manifest (or a release named with -release), downloads the tarball, streamed
// to disk, checks it against the manifest, and unpacks it into the directory,
// recording the release's tag. Each file is written in one step, so an
// interrupted fetch leaves no partial file, and the directory records that it
// is incomplete until the last one is out. The tarball's symlinks are written
// as copies of what they point to: Windows cannot make links without
// privilege, and no loader depends on a file being a link.
//
// A download that fails for the connection's or the server's sake is tried once
// more, from its start.
//
// A new edition of a lexicon reaches MAGPIE by a new release, with no new
// MAGPIE: the manifest's format, the one thing a MAGPIE pins, changes only
// when older MAGPIEs can't read the data.

// The manifest format this MAGPIE reads. A manifest of another format is
// refused, leaving the data as it was.
#define DATA_FETCH_FORMAT 1

// MAGPIE-DATA's releases: the latest's manifest is at
// <releases>/latest/download/manifest.json, and a release's files at
// <releases>/download/<tag>/<file>.
#define DATA_FETCH_RELEASES_URL "https://github.com/jvc56/MAGPIE-DATA/releases"

// Where a fetch records, in the data directory, the tag of the release it
// unpacked there (or that it is still unpacking).
#define DATA_FETCH_VERSION_FILENAME ".data-version"

// Called with a line of progress to show the user.
typedef void (*data_fetch_report_t)(void *context, const char *message);

// An opening book a release's manifest lists for a lexicon: a gzipped .obk
// attached to a MAGPIE-DATA release of its own, book-<LEXICON>-<date>, with
// the size and SHA-256 of both the download and the book.
typedef struct DataFetchBook {
  char *lexicon;
  char *tag;
  char *source;
  char *gz_sha256;
  int64_t gz_bytes;
  char *sha256;
  int64_t bytes;
} DataFetchBook;

// What `data fetch` reads of a release's manifest.json.
typedef struct DataFetchManifest {
  char *tag;
  // Where the release's files are: the tarball is <base_url>/<tarball_source>.
  char *base_url;
  char *tarball_source;
  char *tarball_sha256;
  int64_t tarball_bytes;
  DataFetchBook *books;
  int book_count;
} DataFetchManifest;

// Reads a manifest, or returns NULL, having pushed why: one that isn't
// JSON, lacks what `data fetch` reads, or is of a format other than
// DATA_FETCH_FORMAT (a newer one says a newer MAGPIE is needed).
DataFetchManifest *data_fetch_manifest_parse(const char *text,
                                             ErrorStack *error_stack);
void data_fetch_manifest_destroy(DataFetchManifest *manifest);

// The manifest at `base_url`/manifest.json, or for NULL that of release
// `release`, or for NULL too the latest release's. NULL, having pushed why,
// if it can't be had or read.
DataFetchManifest *data_fetch_get_manifest(const char *base_url,
                                           const char *release,
                                           ErrorStack *error_stack);

// Fetches the release `manifest` names into `data_dir`, creating it as needed,
// unless `data_dir` already records that release. Pushes onto `error_stack`
// and stops at the first failure, leaving the data as it was when the
// download fails. `report` may be NULL.
void data_fetch_from_manifest(const DataFetchManifest *manifest,
                              const char *data_dir, data_fetch_report_t report,
                              void *report_context, ErrorStack *error_stack);

// `data fetch`: data_fetch_get_manifest, then data_fetch_from_manifest.
void data_fetch(const char *base_url, const char *release, const char *data_dir,
                data_fetch_report_t report, void *report_context,
                ErrorStack *error_stack);

// The second half of data_fetch_from_manifest, for a tarball already on disk
// at `archive_path`: checks it against the manifest's size and SHA-256, and
// only then unpacks it into `data_dir` and records the manifest's tag. A
// tarball that doesn't match leaves `data_dir` as it was.
void data_fetch_install_tarball(const char *archive_path,
                                const DataFetchManifest *manifest,
                                const char *data_dir,
                                data_fetch_report_t report,
                                void *report_context, ErrorStack *error_stack);

// `data fetch book`: downloads opening book `name` (a lexicon, "CSW24"), or
// every book the manifest lists for NULL, into `data_dir`'s books/, unless the
// book there is already the manifest's. Each comes from
// DATA_FETCH_RELEASES_URL/download/<book tag>/<source>. The download is
// checked, then unpacked and the book checked, before it replaces anything,
// so a fetch that fails or is cut short leaves what was there. A failed
// download is tried once more. Pushes onto `error_stack` and stops at the first
// failure.
// `report` may be NULL.
void data_fetch_books_from_manifest(const DataFetchManifest *manifest,
                                    const char *name, const char *data_dir,
                                    data_fetch_report_t report,
                                    void *report_context,
                                    ErrorStack *error_stack);

// data_fetch_get_manifest for `release` (NULL for the latest), then
// data_fetch_books_from_manifest.
void data_fetch_book(const char *name, const char *release,
                     const char *data_dir, data_fetch_report_t report,
                     void *report_context, ErrorStack *error_stack);

// The second half of a book's fetch, for a download already on disk:
// unpacks the gzipped book at `download_path` into `book_path` if the
// download's SHA-256 is `download_sha256` and the book's is `book_sha256`,
// and otherwise leaves `book_path` as it was.
void data_fetch_install_book(const char *download_path, const char *book_path,
                             const char *download_sha256,
                             const char *book_sha256, ErrorStack *error_stack);

// The second half of data_fetch, for a data tarball already on disk: unpacks
// the .tgz at `archive_path` into `data_dir`, writing its symlinks as copies.
// The archive is not checked against a manifest.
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
// folders, unless the file there already has the expected SHA-256. A file
// whose contents the data already holds, in another file of its folder or
// one this download placed, is not downloaded: it is made a hard link to
// that file, or a copy where hard links can't be made. Each is checked
// against its size and SHA-256 and written in one step, so a failed or
// cancelled download leaves no partial file. Pushes onto `error_stack` and
// stops at the first failure or a cancel.
void data_fetch_files(const char *base_url, const char *data_dir,
                      const DataFetchFile *files, int count,
                      data_fetch_files_progress_t progress, void *context,
                      ErrorStack *error_stack);

// Downloads the gzipped file at `url`, streaming it to disk beside
// `destination` (no larger than memory need be), checks it against
// `gz_sha256`, and unpacks it to `destination` in one step, checked against
// `sha256`, creating its folder. `progress` gets the compressed bytes so far
// (files_done 0), from 0 again on a second try, and may cancel. Pushes onto
// `error_stack` on any failure, leaving nothing behind.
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
  // mix of releases, or some are missing.
  DATA_FETCH_STATE_INCOMPLETE,
  // Data put there some other way (download_data.sh, by hand), which records
  // no release.
  DATA_FETCH_STATE_UNVERSIONED,
  // A release `data fetch` put there, whose tag it records.
  DATA_FETCH_STATE_FETCHED,
} data_fetch_state_t;

data_fetch_state_t data_fetch_get_state(const char *data_dir);

#endif
