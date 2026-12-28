//! Following a woogles.io game as it is played (desktop). Woogles gives a
//! game in progress only over its socket, and its socket token only to a
//! program that isn't a page on another site, so the web build can't.
//!
//! A thread asks for an anonymous socket token, joins the game's realm and
//! keeps the game's history: the whole `macondo.GameHistory` on joining,
//! then each move as it comes. After each change it sends the game as a
//! GCG, written as Macondo writes it (`gcgio.GameHistoryToGCG`), which the
//! app loads as it loads any game. A dropped connection joins again with a
//! new token: the history sent on joining brings the game up to date. The
//! few protobuf messages used are decoded here by hand, with the field
//! numbers of liwords' `ipc.proto` and `omgwords.proto` and Macondo's
//! `macondo.proto`.

use crate::live::{LiveGame, LiveUpdate};
use futures::channel::mpsc::{unbounded, UnboundedReceiver, UnboundedSender};
use magpie_client::types::ChallengeRule;
use std::io::{Read, Write};
use std::net::TcpStream;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use std::time::Duration;

const HOST: &str = "woogles.io";
const TOKEN_PATH: &str = "/api/user_service.AuthenticationService/GetSocketToken";
const METADATA_PATH: &str = "/api/game_service.GameMetadataService/GetMetadata";
/// How long a read waits before the thread checks whether to stop.
const READ_TIMEOUT: Duration = Duration::from_millis(500);
/// The longest wait before joining again after a dropped connection.
const MOST_RETRY_SECONDS: u64 = 30;

// The socket's message types (liwords `ipc.MessageType`).
const SERVER_GAMEPLAY_EVENT: u8 = 4;
const GAME_ENDED_EVENT: u8 = 5;
const GAME_HISTORY_REFRESHER: u8 = 6;
const ERROR_MESSAGE: u8 = 7;
const ONGOING_GAMES: u8 = 14;
const OMGWORDS_GAMEDOCUMENT: u8 = 45;

// `macondo.GameEvent.Type`.
const TILE_PLACEMENT_MOVE: i64 = 0;
const PHONY_TILES_RETURNED: i64 = 1;
const PASS: i64 = 2;
const CHALLENGE_BONUS: i64 = 3;
const EXCHANGE: i64 = 4;
const END_RACK_PTS: i64 = 5;
const TIME_PENALTY: i64 = 6;
const END_RACK_PENALTY: i64 = 7;
const UNSUCCESSFUL_CHALLENGE_TURN_LOSS: i64 = 8;

/// `macondo.PlayState.GAME_OVER`.
const GAME_OVER: i64 = 2;

// --- Protobuf, by hand --------------------------------------------------

/// A field's value: a number (varint, or fixed 32 or 64 bits) or bytes.
enum Value<'a> {
    Number(u64),
    Bytes(&'a [u8]),
}

fn varint(bytes: &[u8], at: &mut usize) -> Option<u64> {
    let mut value = 0u64;
    for shift in (0..64).step_by(7) {
        let byte = *bytes.get(*at)?;
        *at += 1;
        value |= u64::from(byte & 0x7f) << shift;
        if byte & 0x80 == 0 {
            return Some(value);
        }
    }
    None
}

/// A message's fields, in order: (field number, value). `None` when the
/// bytes aren't a message.
fn fields(bytes: &[u8]) -> Option<Vec<(u64, Value<'_>)>> {
    let mut at = 0;
    let mut found = Vec::new();
    while at < bytes.len() {
        let key = varint(bytes, &mut at)?;
        let value = match key & 7 {
            0 => Value::Number(varint(bytes, &mut at)?),
            1 => {
                let end = at.checked_add(8).filter(|end| *end <= bytes.len())?;
                let value = u64::from_le_bytes(bytes[at..end].try_into().ok()?);
                at = end;
                Value::Number(value)
            }
            2 => {
                let len = usize::try_from(varint(bytes, &mut at)?).ok()?;
                let end = at.checked_add(len).filter(|end| *end <= bytes.len())?;
                let value = Value::Bytes(&bytes[at..end]);
                at = end;
                value
            }
            5 => {
                let end = at.checked_add(4).filter(|end| *end <= bytes.len())?;
                let value = u32::from_le_bytes(bytes[at..end].try_into().ok()?);
                at = end;
                Value::Number(u64::from(value))
            }
            _ => return None,
        };
        found.push((key >> 3, value));
    }
    Some(found)
}

fn text(value: &Value) -> String {
    match value {
        Value::Bytes(bytes) => String::from_utf8_lossy(bytes).to_string(),
        Value::Number(_) => String::new(),
    }
}

/// An `int32`: negative numbers are ten-byte varints.
fn int(value: &Value) -> i64 {
    match value {
        Value::Number(number) => i64::from(*number as i32),
        Value::Bytes(_) => 0,
    }
}

/// A repeated `int32`, packed or not.
fn ints(value: &Value, into: &mut Vec<i64>) {
    match value {
        Value::Number(_) => into.push(int(value)),
        Value::Bytes(bytes) => {
            let mut at = 0;
            while let Some(number) = varint(bytes, &mut at) {
                into.push(i64::from(number as i32));
            }
        }
    }
}

/// The message in a field, or nothing.
fn message<'a>(value: &Value<'a>) -> &'a [u8] {
    match value {
        Value::Bytes(bytes) => bytes,
        Value::Number(_) => &[],
    }
}

// --- The game -------------------------------------------------------------

/// A `macondo.GameEvent`, the fields a GCG writes.
#[derive(Clone, Debug, Default, PartialEq)]
struct Event {
    note: String,
    rack: String,
    kind: i64,
    cumulative: i64,
    position: String,
    played_tiles: String,
    exchanged: String,
    score: i64,
    bonus: i64,
    end_rack_points: i64,
    lost_score: i64,
    player_index: usize,
}

fn decode_event(bytes: &[u8]) -> Option<Event> {
    let mut event = Event::default();
    for (field, value) in fields(bytes)? {
        match field {
            2 => event.note = text(&value),
            3 => event.rack = text(&value),
            4 => event.kind = int(&value),
            5 => event.cumulative = int(&value),
            9 => event.position = text(&value),
            10 => event.played_tiles = text(&value),
            11 => event.exchanged = text(&value),
            12 => event.score = int(&value),
            13 => event.bonus = int(&value),
            14 => event.end_rack_points = int(&value),
            15 => event.lost_score = int(&value),
            19 => event.player_index = int(&value).max(0) as usize,
            _ => {}
        }
    }
    Some(event)
}

#[derive(Clone, Debug, Default, PartialEq)]
struct Player {
    nickname: String,
    real_name: String,
}

/// A `macondo.GameHistory`, the fields a GCG writes.
#[derive(Clone, Debug, Default, PartialEq)]
struct History {
    events: Vec<Event>,
    players: Vec<Player>,
    original_gcg: String,
    lexicon: String,
    id_auth: String,
    uid: String,
    title: String,
    description: String,
    last_known_racks: Vec<String>,
    challenge_rule: i64,
    play_state: i64,
    final_scores: Vec<i64>,
    variant: String,
    board_layout: String,
    letter_distribution: String,
    starting_cgp: String,
}

fn decode_history(bytes: &[u8]) -> Option<History> {
    let mut history = History::default();
    for (field, value) in fields(bytes)? {
        match field {
            1 => history.events.push(decode_event(message(&value))?),
            2 => {
                let mut player = Player::default();
                for (field, value) in fields(message(&value))? {
                    match field {
                        1 => player.nickname = text(&value),
                        2 => player.real_name = text(&value),
                        _ => {}
                    }
                }
                history.players.push(player);
            }
            4 => history.original_gcg = text(&value),
            5 => history.lexicon = text(&value),
            6 => history.id_auth = text(&value),
            7 => history.uid = text(&value),
            8 => history.title = text(&value),
            9 => history.description = text(&value),
            10 => history.last_known_racks.push(text(&value)),
            12 => history.challenge_rule = int(&value),
            13 => history.play_state = int(&value),
            14 => ints(&value, &mut history.final_scores),
            15 => history.variant = text(&value),
            17 => history.board_layout = text(&value),
            18 => history.letter_distribution = text(&value),
            19 => history.starting_cgp = text(&value),
            _ => {}
        }
    }
    Some(history)
}

/// The history in a message whose field `field` holds one.
fn history_in(bytes: &[u8], field: u64) -> Option<History> {
    fields(bytes)?
        .into_iter()
        .find(|(number, _)| *number == field)
        .and_then(|(_, value)| decode_history(message(&value)))
}

/// The challenge rule a `macondo.ChallengeRule` names.
fn challenge_rule(rule: i64) -> ChallengeRule {
    match rule {
        0 => ChallengeRule::Void,
        2 | 5 => ChallengeRule::Double,
        3 => ChallengeRule::FivePerPlay,
        4 => ChallengeRule::TenPerPlay,
        _ => ChallengeRule::Single,
    }
}

impl History {
    fn ended(&self) -> bool {
        self.play_state == GAME_OVER || !self.final_scores.is_empty()
    }

    /// The game as a GCG, as Macondo's `GameHistoryToGCG` writes it with
    /// its header's extra lines: a pass just before the end rack's points
    /// is left out, and an unfinished game's racks end it. Multi-letter
    /// tiles' `#tile` lines are left out.
    fn gcg(&self) -> Result<String, String> {
        if !self.starting_cgp.is_empty() {
            return Err(tr!("This game starts from a position, which a GCG can't hold.").into());
        }
        if self.players.len() < 2 {
            return Err(tr!("The game has no players yet.").into());
        }
        let mut gcg = String::from("#character-encoding UTF-8\n");
        let mut line = |text: String| {
            gcg.push_str(&text);
            gcg.push('\n');
        };
        if !self.title.is_empty() {
            line(format!("#title {}", self.title));
        }
        if !self.description.is_empty() {
            line(format!("#description {}", self.description));
        }
        if !self.id_auth.is_empty() && !self.uid.is_empty() {
            line(format!("#id {} {}", self.id_auth, self.uid));
        }
        if !self.lexicon.is_empty() {
            line(format!("#lexicon {}", self.lexicon));
        }
        if !self.variant.is_empty() {
            line(format!("#game-type {}", self.variant));
        }
        if !self.board_layout.is_empty() && self.board_layout != "CrosswordGame" {
            line(format!("#board-layout {}", self.board_layout));
        }
        if !self.letter_distribution.is_empty() && self.letter_distribution != "english" {
            line(format!("#tile-distribution {}", self.letter_distribution));
        }
        for (index, player) in self.players.iter().take(2).enumerate() {
            let real_name = if player.real_name.is_empty() {
                &player.nickname
            } else {
                &player.real_name
            };
            line(format!(
                "#player{} {} {}",
                index + 1,
                player.nickname,
                real_name
            ));
        }
        for (index, event) in self.events.iter().enumerate() {
            let pass_before_end = matches!(event.kind, PASS | UNSUCCESSFUL_CHALLENGE_TURN_LOSS)
                && self
                    .events
                    .get(index + 1)
                    .is_some_and(|next| next.kind == END_RACK_PTS);
            if pass_before_end {
                continue;
            }
            let nick = &self
                .players
                .get(event.player_index)
                .ok_or(tr!("An event names a player the game doesn't have."))?
                .nickname;
            let rack = &event.rack;
            let total = event.cumulative;
            match event.kind {
                TILE_PLACEMENT_MOVE => line(format!(
                    ">{nick}: {rack} {} {} +{} {total}",
                    event.position, event.played_tiles, event.score
                )),
                PHONY_TILES_RETURNED => {
                    line(format!(">{nick}: {rack} -- -{} {total}", event.lost_score))
                }
                PASS => line(format!(">{nick}: {rack} - +0 {total}")),
                CHALLENGE_BONUS => line(format!(
                    ">{nick}: {rack} (challenge) +{} {total}",
                    event.bonus
                )),
                END_RACK_PTS => line(format!(
                    ">{nick}: ({rack}) +{} {total}",
                    event.end_rack_points
                )),
                EXCHANGE => line(format!(">{nick}: {rack} -{} +0 {total}", event.exchanged)),
                END_RACK_PENALTY => line(format!(
                    ">{nick}: {rack} ({rack}) -{} {total}",
                    event.lost_score
                )),
                TIME_PENALTY => line(format!(
                    ">{nick}: {rack} (time) -{} {total}",
                    event.lost_score
                )),
                UNSUCCESSFUL_CHALLENGE_TURN_LOSS => {
                    line(format!(">{nick}: {rack} - +0 {total}"));
                    line("#note #unsuccessful-challenge".into());
                }
                // A challenge itself (CHALLENGE) is no turn: its result is.
                _ => continue,
            }
            for note in event
                .note
                .split('\n')
                .map(str::trim)
                .filter(|note| !note.is_empty())
            {
                line(format!("#note {note}"));
            }
        }
        if !self.ended() {
            for (index, rack) in self.last_known_racks.iter().enumerate() {
                if !rack.is_empty() {
                    line(format!("#rack{} {rack}", index + 1));
                }
            }
        }
        Ok(gcg)
    }

    /// Adds a move the server sent (`ServerGameplayEvent`): its event, and
    /// the mover's new rack and the play state.
    fn add_move(&mut self, bytes: &[u8]) -> Option<()> {
        let mut event = None;
        let mut new_rack = None;
        for (field, value) in fields(bytes)? {
            match field {
                1 => event = Some(decode_event(message(&value))?),
                3 => new_rack = Some(text(&value)),
                5 => self.play_state = int(&value),
                _ => {}
            }
        }
        let event = event?;
        if let Some(rack) = new_rack {
            if self.last_known_racks.len() < 2 {
                self.last_known_racks.resize(2, String::new());
            }
            if let Some(slot) = self.last_known_racks.get_mut(event.player_index) {
                *slot = rack;
            }
        }
        self.events.push(event);
        Some(())
    }
}

/// The lobby's games being played (`GameInfoResponses`).
fn decode_lobby(bytes: &[u8]) -> Option<Vec<LiveGame>> {
    let mut games = Vec::new();
    for (field, value) in fields(bytes)? {
        if field != 1 {
            continue;
        }
        let mut game = LiveGame::default();
        for (field, value) in fields(message(&value))? {
            match field {
                1 => {
                    let mut name = String::new();
                    let mut rating = String::new();
                    for (field, value) in fields(message(&value))? {
                        match field {
                            2 => name = text(&value),
                            5 => rating = text(&value),
                            _ => {}
                        }
                    }
                    game.players.push((name, rating));
                }
                4 => game.time_control = text(&value),
                16 => game.id = text(&value),
                19 => {
                    for (field, value) in fields(message(&value))? {
                        match field {
                            1 => game.lexicon = text(&value),
                            5 => game.challenge_rule = Some(challenge_rule(int(&value))),
                            _ => {}
                        }
                    }
                }
                _ => {}
            }
        }
        if !game.id.is_empty() {
            games.push(game);
        }
    }
    Some(games)
}

/// A socket message's frames: (type, payload). Each is a two-byte length
/// (of the type and payload), the type, and the payload.
fn frames(bytes: &[u8]) -> Vec<(u8, &[u8])> {
    let mut found = Vec::new();
    let mut at = 0;
    while at + 3 <= bytes.len() {
        let len = usize::from(u16::from_be_bytes([bytes[at], bytes[at + 1]]));
        let end = at + 2 + len;
        if len == 0 || end > bytes.len() {
            break;
        }
        found.push((bytes[at + 2], &bytes[at + 3..end]));
        at = end;
    }
    found
}

// --- The connection --------------------------------------------------------

/// Stops a follow when dropped or told to.
pub struct FollowHandle {
    stop: Arc<AtomicBool>,
}

impl FollowHandle {
    pub fn stop(&self) {
        self.stop.store(true, Ordering::Relaxed);
    }
}

impl Drop for FollowHandle {
    fn drop(&mut self) {
        self.stop();
    }
}

/// Follows a game (`Some(id)`), or reads the lobby's games once (`None`),
/// on a thread of its own.
pub fn follow(game: Option<String>) -> (UnboundedReceiver<LiveUpdate>, FollowHandle) {
    let (sender, receiver) = unbounded();
    let stop = Arc::new(AtomicBool::new(false));
    let handle = FollowHandle {
        stop: Arc::clone(&stop),
    };
    let spawned = std::thread::Builder::new()
        .name("magpie-woogles".into())
        .spawn({
            let sender = sender.clone();
            move || run(game, &sender, &stop)
        });
    if let Err(error) = spawned {
        let _ = sender.unbounded_send(LiveUpdate::Failed(error.to_string()));
    }
    (receiver, handle)
}

fn run(game: Option<String>, sender: &UnboundedSender<LiveUpdate>, stop: &AtomicBool) {
    let mut wait = 1;
    loop {
        if stop.load(Ordering::Relaxed) {
            return;
        }
        match session(game.as_deref(), sender, stop) {
            // The game ended, the lobby was read, or the follow was stopped.
            Ok(true) => return,
            Ok(false) => wait = 1,
            Err(error) if game.is_none() => {
                let _ = sender.unbounded_send(LiveUpdate::Failed(error));
                return;
            }
            Err(error) => {
                // i18n: {error} is why the connection to Woogles was lost; {wait} is a number of seconds.
                let _ = sender.unbounded_send(LiveUpdate::Status(tr!(
                    "Connection lost ({error}); joining again in {wait} s…",
                    error,
                    wait
                )));
            }
        }
        for _ in 0..wait * 2 {
            if stop.load(Ordering::Relaxed) {
                return;
            }
            std::thread::sleep(Duration::from_millis(500));
        }
        wait = (wait * 2).min(MOST_RETRY_SECONDS);
    }
}

/// One connection: joins, and passes on what comes until it closes. True
/// when there is nothing more to follow.
fn session(
    game: Option<&str>,
    sender: &UnboundedSender<LiveUpdate>,
    stop: &AtomicBool,
) -> Result<bool, String> {
    use tungstenite::stream::MaybeTlsStream;
    use tungstenite::Message;
    let token = socket_token()?;
    let path = match game {
        Some(id) => format!("/game/{id}"),
        None => "/".to_string(),
    };
    let url = format!("wss://{HOST}/ws?token={token}&path={path}");
    let (mut socket, _) = tungstenite::connect(url.as_str()).map_err(|error| error.to_string())?;
    let stream = match socket.get_mut() {
        MaybeTlsStream::Plain(stream) => Some(&*stream),
        MaybeTlsStream::NativeTls(stream) => Some(stream.get_ref()),
        _ => None,
    };
    if let Some(stream) = stream {
        stream
            .set_read_timeout(Some(READ_TIMEOUT))
            .map_err(|error| error.to_string())?;
    }
    if game.is_some() {
        let _ = sender.unbounded_send(LiveUpdate::Status(
            tr!("Connected; waiting for the game…").into(),
        ));
    }
    let mut history: Option<History> = None;
    loop {
        if stop.load(Ordering::Relaxed) {
            let _ = socket.close(None);
            return Ok(true);
        }
        let message = match socket.read() {
            Ok(message) => message,
            Err(tungstenite::Error::Io(error))
                if matches!(
                    error.kind(),
                    std::io::ErrorKind::WouldBlock | std::io::ErrorKind::TimedOut
                ) =>
            {
                continue;
            }
            Err(tungstenite::Error::ConnectionClosed) => return Ok(false),
            Err(error) => return Err(error.to_string()),
        };
        let bytes = match message {
            Message::Binary(bytes) => bytes,
            Message::Close(_) => return Ok(false),
            _ => continue,
        };
        for (kind, payload) in frames(&bytes) {
            match kind {
                GAME_HISTORY_REFRESHER => {
                    let Some(refreshed) = history_in(payload, 1) else {
                        return Err(tr!("the game's history couldn't be read").into());
                    };
                    send_game(sender, &refreshed)?;
                    let ended = refreshed.ended();
                    history = Some(refreshed);
                    if ended {
                        let _ = socket.close(None);
                        return Ok(true);
                    }
                }
                SERVER_GAMEPLAY_EVENT => {
                    if let Some(history) = history.as_mut() {
                        if history.add_move(payload).is_some() {
                            send_game(sender, history)?;
                        }
                    }
                }
                GAME_ENDED_EVENT => {
                    if let Some(ended) = history_in(payload, 9) {
                        let mut ended = ended;
                        ended.play_state = GAME_OVER;
                        send_game(sender, &ended)?;
                    }
                    let _ = sender.unbounded_send(LiveUpdate::Ended);
                    let _ = socket.close(None);
                    return Ok(true);
                }
                ONGOING_GAMES if game.is_none() => {
                    let games = decode_lobby(payload).unwrap_or_default();
                    let _ = sender.unbounded_send(LiveUpdate::Lobby(games));
                    let _ = socket.close(None);
                    return Ok(true);
                }
                OMGWORDS_GAMEDOCUMENT => {
                    let _ = sender.unbounded_send(LiveUpdate::Failed(
                        tr!("This game is an annotated game, which can't be followed yet.").into(),
                    ));
                    let _ = socket.close(None);
                    return Ok(true);
                }
                ERROR_MESSAGE => {
                    let message = fields(payload)
                        .and_then(|found| found.into_iter().find(|(field, _)| *field == 1))
                        .map(|(_, value)| text(&value))
                        .unwrap_or_else(|| tr!("Woogles reported an error.").into());
                    let _ = sender.unbounded_send(LiveUpdate::Failed(message));
                    let _ = socket.close(None);
                    return Ok(true);
                }
                _ => {}
            }
        }
    }
}

fn send_game(sender: &UnboundedSender<LiveUpdate>, history: &History) -> Result<(), String> {
    let update = match history.gcg() {
        Ok(gcg) => LiveUpdate::Game {
            gcg,
            rule: challenge_rule(history.challenge_rule),
            ended: history.ended(),
        },
        Err(error) => LiveUpdate::Failed(error),
    };
    sender
        .unbounded_send(update)
        .map_err(|_| tr!("the app stopped listening").to_string())
}

/// An anonymous socket token, from Woogles' `GetSocketToken`.
fn socket_token() -> Result<String, String> {
    let body = post(TOKEN_PATH, "{}")?;
    let reply: serde_json::Value =
        serde_json::from_slice(&body).map_err(|error| error.to_string())?;
    reply["token"]
        .as_str()
        .map(str::to_string)
        .ok_or_else(|| tr!("Woogles gave no socket token").to_string())
}

/// What Woogles' `GetMetadata` says of game `id` (its players, ratings,
/// tournament or league, and day), as JSON, for the Load box's preview
/// (game_preview.rs). Woogles' API answers only a program that isn't a
/// page on another site, so it is asked here, off the app's thread.
pub async fn game_metadata(id: String) -> Result<String, String> {
    let (sender, receiver) = futures::channel::oneshot::channel();
    std::thread::spawn(move || {
        let body = format!("{{\"gameId\":{}}}", serde_json::Value::String(id));
        let reply =
            post(METADATA_PATH, &body).map(|reply| String::from_utf8_lossy(&reply).into_owned());
        let _ = sender.send(reply);
    });
    receiver
        .await
        .unwrap_or_else(|_| Err(tr!("the lookup stopped").to_string()))
}

/// Posts JSON `body` to Woogles' API at `path`; the reply's body.
fn post(path: &str, body: &str) -> Result<Vec<u8>, String> {
    let connector = native_tls::TlsConnector::new().map_err(|error| error.to_string())?;
    let stream = TcpStream::connect((HOST, 443)).map_err(|error| error.to_string())?;
    stream
        .set_read_timeout(Some(Duration::from_secs(20)))
        .map_err(|error| error.to_string())?;
    let mut stream = connector
        .connect(HOST, stream)
        .map_err(|error| error.to_string())?;
    let request = format!(
        "POST {path} HTTP/1.1\r\nHost: {HOST}\r\nUser-Agent: MAGPIE\r\nContent-Type: application/json\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{body}",
        body.len()
    );
    stream
        .write_all(request.as_bytes())
        .map_err(|error| error.to_string())?;
    let mut response = Vec::new();
    stream
        .read_to_end(&mut response)
        .map_err(|error| error.to_string())?;
    http_body(&response)
}

/// An HTTP/1.1 response's body, if it succeeded, unchunked.
fn http_body(response: &[u8]) -> Result<Vec<u8>, String> {
    let split = response
        .windows(4)
        .position(|window| window == b"\r\n\r\n")
        .ok_or(tr!("Woogles' reply was cut short"))?;
    let head = String::from_utf8_lossy(&response[..split]).to_lowercase();
    let body = &response[split + 4..];
    let status = head.split_whitespace().nth(1).unwrap_or("");
    if status != "200" {
        // i18n: {status} is an HTTP status code, such as 404.
        return Err(tr!("Woogles answered {status}", status));
    }
    if !head.contains("transfer-encoding: chunked") {
        return Ok(body.to_vec());
    }
    let mut unchunked = Vec::new();
    let mut at = 0;
    loop {
        let line_end = body
            .get(at..)
            .ok_or(tr!("Woogles' reply was cut short"))?
            .windows(2)
            .position(|window| window == b"\r\n")
            .ok_or(tr!("Woogles' reply was cut short"))?
            + at;
        let size_text = String::from_utf8_lossy(&body[at..line_end]);
        let size = usize::from_str_radix(size_text.split(';').next().unwrap_or("").trim(), 16)
            .map_err(|_| tr!("Woogles' reply was garbled"))?;
        at = line_end + 2;
        if size == 0 {
            return Ok(unchunked);
        }
        let end = at
            .checked_add(size)
            .filter(|end| *end <= body.len())
            .ok_or(tr!("Woogles' reply was cut short"))?;
        unchunked.extend_from_slice(&body[at..end]);
        at = end + 2;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_chunked_reply_cut_short_after_a_chunk_is_an_error() {
        let response = b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nabc";
        assert!(http_body(response).is_err());
        let whole = b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nabc\r\n0\r\n\r\n";
        assert_eq!(http_body(whole).unwrap(), b"abc");
    }

    /// Protobuf, by hand, for the tests.
    fn key(field: u64, wire: u64, into: &mut Vec<u8>) {
        put_varint((field << 3) | wire, into);
    }

    fn put_varint(mut value: u64, into: &mut Vec<u8>) {
        loop {
            let byte = (value & 0x7f) as u8;
            value >>= 7;
            if value == 0 {
                into.push(byte);
                return;
            }
            into.push(byte | 0x80);
        }
    }

    fn put_int(field: u64, value: i64, into: &mut Vec<u8>) {
        key(field, 0, into);
        put_varint(value as u64, into);
    }

    fn put_bytes(field: u64, bytes: &[u8], into: &mut Vec<u8>) {
        key(field, 2, into);
        put_varint(bytes.len() as u64, into);
        into.extend_from_slice(bytes);
    }

    fn event(player: i64, kind: i64, rack: &str, fill: impl Fn(&mut Vec<u8>)) -> Vec<u8> {
        let mut bytes = Vec::new();
        put_bytes(3, rack.as_bytes(), &mut bytes);
        put_int(4, kind, &mut bytes);
        fill(&mut bytes);
        put_int(19, player, &mut bytes);
        bytes
    }

    fn history() -> Vec<u8> {
        let mut bytes = Vec::new();
        put_bytes(
            1,
            &event(0, TILE_PLACEMENT_MOVE, "AEINRST", |bytes| {
                put_int(5, 66, bytes);
                put_bytes(9, b"8D", bytes);
                put_bytes(10, b"RETAINS", bytes);
                put_int(12, 66, bytes);
            }),
            &mut bytes,
        );
        put_bytes(
            1,
            &event(1, UNSUCCESSFUL_CHALLENGE_TURN_LOSS, "ADEHORZ", |bytes| {
                put_int(5, 0, bytes);
                put_bytes(2, b"first line\n\nsecond", bytes);
            }),
            &mut bytes,
        );
        for (nickname, real) in [("alice", "Alice Liddell"), ("bob", "")] {
            let mut player = Vec::new();
            put_bytes(1, nickname.as_bytes(), &mut player);
            put_bytes(2, real.as_bytes(), &mut player);
            put_bytes(2, &player, &mut bytes);
        }
        put_bytes(5, b"CSW24", &mut bytes);
        put_bytes(6, b"io.woogles", &mut bytes);
        put_bytes(7, b"abc123", &mut bytes);
        put_bytes(10, b"EEIOUUV", &mut bytes);
        put_bytes(10, b"ADEHORZ", &mut bytes);
        put_int(12, 2, &mut bytes);
        put_bytes(15, b"classic", &mut bytes);
        put_bytes(18, b"english", &mut bytes);
        bytes
    }

    #[test]
    fn a_history_is_written_as_macondo_writes_it() {
        let mut refresher = Vec::new();
        put_bytes(1, &history(), &mut refresher);
        let history = history_in(&refresher, 1).unwrap();
        assert_eq!(
            challenge_rule(history.challenge_rule),
            ChallengeRule::Double
        );
        assert_eq!(
            history.gcg().unwrap(),
            "#character-encoding UTF-8
#id io.woogles abc123
#lexicon CSW24
#game-type classic
#player1 alice Alice Liddell
#player2 bob bob
>alice: AEINRST 8D RETAINS +66 66
>bob: ADEHORZ - +0 0
#note #unsuccessful-challenge
#note first line
#note second
#rack1 EEIOUUV
#rack2 ADEHORZ
"
        );
    }

    #[test]
    fn a_move_adds_its_turn_and_rack() {
        let mut history = decode_history(&history()).unwrap();
        let mut gameplay = Vec::new();
        put_bytes(
            1,
            &event(0, EXCHANGE, "EEIOUUV", |bytes| {
                put_int(5, 66, bytes);
                put_bytes(11, b"UUV", bytes);
            }),
            &mut gameplay,
        );
        put_bytes(3, b"EEIOAST", &mut gameplay);
        history.add_move(&gameplay).unwrap();
        let gcg = history.gcg().unwrap();
        assert!(
            gcg.contains(">alice: EEIOUUV -UUV +0 66\n#rack1 EEIOAST\n"),
            "{gcg}"
        );
        // Once the game is over, no racks.
        history.final_scores.push(66);
        assert!(!history.gcg().unwrap().contains("#rack"));
    }

    #[test]
    fn frames_lobby_and_negative_numbers_decode() {
        let mut game = Vec::new();
        let mut player = Vec::new();
        put_bytes(2, b"carol", &mut player);
        put_bytes(5, b"1850", &mut player);
        put_bytes(1, &player, &mut game);
        put_bytes(16, b"xyz", &mut game);
        let mut request = Vec::new();
        put_bytes(1, b"NWL23", &mut request);
        put_int(5, 2, &mut request);
        put_bytes(19, &request, &mut game);
        let mut lobby = Vec::new();
        put_bytes(1, &game, &mut lobby);
        let mut message = Vec::new();
        message.extend_from_slice(&((lobby.len() + 1) as u16).to_be_bytes());
        message.push(ONGOING_GAMES);
        message.extend_from_slice(&lobby);
        let found = frames(&message);
        assert_eq!(found.len(), 1);
        let games = decode_lobby(found[0].1).unwrap();
        assert_eq!(games[0].id, "xyz");
        assert_eq!(games[0].lexicon, "NWL23");
        assert_eq!(
            games[0].players,
            [("carol".to_string(), "1850".to_string())]
        );
        assert_eq!(games[0].challenge_rule, Some(ChallengeRule::Double));
        let mut negative = Vec::new();
        put_int(15, -24, &mut negative);
        assert_eq!(decode_event(&negative).unwrap().lost_score, -24);
    }

    #[test]
    #[ignore]
    fn woogles_metadata_live() {
        // Needs the network: cargo test woogles_metadata_live -- --ignored
        let json = futures::executor::block_on(game_metadata("ebqzNXZoR5".into())).unwrap();
        let value: serde_json::Value = serde_json::from_str(&json).unwrap();
        assert_eq!(value["game_id"], "ebqzNXZoR5");
        assert_eq!(value["players"].as_array().map(Vec::len), Some(2));
    }

    /// Against woogles.io itself, on demand: `cargo test -- --ignored
    /// woogles_live`. Reads the lobby, then follows its first game until
    /// the game comes.
    #[test]
    #[ignore]
    fn woogles_live() {
        use futures::executor::block_on;
        use futures::StreamExt;
        let (mut lobby, _handle) = follow(None);
        let games = match block_on(lobby.next()) {
            Some(LiveUpdate::Lobby(games)) => games,
            other => panic!("no lobby: {other:?}"),
        };
        println!("{} games being played", games.len());
        let Some(game) = games.first() else { return };
        println!("following {} ({:?})", game.id, game.players);
        let (mut updates, _handle) = follow(Some(game.id.clone()));
        loop {
            match block_on(updates.next()) {
                Some(LiveUpdate::Game { gcg, rule, ended }) => {
                    println!("{rule:?}, ended {ended}\n{gcg}");
                    assert!(gcg.contains("#player1 "));
                    return;
                }
                Some(LiveUpdate::Status(status)) => println!("{status}"),
                other => panic!("no game: {other:?}"),
            }
        }
    }

    #[test]
    fn a_chunked_reply_is_put_together() {
        let reply = b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n4\r\n{\"to\r\n9\r\nken\":\"t\"}\r\n0\r\n\r\n";
        assert_eq!(http_body(reply).unwrap(), b"{\"token\":\"t\"}");
        assert!(http_body(b"HTTP/1.1 405 Method Not Allowed\r\n\r\n").is_err());
    }
}
