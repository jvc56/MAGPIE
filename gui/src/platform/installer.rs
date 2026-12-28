//! Updating the desktop app in place (update.rs): a release's package for
//! this platform is downloaded into the Downloads folder by a thread, over
//! HTTPS, following the redirects GitHub's release assets take, and then
//! opened as the platform opens an installer: Windows runs the setup
//! program, macOS opens the disk image, and Linux hands the .deb to the
//! desktop's software installer.

use futures::channel::mpsc::{unbounded, UnboundedReceiver, UnboundedSender};
use sha2::{Digest, Sha256};
use std::io::{BufRead, BufReader, Read, Write};
use std::net::TcpStream;
use std::path::PathBuf;
use std::time::Duration;

/// How a download goes.
#[derive(Clone, Debug, PartialEq)]
pub enum DownloadEvent {
    /// Bytes downloaded, of how many (0 when not known).
    Progress(u64, u64),
    /// Downloaded, to this path.
    Done(String),
    Failed(String),
}

/// The most redirects a download follows.
const MOST_REDIRECTS: usize = 8;
const READ_TIMEOUT: Duration = Duration::from_secs(60);
/// How many bytes pass between progress events.
const PROGRESS_STEP: u64 = 256 * 1024;

/// Downloads `url` into the Downloads folder as `name`, on a thread. The
/// file is kept only when its SHA-256 is `sha256` (hex): an installer is
/// run, so one the release doesn't vouch for is never kept.
pub fn download(
    url: String,
    name: String,
    sha256: Option<String>,
) -> UnboundedReceiver<DownloadEvent> {
    let (sender, receiver) = unbounded();
    std::thread::spawn(move || {
        let event = match fetch_to_file(&url, &name, sha256.as_deref(), &sender) {
            Ok(path) => DownloadEvent::Done(path),
            Err(message) => DownloadEvent::Failed(message),
        };
        let _ = sender.unbounded_send(event);
    });
    receiver
}

/// Opens the installer at `path` as the platform does.
pub fn open_installer(path: &str) -> Result<(), String> {
    let spawned = if cfg!(target_os = "windows") {
        std::process::Command::new(path).spawn()
    } else if cfg!(target_os = "macos") {
        std::process::Command::new("open").arg(path).spawn()
    } else {
        std::process::Command::new("xdg-open").arg(path).spawn()
    };
    spawned
        .map(|_| ())
        .map_err(|error| tr!("Couldn't open {path}: {error}", path, error))
}

/// Whether opening the installer should quit the app: Windows' setup
/// replaces the running program's files.
pub const QUIT_TO_INSTALL: bool = cfg!(target_os = "windows");

/// The user's Downloads folder, or the app's own when there is none.
fn downloads_folder() -> Option<PathBuf> {
    let home = std::env::var_os("USERPROFILE").or_else(|| std::env::var_os("HOME"));
    home.map(|home| PathBuf::from(home).join("Downloads"))
        .filter(|folder| folder.is_dir())
        .or_else(super::desktop::root_dir)
}

/// A URL's host and path (with its query): only https.
fn split_url(url: &str) -> Result<(String, String), String> {
    let rest = url
        .strip_prefix("https://")
        .ok_or_else(|| tr!("Not an https address: {url}", url))?;
    let (host, path) = match rest.find('/') {
        Some(at) => (&rest[..at], &rest[at..]),
        None => (rest, "/"),
    };
    Ok((host.to_string(), path.to_string()))
}

/// The body of an HTTPS GET, as the reader positioned at it, with its
/// length (0 when not given) and whether it is chunked; redirects followed.
type Body = (BufReader<native_tls::TlsStream<TcpStream>>, u64, bool);

fn get(url: &str, accept: &str) -> Result<Body, String> {
    let mut url = url.to_string();
    for _ in 0..MOST_REDIRECTS {
        let (host, request_path) = split_url(&url)?;
        let connector = native_tls::TlsConnector::new().map_err(|error| error.to_string())?;
        let stream = TcpStream::connect((host.as_str(), 443)).map_err(|error| error.to_string())?;
        stream
            .set_read_timeout(Some(READ_TIMEOUT))
            .map_err(|error| error.to_string())?;
        let mut stream = connector
            .connect(&host, stream)
            .map_err(|error| error.to_string())?;
        let request = format!(
            "GET {request_path} HTTP/1.1\r\nHost: {host}\r\nUser-Agent: MAGPIE\r\nAccept: {accept}\r\nConnection: close\r\n\r\n"
        );
        stream
            .write_all(request.as_bytes())
            .map_err(|error| error.to_string())?;
        let mut reader = BufReader::new(stream);
        let mut head = Vec::new();
        loop {
            let mut line = String::new();
            let read = reader
                .read_line(&mut line)
                .map_err(|error| error.to_string())?;
            if read == 0 || line == "\r\n" || line == "\n" {
                break;
            }
            head.push(line.trim_end().to_string());
        }
        let status = head
            .first()
            .and_then(|line| line.split_whitespace().nth(1))
            .unwrap_or("")
            .to_string();
        let header = |wanted: &str| {
            head.iter().skip(1).find_map(|line| {
                let (key, value) = line.split_once(':')?;
                key.trim()
                    .eq_ignore_ascii_case(wanted)
                    .then(|| value.trim().to_string())
            })
        };
        if status.starts_with('3') {
            url = header("location").ok_or(tr!("A redirect gave nowhere to go"))?;
            continue;
        }
        if status != "200" {
            // i18n: {status} is an HTTP status code, such as 404.
            return Err(tr!("The download answered {status}", status));
        }
        let total: u64 = header("content-length")
            .and_then(|length| length.parse().ok())
            .unwrap_or(0);
        let chunked = header("transfer-encoding")
            .is_some_and(|encoding| encoding.eq_ignore_ascii_case("chunked"));
        return Ok((reader, total, chunked));
    }
    Err(tr!("The download was redirected too many times").into())
}

/// A writer that hashes what passes through it.
struct Hashing<W: Write> {
    inner: W,
    hasher: Sha256,
}

impl<W: Write> Write for Hashing<W> {
    fn write(&mut self, buffer: &[u8]) -> std::io::Result<usize> {
        let written = self.inner.write(buffer)?;
        self.hasher.update(&buffer[..written]);
        Ok(written)
    }

    fn flush(&mut self) -> std::io::Result<()> {
        self.inner.flush()
    }
}

/// Copies a body into `into`, reporting progress.
fn copy(
    body: Body,
    into: &mut impl Write,
    sender: &UnboundedSender<DownloadEvent>,
) -> Result<(), String> {
    let (mut reader, total, chunked) = body;
    if chunked {
        copy_chunked(&mut reader, into, sender)
    } else {
        copy_body(&mut reader, into, total, sender)
    }
}

fn fetch_to_file(
    url: &str,
    name: &str,
    sha256: Option<&str>,
    sender: &UnboundedSender<DownloadEvent>,
) -> Result<String, String> {
    let sha256 = sha256.ok_or(tr!(
        "The release doesn't give this package's checksum: download it from the release page"
    ))?;
    let folder = downloads_folder().ok_or(tr!("There is no folder to download to"))?;
    std::fs::create_dir_all(&folder).map_err(|error| error.to_string())?;
    let path = folder.join(name);
    let body = get(url, "application/octet-stream")?;
    let mut partial = path.clone().into_os_string();
    partial.push(".part");
    let partial = PathBuf::from(partial);
    let file = std::fs::File::create(&partial).map_err(|error| error.to_string())?;
    let mut hashing = Hashing {
        inner: file,
        hasher: Sha256::new(),
    };
    if let Err(error) = copy(body, &mut hashing, sender) {
        let _ = std::fs::remove_file(&partial);
        return Err(error);
    }
    let Hashing {
        inner: file,
        hasher,
    } = hashing;
    drop(file);
    let got: String = hasher
        .finalize()
        .iter()
        .map(|byte| format!("{byte:02x}"))
        .collect();
    if !got.eq_ignore_ascii_case(sha256) {
        let _ = std::fs::remove_file(&partial);
        return Err(tr!("The download doesn't match the release's checksum").into());
    }
    std::fs::rename(&partial, &path).map_err(|error| error.to_string())?;
    Ok(path.to_string_lossy().to_string())
}

/// Downloads `url` as text, on a thread, sending its progress, then the
/// text: for files small enough to hold, such as a lexicon's definitions.
pub async fn fetch_text(
    url: String,
    accept: &'static str,
    progress: Option<UnboundedSender<DownloadEvent>>,
) -> Result<String, String> {
    let (sender, receiver) = futures::channel::oneshot::channel();
    std::thread::spawn(move || {
        let (quiet, _) = unbounded();
        let progress = progress.unwrap_or(quiet);
        let fetched = get(&url, accept).and_then(|body| {
            let mut bytes = Vec::new();
            copy(body, &mut bytes, &progress)?;
            String::from_utf8(bytes).map_err(|_| tr!("The download isn't text").to_string())
        });
        let _ = sender.send(fetched);
    });
    receiver
        .await
        .map_err(|_| tr!("The download stopped").to_string())?
}

fn copy_body(
    reader: &mut impl Read,
    file: &mut impl Write,
    total: u64,
    sender: &UnboundedSender<DownloadEvent>,
) -> Result<(), String> {
    let mut buffer = vec![0u8; 64 * 1024];
    let mut done: u64 = 0;
    let mut reported: u64 = 0;
    loop {
        let read = reader
            .read(&mut buffer)
            .map_err(|error| error.to_string())?;
        if read == 0 {
            break;
        }
        file.write_all(&buffer[..read])
            .map_err(|error| error.to_string())?;
        done += read as u64;
        if done - reported >= PROGRESS_STEP {
            reported = done;
            let _ = sender.unbounded_send(DownloadEvent::Progress(done, total));
        }
    }
    if total > 0 && done < total {
        return Err(tr!("The download was cut short").into());
    }
    Ok(())
}

fn copy_chunked(
    reader: &mut impl BufRead,
    file: &mut impl Write,
    sender: &UnboundedSender<DownloadEvent>,
) -> Result<(), String> {
    let mut done: u64 = 0;
    loop {
        let mut line = String::new();
        reader
            .read_line(&mut line)
            .map_err(|error| error.to_string())?;
        let size = u64::from_str_radix(line.split(';').next().unwrap_or("").trim(), 16)
            .map_err(|_| tr!("The download was garbled"))?;
        if size == 0 {
            return Ok(());
        }
        let mut chunk = reader.by_ref().take(size);
        let copied = std::io::copy(&mut chunk, file).map_err(|error| error.to_string())?;
        if copied < size {
            return Err(tr!("The download was cut short").into());
        }
        let mut end = String::new();
        reader
            .read_line(&mut end)
            .map_err(|error| error.to_string())?;
        done += size;
        let _ = sender.unbounded_send(DownloadEvent::Progress(done, 0));
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn an_address_splits_into_its_host_and_path() {
        assert_eq!(
            split_url("https://github.com/jvc56/MAGPIE/releases/download/v1/x.deb?a=b"),
            Ok((
                "github.com".to_string(),
                "/jvc56/MAGPIE/releases/download/v1/x.deb?a=b".to_string()
            ))
        );
        assert_eq!(
            split_url("https://example.com"),
            Ok(("example.com".to_string(), "/".to_string()))
        );
        assert!(split_url("http://example.com/x").is_err());
    }
}
