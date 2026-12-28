//! A lexicon's files in the user data folder (D45), by kind: its word graph
//! and the other files its download brought, its word map and its opening
//! book. The Lexicons window's menu lists them with their sizes and removes
//! them. Files that came with MAGPIE, in the installed data, are none of
//! these and stay.

use crate::lexicons::LexiconFile;
use std::path::{Path, PathBuf};

/// A lexicon's name as a file name: letters, digits, `_` and `-`.
fn name_is_safe(name: &str) -> bool {
    !name.is_empty()
        && name.len() <= 64
        && name
            .chars()
            .all(|c| c.is_ascii_alphanumeric() || c == '_' || c == '-')
}

/// The word map, the files that build it, and its lock.
const WORDMAP_SUFFIXES: [&str; 3] = ["wmp", "wmp.lock", "wmp.src"];

fn wordmap_files(data: &Path, lexicon: &str) -> Vec<PathBuf> {
    let lexica = data.join("lexica");
    WORDMAP_SUFFIXES
        .iter()
        .map(|suffix| lexica.join(format!("{lexicon}.{suffix}")))
        .collect()
}

/// A rack info table an earlier MAGPIEdx built (MAGPIE no longer uses
/// them), as `-rit auto` named it for the lexicon's own leaves or by the
/// older name, and their locks. Not listed or counted as the lexicon's;
/// deleting the lexicon deletes them with its other files.
fn leftover_rack_info_files(data: &Path, lexicon: &str) -> Vec<PathBuf> {
    let lexica = data.join("lexica");
    [
        format!("{lexicon}.{lexicon}.rit"),
        format!("{lexicon}.{lexicon}.rit.lock"),
        format!("{lexicon}.rit"),
        format!("{lexicon}.rit.lock"),
    ]
    .into_iter()
    .map(|name| lexica.join(name))
    .collect()
}

/// The opening book, and what a download that stopped left of it.
fn book_files(data: &Path, lexicon: &str) -> Vec<PathBuf> {
    let books = data.join("books");
    vec![
        books.join(format!("{lexicon}.obk")),
        books.join(format!("{lexicon}.obk.part")),
    ]
}

/// Every file of the lexicon's in lexica/: those named for it, as
/// `CSW21.kwg`, `CSW21.klv2` and `CSW21.rvt` are (and not `CSW21_ab.kwg`,
/// another lexicon's).
fn named_files(data: &Path, lexicon: &str) -> Vec<PathBuf> {
    let prefix = format!("{lexicon}.");
    let Ok(entries) = std::fs::read_dir(data.join("lexica")) else {
        return Vec::new();
    };
    entries
        .filter_map(Result::ok)
        .filter(|entry| entry.file_type().is_ok_and(|kind| kind.is_file()))
        .filter(|entry| entry.file_name().to_string_lossy().starts_with(&prefix))
        .map(|entry| entry.path())
        .collect()
}

/// The files of `kind`, as named; the lexicon's are its named files but
/// for its word map, which has a kind of its own, and a leftover rack info
/// table.
fn files_of(data: &Path, lexicon: &str, kind: LexiconFile) -> Vec<PathBuf> {
    match kind {
        LexiconFile::Wordmap => wordmap_files(data, lexicon),
        LexiconFile::OpeningBook => book_files(data, lexicon),
        LexiconFile::Lexicon => {
            let mut others = wordmap_files(data, lexicon);
            others.extend(leftover_rack_info_files(data, lexicon));
            named_files(data, lexicon)
                .into_iter()
                .filter(|path| !others.contains(path))
                .collect()
        }
    }
}

fn file_bytes(path: &Path) -> u64 {
    std::fs::metadata(path)
        .ok()
        .filter(std::fs::Metadata::is_file)
        .map_or(0, |metadata| metadata.len())
}

fn bytes_in(data: &Path, lexicon: &str, kind: LexiconFile) -> u64 {
    if !name_is_safe(lexicon) {
        return 0;
    }
    files_of(data, lexicon, kind)
        .iter()
        .map(|path| file_bytes(path))
        .sum()
}

/// Deletes the files of `kind`; deleting the lexicon deletes all of its
/// files, its word map, book and any leftover rack info table with it.
fn remove_in(data: &Path, lexicon: &str, kind: LexiconFile) -> Result<(), String> {
    if !name_is_safe(lexicon) {
        return Ok(());
    }
    let mut files = files_of(data, lexicon, kind);
    if kind == LexiconFile::Lexicon {
        files.extend(named_files(data, lexicon));
        files.extend(book_files(data, lexicon));
    }
    for path in files {
        match std::fs::remove_file(&path) {
            Ok(()) => {}
            Err(error) if error.kind() == std::io::ErrorKind::NotFound => {}
            Err(error) => {
                return Err(tr!(
                    "Couldn't delete {file}: {error}. Close what uses it (or restart MAGPIE) and try again.",
                    file = path.display(),
                    error
                ))
            }
        }
    }
    Ok(())
}

/// The bytes of the lexicon's files of `kind` in the user data folder: 0
/// when it has none there.
pub fn bytes(lexicon: &str, kind: LexiconFile) -> u64 {
    super::desktop::user_data_dir().map_or(0, |data| bytes_in(&data, lexicon, kind))
}

/// Deletes the lexicon's files of `kind` from the user data folder.
pub fn remove(lexicon: &str, kind: LexiconFile) -> Result<(), String> {
    match super::desktop::user_data_dir() {
        Some(data) => remove_in(&data, lexicon, kind),
        None => Ok(()),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn sizes_and_removes_a_lexicons_files_by_kind() {
        let data =
            std::env::temp_dir().join(format!("magpie-lexicon-files-test-{}", std::process::id()));
        let lexica = data.join("lexica");
        std::fs::create_dir_all(&lexica).unwrap();
        std::fs::create_dir_all(data.join("books")).unwrap();
        let write = |path: PathBuf, bytes: usize| std::fs::write(path, vec![0u8; bytes]).unwrap();
        write(lexica.join("CSW21.kwg"), 100);
        write(lexica.join("CSW21.klv2"), 20);
        // The full racks' values of its leaves, for the exact pool shift.
        write(lexica.join("CSW21.rvt"), 9);
        write(lexica.join("CSW21.wmp"), 300);
        write(lexica.join("CSW21.CSW21.rit"), 4000);
        write(data.join("books").join("CSW21.obk"), 50);
        // Another lexicon whose name starts the same.
        write(lexica.join("CSW21_ab.kwg"), 7);
        write(lexica.join("CSW21_ab.wmp"), 8);
        // A leftover rack info table is not the word graph's.
        assert_eq!(bytes_in(&data, "CSW21", LexiconFile::Lexicon), 129);
        assert_eq!(bytes_in(&data, "CSW21", LexiconFile::Wordmap), 300);
        assert_eq!(bytes_in(&data, "CSW21", LexiconFile::OpeningBook), 50);
        assert_eq!(bytes_in(&data, "../CSW21", LexiconFile::Lexicon), 0);
        remove_in(&data, "CSW21", LexiconFile::Wordmap).unwrap();
        assert_eq!(bytes_in(&data, "CSW21", LexiconFile::Wordmap), 0);
        assert_eq!(bytes_in(&data, "CSW21", LexiconFile::Lexicon), 129);
        remove_in(&data, "CSW21", LexiconFile::Lexicon).unwrap();
        for kind in LexiconFile::ALL {
            assert_eq!(bytes_in(&data, "CSW21", kind), 0);
        }
        // Deleting the lexicon deleted its leftover rack info table too.
        assert!(!lexica.join("CSW21.CSW21.rit").exists());
        assert_eq!(bytes_in(&data, "CSW21_ab", LexiconFile::Lexicon), 7);
        assert_eq!(bytes_in(&data, "CSW21_ab", LexiconFile::Wordmap), 8);
        std::fs::remove_dir_all(&data).unwrap();
    }
}
