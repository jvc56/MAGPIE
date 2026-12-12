//! Importing an opening book from disk (PLAN.md Phase 6): a `.obk`, or the
//! gzipped `.obk.gz` that MAGPIE-DATA's releases carry, checked by its
//! header and copied into the user data folder's books/, where the engine
//! looks for `<lexicon>.obk`. The engine checks the book against the
//! lexicon's word graph when it opens it.

use std::fs::File;
use std::io::{BufReader, Read, Write};
use std::path::{Path, PathBuf};

/// The file's first bytes (src/ent/opening_book.h).
const MAGIC: &[u8; 8] = b"MAGPIEOB";
const VERSION: u32 = 1;
/// The header's uint32s after the magic, and the ones read here.
const HEADER_UINT32S: usize = 20;
const HEADER_RACK_SIZE: usize = 2;
const HEADER_BOARD_DIM: usize = 3;
const HEADER_NUM_RACKS: usize = 7;
const HEADER_NUM_PRESENT: usize = 8;
const HEADER_SETTINGS_BYTES: usize = 19;
/// The settings line is a JSON object of the job's settings; far less.
const MAX_SETTINGS_BYTES: u32 = 1 << 20;

/// What a book's header says of it.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct BookHeader {
    pub lexicon: String,
    /// The racks it has a record for, and the ones with plays.
    pub racks: u32,
    pub present: u32,
}

/// Reads a book's header from its start, returning it and the bytes read.
pub fn read_header(reader: &mut impl Read) -> Result<(BookHeader, Vec<u8>), String> {
    let not_a_book = |_| "This isn't a MAGPIE opening book.".to_string();
    let mut bytes = vec![0u8; MAGIC.len() + HEADER_UINT32S * 4];
    reader.read_exact(&mut bytes).map_err(not_a_book)?;
    if &bytes[..MAGIC.len()] != MAGIC {
        return Err("This isn't a MAGPIE opening book.".into());
    }
    let field = |index: usize| {
        let start = MAGIC.len() + index * 4;
        u32::from_le_bytes([
            bytes[start],
            bytes[start + 1],
            bytes[start + 2],
            bytes[start + 3],
        ])
    };
    if field(0) != VERSION {
        return Err(format!(
            "This opening book is version {}; this MAGPIE reads version {VERSION}.",
            field(0)
        ));
    }
    if field(HEADER_RACK_SIZE) != 7 || field(HEADER_BOARD_DIM) != 15 {
        return Err(format!(
            "This opening book is for {}-tile racks on a {}×{} board.",
            field(HEADER_RACK_SIZE),
            field(HEADER_BOARD_DIM),
            field(HEADER_BOARD_DIM)
        ));
    }
    let settings_bytes = field(HEADER_SETTINGS_BYTES);
    if settings_bytes > MAX_SETTINGS_BYTES {
        return Err("This opening book's header is damaged.".into());
    }
    let header = BookHeader {
        lexicon: String::new(),
        racks: field(HEADER_NUM_RACKS),
        present: field(HEADER_NUM_PRESENT),
    };
    let mut settings = vec![0u8; settings_bytes as usize];
    reader.read_exact(&mut settings).map_err(not_a_book)?;
    bytes.extend_from_slice(&settings);
    let lexicon = serde_json::from_slice::<serde_json::Value>(&settings)
        .ok()
        .and_then(|settings| settings.get("lexicon")?.as_str().map(str::to_string))
        .filter(|name| lexicon_name_is_safe(name))
        .ok_or("This opening book doesn't say which lexicon it is for.")?;
    Ok((BookHeader { lexicon, ..header }, bytes))
}

/// A lexicon's name as a file name: letters and digits.
fn lexicon_name_is_safe(name: &str) -> bool {
    !name.is_empty() && name.len() <= 32 && name.chars().all(|c| c.is_ascii_alphanumeric())
}

/// Where the user data folder keeps a lexicon's book.
fn book_path(lexicon: &str) -> Option<PathBuf> {
    Some(
        super::desktop::user_data_dir()?
            .join("books")
            .join(format!("{lexicon}.obk")),
    )
}

/// Whether the user data folder has a book for the lexicon (downloaded or
/// imported), which Remove takes away.
pub fn has_book(lexicon: &str) -> bool {
    lexicon_name_is_safe(lexicon) && book_path(lexicon).is_some_and(|path| path.is_file())
}

/// Removes the lexicon's book from the user data folder.
pub fn remove_book(lexicon: &str) -> Result<(), String> {
    let Some(path) = book_path(lexicon).filter(|_| lexicon_name_is_safe(lexicon)) else {
        return Ok(());
    };
    match std::fs::remove_file(&path) {
        Ok(()) => Ok(()),
        Err(error) if error.kind() == std::io::ErrorKind::NotFound => Ok(()),
        Err(error) => Err(format!(
            "Couldn't remove the {lexicon} opening book: {error}. Restart MAGPIE and try again."
        )),
    }
}

/// Reads the book at `source` (gzipped when its name ends in .gz) and checks
/// its header, which `accept` approves by its lexicon; then copies it into
/// the user data folder, replacing the lexicon's book there. Off the UI's
/// thread: a book can be over a gigabyte.
pub async fn import_book(
    source: String,
    accept: impl FnOnce(&BookHeader) -> Result<(), String> + Send + 'static,
) -> Result<BookHeader, String> {
    let (sender, receiver) = futures::channel::oneshot::channel();
    std::thread::spawn(move || {
        let _ = sender.send(copy_book(Path::new(&source), accept));
    });
    receiver
        .await
        .unwrap_or_else(|_| Err("The import stopped.".into()))
}

fn copy_book(
    source: &Path,
    accept: impl FnOnce(&BookHeader) -> Result<(), String>,
) -> Result<BookHeader, String> {
    copy_book_to(source, accept, book_path)
}

/// Copies the book at `source` to where `target` puts its lexicon's book.
fn copy_book_to(
    source: &Path,
    accept: impl FnOnce(&BookHeader) -> Result<(), String>,
    target: impl FnOnce(&str) -> Option<PathBuf>,
) -> Result<BookHeader, String> {
    let file = File::open(source)
        .map_err(|error| format!("Couldn't open {}: {error}", source.display()))?;
    let gzipped = source
        .extension()
        .is_some_and(|extension| extension.eq_ignore_ascii_case("gz"));
    let mut reader: Box<dyn Read> = if gzipped {
        Box::new(flate2::read::GzDecoder::new(BufReader::new(file)))
    } else {
        Box::new(BufReader::new(file))
    };
    let (header, start) = read_header(&mut reader)?;
    accept(&header)?;
    let target = target(&header.lexicon).ok_or("MAGPIE has no data folder.")?;
    let folder = target.parent().ok_or("MAGPIE has no data folder.")?;
    std::fs::create_dir_all(folder)
        .map_err(|error| format!("Couldn't make {}: {error}", folder.display()))?;
    // Copied beside it first, so a failed copy leaves any book there whole.
    let partial = target.with_extension("obk.part");
    let copied = (|| -> std::io::Result<()> {
        let mut output = std::io::BufWriter::new(File::create(&partial)?);
        output.write_all(&start)?;
        std::io::copy(&mut reader, &mut output)?;
        output
            .into_inner()
            .map_err(|error| error.into_error())?
            .sync_all()
    })();
    let renamed = copied.and_then(|()| std::fs::rename(&partial, &target));
    if let Err(error) = renamed {
        let _ = std::fs::remove_file(&partial);
        return Err(format!("Couldn't copy the opening book: {error}"));
    }
    Ok(header)
}

#[cfg(test)]
mod tests {
    use super::*;

    /// A book's header with `settings` as its settings line.
    fn header_bytes(version: u32, settings: &str) -> Vec<u8> {
        let mut fields = [0u32; HEADER_UINT32S];
        fields[0] = version;
        fields[HEADER_RACK_SIZE] = 7;
        fields[HEADER_BOARD_DIM] = 15;
        fields[HEADER_NUM_RACKS] = 100;
        fields[HEADER_NUM_PRESENT] = 90;
        fields[HEADER_SETTINGS_BYTES] = settings.len() as u32;
        let mut bytes = MAGIC.to_vec();
        for field in fields {
            bytes.extend_from_slice(&field.to_le_bytes());
        }
        bytes.extend_from_slice(settings.as_bytes());
        bytes
    }

    #[test]
    fn reads_the_lexicon_from_the_header() {
        let bytes = header_bytes(1, r#"{"lexicon":"CSW24","plies":2}"#);
        let mut with_records = bytes.clone();
        with_records.extend_from_slice(&[0; 16]);
        let (header, read) = read_header(&mut with_records.as_slice()).unwrap();
        assert_eq!(
            header,
            BookHeader {
                lexicon: "CSW24".into(),
                racks: 100,
                present: 90
            }
        );
        assert_eq!(read, bytes);
        assert!(read_header(&mut header_bytes(2, "{}").as_slice())
            .unwrap_err()
            .contains("version 2"));
        assert!(read_header(&mut header_bytes(1, r#"{"lexicon":"../x"}"#).as_slice()).is_err());
        assert!(read_header(&mut &b"GZIP...."[..]).is_err());
    }

    #[test]
    fn copies_a_book_and_a_gzipped_one() {
        let folder = std::env::temp_dir().join(format!("magpie-books-test-{}", std::process::id()));
        std::fs::create_dir_all(&folder).unwrap();
        let mut book = header_bytes(1, r#"{"lexicon":"CSW24"}"#);
        book.extend((0..5000u32).map(|index| (index % 251) as u8));
        let plain = folder.join("plain.obk");
        std::fs::write(&plain, &book).unwrap();
        let gzipped = folder.join("CSW24.obk.gz");
        let mut encoder = flate2::write::GzEncoder::new(Vec::new(), flate2::Compression::default());
        encoder.write_all(&book).unwrap();
        std::fs::write(&gzipped, encoder.finish().unwrap()).unwrap();
        let target = folder.join("books").join("CSW24.obk");
        for source in [&plain, &gzipped] {
            let _ = std::fs::remove_file(&target);
            let header = copy_book_to(
                source,
                |_| Ok(()),
                |lexicon| Some(folder.join("books").join(format!("{lexicon}.obk"))),
            )
            .unwrap();
            assert_eq!(header.lexicon, "CSW24");
            assert_eq!(std::fs::read(&target).unwrap(), book);
        }
        // A book refused leaves nothing behind.
        let _ = std::fs::remove_file(&target);
        let refused = copy_book_to(&plain, |_| Err("no".into()), |_| Some(target.clone()));
        assert_eq!(refused.unwrap_err(), "no");
        assert!(!target.exists());
        std::fs::remove_dir_all(&folder).unwrap();
    }
}
