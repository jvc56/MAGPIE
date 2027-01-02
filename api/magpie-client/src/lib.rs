//! The typed, async engine API MAGPIE's GUI uses: the contract between the
//! GUI and the engine (MAGPIE_GUI_PLAN.md §5). The GUI never sees engine
//! commands or output; the engine's backends (a child process on desktop, a
//! Web Worker on the web, a canned mock) are hidden behind [`Engine`].
//!
//! Futures here are plain `Future`s, with no runtime of their own, and
//! aren't `Send` on the web.

mod budget;
mod connection;
#[cfg(feature = "mock")]
mod mock;
// A mock build keeps the native backend compiled but never starts it.
#[cfg(all(feature = "native", not(target_arch = "wasm32")))]
#[cfg_attr(feature = "mock", allow(dead_code))]
mod native;
#[cfg(all(feature = "web", target_arch = "wasm32"))]
mod web;

pub use budget::{desktop_budget, desktop_config, web_budget, WebDevice};
pub use magpie_types as types;
#[cfg(all(feature = "native", not(target_arch = "wasm32")))]
pub use native::run_engine_if_requested;

use connection::{Connection, Transport};
use magpie_types::wire::{game_update, reply_field, Request};
use magpie_types::{share_profile, valid_share_token};
use magpie_types::{
    AnalysisEvent, AnalysisRequest, BoardLayout, BookDownload, ChallengeRule, CommandStatus,
    ContributeStatus, DataFile, Distribution, DownloadStatus, EngineCapabilities, EngineConfig,
    EngineError, GameAction, GameRecord, GameUpdate, GcgHeader, GenOpts, HeatMap, LayoutInfo,
    LexiconInfo, Move, PegOutcomes, ShareKind, SharedLink, SolvedLine, TypedMove, WordLookup,
    WordmapStatus, PROTOCOL_VERSION,
};
use serde_json::Value;
use std::collections::HashMap;
use std::sync::{Arc, Mutex};

/// Without the native backend there is no engine process to start.
#[cfg(not(all(feature = "native", not(target_arch = "wasm32"))))]
pub fn run_engine_if_requested() {}

struct Inner {
    connection: Connection,
    transport: Box<dyn Transport>,
    distributions: Mutex<HashMap<String, Distribution>>,
    #[cfg(all(feature = "native", not(target_arch = "wasm32")))]
    native: Option<Arc<native::NativeTransport>>,
    #[cfg(all(feature = "web", target_arch = "wasm32"))]
    web: Option<Arc<web::WebTransport>>,
}

/// A handle to an engine. Cheap to clone; the engine stops when the last
/// clone is dropped.
#[derive(Clone)]
pub struct Engine {
    inner: Arc<Inner>,
}

/// Forwards to a shared native transport, so the engine can also reach it
/// for diagnostics.
#[cfg(all(feature = "native", not(target_arch = "wasm32")))]
#[cfg_attr(feature = "mock", allow(dead_code))]
struct SharedTransport(Arc<native::NativeTransport>);

#[cfg(all(feature = "native", not(target_arch = "wasm32")))]
impl Transport for SharedTransport {
    fn send_line(&self, line: String) -> bool {
        self.0.send_line(line)
    }
}

/// Forwards to a shared web transport, as [`SharedTransport`] does.
#[cfg(all(feature = "web", target_arch = "wasm32"))]
struct SharedWebTransport(Arc<web::WebTransport>);

#[cfg(all(feature = "web", target_arch = "wasm32"))]
impl Transport for SharedWebTransport {
    fn send_line(&self, line: String) -> bool {
        self.0.send_line(line)
    }
}

/// The budget the web build should use on this browser's device.
#[cfg(all(feature = "web", target_arch = "wasm32"))]
pub fn browser_budget() -> magpie_types::EngineBudget {
    web::browser_budget()
}

/// Whether this browser is on a phone or tablet, by its user agent, as the
/// budget decides.
#[cfg(all(feature = "web", target_arch = "wasm32"))]
pub fn browser_is_mobile() -> bool {
    web::browser_device().mobile
}

#[cfg_attr(feature = "mock", allow(dead_code))]
fn configure_request(config: &EngineConfig) -> Request {
    Request::Configure {
        wmp: config.budget.wordmap.wire_value().into(),
        threads: config.budget.threads.max(1),
        inference: config.budget.inference,
        census: config.budget.census,
        book: config.budget.opening_book,
        late_game_wordmap: config.budget.late_game_wordmap,
        pool_shift: config.budget.pool_shift.wire_value().into(),
    }
}

impl Engine {
    /// Starts the engine for this target and checks it speaks this protocol.
    /// A build with the mock feature gets the mock engine instead.
    pub async fn connect(config: EngineConfig) -> Result<Engine, EngineError> {
        #[cfg(feature = "mock")]
        {
            let _ = config;
            Ok(Engine::mock())
        }
        #[cfg(not(feature = "mock"))]
        {
            let engine = Engine::start(&config)?;
            match engine.hello().await {
                Ok(_) => Ok(engine),
                // An engine that stopped while starting says why, which is
                // what the person needs to see.
                Err(EngineError::Disconnected) => Err(engine
                    .diagnostics()
                    .pop()
                    .map(EngineError::Engine)
                    .unwrap_or(EngineError::Disconnected)),
                Err(error) => Err(error),
            }
        }
    }

    /// The desktop backend: the engine process (D24).
    #[cfg(all(not(feature = "mock"), feature = "native", not(target_arch = "wasm32")))]
    fn start(config: &EngineConfig) -> Result<Engine, EngineError> {
        let connection = Connection::default();
        let transport = Arc::new(native::NativeTransport::new(config, connection.clone()));
        // Every (re)started engine process gets the settings first.
        transport.set_startup_lines(vec![configure_request(config).to_line(0)]);
        Ok(Engine {
            inner: Arc::new(Inner {
                connection,
                transport: Box::new(SharedTransport(Arc::clone(&transport))),
                distributions: Mutex::new(HashMap::new()),
                native: Some(transport),
            }),
        })
    }

    /// The web backend: the engine worker (§7.2).
    #[cfg(all(not(feature = "mock"), feature = "web", target_arch = "wasm32"))]
    fn start(config: &EngineConfig) -> Result<Engine, EngineError> {
        let connection = Connection::default();
        // Every (re)started worker gets the settings first.
        let transport = Arc::new(web::WebTransport::new(
            config,
            connection.clone(),
            vec![configure_request(config).to_line(0)],
        )?);
        Ok(Engine {
            inner: Arc::new(Inner {
                connection,
                transport: Box::new(SharedWebTransport(Arc::clone(&transport))),
                distributions: Mutex::new(HashMap::new()),
                web: Some(transport),
            }),
        })
    }

    #[cfg(all(
        not(feature = "mock"),
        not(all(feature = "native", not(target_arch = "wasm32"))),
        not(all(feature = "web", target_arch = "wasm32"))
    ))]
    fn start(_config: &EngineConfig) -> Result<Engine, EngineError> {
        Err(EngineError::Engine(
            "This build has no engine backend.".into(),
        ))
    }

    /// A canned engine for UI work (§7.3).
    #[cfg(feature = "mock")]
    pub fn mock() -> Engine {
        let connection = Connection::default();
        let transport = mock::MockTransport::new(connection.clone());
        Engine {
            inner: Arc::new(Inner {
                connection,
                transport: Box::new(transport),
                distributions: Mutex::new(HashMap::new()),
                #[cfg(all(feature = "native", not(target_arch = "wasm32")))]
                native: None,
                #[cfg(all(feature = "web", target_arch = "wasm32"))]
                web: None,
            }),
        }
    }

    async fn call(&self, request: Request) -> Result<Value, EngineError> {
        let receiver = self
            .inner
            .connection
            .request(self.inner.transport.as_ref(), &request);
        receiver.await.unwrap_or(Err(EngineError::Disconnected))
    }

    #[cfg_attr(feature = "mock", allow(dead_code))]
    async fn hello(&self) -> Result<(), EngineError> {
        let reply = self.call(Request::Hello).await?;
        let protocol: u32 = reply_field(&reply, "protocol")?;
        if protocol != PROTOCOL_VERSION {
            return Err(EngineError::VersionMismatch {
                engine: protocol,
                client: PROTOCOL_VERSION,
            });
        }
        Ok(())
    }

    /// The engine process's id while it runs (desktop only), for
    /// diagnostics and the crash-recovery tests.
    pub fn engine_process_id(&self) -> Option<u32> {
        #[cfg(all(feature = "native", not(target_arch = "wasm32")))]
        if let Some(native) = &self.inner.native {
            return native.process_id();
        }
        None
    }

    /// The engine process's recent diagnostics (D50), for "Copy
    /// diagnostics".
    pub fn diagnostics(&self) -> Vec<String> {
        #[cfg(all(feature = "native", not(target_arch = "wasm32")))]
        if let Some(native) = &self.inner.native {
            return native.diagnostics();
        }
        #[cfg(all(feature = "web", target_arch = "wasm32"))]
        if let Some(web) = &self.inner.web {
            return web.diagnostics();
        }
        Vec::new()
    }

    /// The lexica the engine has data for, in the order D53 gives.
    pub async fn lexica(&self) -> Result<Vec<LexiconInfo>, EngineError> {
        let reply = self.call(Request::Lexica).await?;
        let mut lexica: Vec<LexiconInfo> = reply_field(&reply, "lexica")?;
        lexica.sort_by_key(|lexicon| (lexicon_rank(&lexicon.name), lexicon.name.clone()));
        Ok(lexica)
    }

    /// The board layouts in the data, MAGPIE's own and the user's.
    pub async fn layouts(&self) -> Result<Vec<LayoutInfo>, EngineError> {
        let reply = self.call(Request::Layouts).await?;
        reply_field(&reply, "layouts")
    }

    /// Saves a board layout under its name, in place of one of the user's
    /// that has it. Games on it take it as it now is from their next request.
    pub async fn save_layout(&self, layout: &BoardLayout) -> Result<(), EngineError> {
        self.call(Request::SaveLayout {
            name: layout.name.clone(),
            text: layout.to_text(),
        })
        .await
        .map(|_| ())
    }

    /// Deletes one of the user's board layouts.
    pub async fn delete_layout(&self, name: &str) -> Result<(), EngineError> {
        self.call(Request::DeleteLayout { name: name.into() })
            .await
            .map(|_| ())
    }

    /// A lexicon's letters, counts and scores.
    pub async fn distribution(&self, lexicon: &str) -> Result<Distribution, EngineError> {
        if let Some(cached) = self.inner.distributions.lock().unwrap().get(lexicon) {
            return Ok(cached.clone());
        }
        let reply = self
            .call(Request::Distribution {
                lexicon: lexicon.into(),
            })
            .await?;
        let distribution = Distribution {
            name: reply_field(&reply, "name")?,
            letters: reply_field(&reply, "letters")?,
        };
        self.inner
            .distributions
            .lock()
            .unwrap()
            .insert(lexicon.into(), distribution.clone());
        Ok(distribution)
    }

    /// The on-turn player's chance of winning, in percent, by the win
    /// percentage table of `lexicon`'s distribution: ahead by `spread`, and
    /// ahead by `spread + change`, with `bag` tiles in the bag and the racks
    /// holding `racks` (the on-turn player's first).
    pub async fn win_pct(
        &self,
        lexicon: &str,
        spread: i32,
        change: i32,
        bag: u32,
        racks: [u32; 2],
    ) -> Result<(f64, f64), EngineError> {
        let reply = self
            .call(Request::WinPct {
                lexicon: lexicon.into(),
                spread,
                change,
                bag,
                on_turn_rack: racks[0],
                off_turn_rack: racks[1],
            })
            .await?;
        Ok((
            reply_field(&reply, "winPct")?,
            reply_field(&reply, "changedWinPct")?,
        ))
    }

    /// What a GCG's header says; `fallback_lexicon` when it names none.
    pub async fn gcg_header(
        &self,
        gcg: &str,
        fallback_lexicon: &str,
    ) -> Result<GcgHeader, EngineError> {
        let reply = self
            .call(Request::GcgHeader {
                gcg: gcg.into(),
                fallback_lexicon: fallback_lexicon.into(),
            })
            .await?;
        serde_json::from_value(reply).map_err(|error| EngineError::Protocol(error.to_string()))
    }

    /// A game's GCG from a cross-tables or woogles.io game id or URL, a
    /// GCG's URL, or a file, as the command line's `load` takes it.
    pub async fn fetch_gcg(&self, source: &str) -> Result<String, EngineError> {
        let reply = self
            .call(Request::FetchGcg {
                source: source.into(),
            })
            .await?;
        reply_field(&reply, "gcg")
    }

    #[allow(clippy::too_many_arguments)]
    async fn game(
        &self,
        action: &str,
        gcg: &str,
        lexicon: &str,
        event_index: usize,
        rack: &str,
        mv: &str,
        note: &str,
    ) -> Result<GameUpdate, EngineError> {
        let reply = self
            .call(Request::Game {
                action: action.into(),
                gcg: gcg.into(),
                lexicon: lexicon.into(),
                event_index,
                rack: rack.into(),
                mv: mv.into(),
                note: note.into(),
                cgp: String::new(),
                seed: 0,
                player: 0,
                challenge_rule: 0,
            })
            .await?;
        game_update(&reply, lexicon)
    }

    /// Reads a GCG. Its `#lexicon` line decides the lexicon, or
    /// `fallback_lexicon` when it has none; `lexicon_override` replaces both
    /// ("open it as FRA20", D52). A lexicon this engine has no data for is
    /// [`EngineError::UnsupportedLexicon`].
    pub async fn import_gcg(
        &self,
        gcg: &str,
        fallback_lexicon: &str,
        lexicon_override: Option<&str>,
    ) -> Result<GameRecord, EngineError> {
        let header = self.gcg_header(gcg, fallback_lexicon).await?;
        let lexicon = lexicon_override.unwrap_or(&header.lexicon).to_string();
        let lexica = self.lexica().await?;
        if !lexica.iter().any(|known| known.name == lexicon) {
            let suggestion = suggest_lexicon(&lexicon, &lexica);
            return Err(EngineError::UnsupportedLexicon {
                name: lexicon,
                suggestion,
            });
        }
        let text = if lexicon_override.is_some() {
            replace_lexicon_line(gcg, &lexicon)
        } else {
            gcg.to_string()
        };
        match self.game("import", &text, &lexicon, 0, "", "", "").await {
            Ok(update) => Ok(update.record),
            Err(error) => Err(self.missing_layout(&text).await.unwrap_or(error)),
        }
    }

    /// What is wrong with a GCG on a board layout this engine doesn't have.
    async fn missing_layout(&self, gcg: &str) -> Option<EngineError> {
        let name = GameRecord::gcg_layout(gcg)?;
        let layouts = self.layouts().await.ok()?;
        let known = matches!(name.as_str(), "CrosswordGame" | "standard15")
            || layouts.iter().any(|known| known.layout.name == name);
        (!known).then(|| {
            EngineError::Engine(format!(
                "The game is on the board layout {name}, which isn't here. Make a layout of that name in Board layouts to open it."
            ))
        })
    }

    /// A new, empty game on the standard board.
    pub async fn new_game(
        &self,
        lexicon: &str,
        players: [&str; 2],
    ) -> Result<GameRecord, EngineError> {
        self.new_game_on(lexicon, players, "").await
    }

    /// A new, empty game on the board `layout` names, the standard one when
    /// it is empty.
    pub async fn new_game_on(
        &self,
        lexicon: &str,
        players: [&str; 2],
        layout: &str,
    ) -> Result<GameRecord, EngineError> {
        let gcg = GameRecord::gcg_on_layout(&GameRecord::new_gcg(lexicon, players), layout);
        Ok(self
            .game("import", &gcg, lexicon, 0, "", "", "")
            .await?
            .record)
    }

    /// Applies a change to a game.
    pub async fn apply(
        &self,
        game: &GameRecord,
        action: &GameAction,
    ) -> Result<GameUpdate, EngineError> {
        match action {
            GameAction::Commit { at, rack, mv, note } => {
                self.game("commit", &game.gcg, &game.lexicon, *at, rack, mv, note)
                    .await
            }
            GameAction::Note { at, note } => {
                self.game("note", &game.gcg, &game.lexicon, *at, "", "", note)
                    .await
            }
            GameAction::Challenge { at, bonus } => {
                // The move field carries a challenge's bonus points.
                let points = bonus.map(|points| points.to_string()).unwrap_or_default();
                self.game("challenge", &game.gcg, &game.lexicon, *at, "", &points, "")
                    .await
            }
            GameAction::Deal { first, seed } => {
                self.live("deal", game, "", *first, *seed, ChallengeRule::Void, false)
                    .await
            }
            GameAction::LiveMove {
                player,
                mv,
                rule,
                seed,
                unchallenged,
            } => {
                let action = if *unchallenged {
                    "liveMoveUnchallenged"
                } else {
                    "liveMove"
                };
                self.live(action, game, mv, *player, *seed, *rule, true)
                    .await
            }
            GameAction::LiveChallenge { player, rule } => {
                self.live("liveChallenge", game, "", *player, 0, *rule, true)
                    .await
            }
        }
    }

    /// A live-game action (D16): the game as it stands, with the physical
    /// position (both racks) its last snapshot holds.
    #[allow(clippy::too_many_arguments)]
    async fn live(
        &self,
        action: &str,
        game: &GameRecord,
        mv: &str,
        player: usize,
        seed: u32,
        rule: ChallengeRule,
        with_position: bool,
    ) -> Result<GameUpdate, EngineError> {
        let cgp = if with_position {
            game.live_cgp()
        } else {
            String::new()
        };
        let reply = self
            .call(Request::Game {
                action: action.into(),
                gcg: game.gcg.clone(),
                lexicon: game.lexicon.clone(),
                event_index: game.event_count(),
                rack: String::new(),
                mv: mv.into(),
                note: String::new(),
                cgp,
                seed,
                player: player as u32,
                challenge_rule: rule.wire_value(),
            })
            .await?;
        game_update(&reply, &game.lexicon)
    }

    /// Ranks the moves at event `at` by static equity (D35).
    pub async fn generate(
        &self,
        game: &GameRecord,
        at: usize,
        opts: &GenOpts,
    ) -> Result<Vec<Move>, EngineError> {
        let reply = self
            .call(Request::Generate {
                gcg: game.gcg.clone(),
                lexicon: game.lexicon.clone(),
                event_index: at,
                rack: opts.rack.clone().unwrap_or_default(),
                count: opts.count,
                typed: None,
            })
            .await?;
        reply_field(&reply, "moves")
    }

    /// The opponent's highest-scoring plays at `at`, as many as
    /// `opts.count`, from the tiles the player on turn can't see: the
    /// unseen tiles, less `opts.rack` when it is the on-turn player's.
    pub async fn threats(
        &self,
        game: &GameRecord,
        at: usize,
        opts: &GenOpts,
    ) -> Result<Vec<Move>, EngineError> {
        let reply = self
            .call(Request::Threats {
                gcg: game.gcg.clone(),
                lexicon: game.lexicon.clone(),
                event_index: at,
                rack: opts.rack.clone().unwrap_or_default(),
                count: opts.count,
                after: None,
            })
            .await?;
        reply_field(&reply, "moves")
    }

    /// The `threats` once the player on turn has played `mv`, phony or
    /// not, and that move: no threats after one that goes out. An error
    /// when it isn't a move their rack can make.
    pub async fn threats_after(
        &self,
        game: &GameRecord,
        at: usize,
        opts: &GenOpts,
        mv: &str,
    ) -> Result<(Vec<Move>, Move), EngineError> {
        let reply = self
            .call(Request::Threats {
                gcg: game.gcg.clone(),
                lexicon: game.lexicon.clone(),
                event_index: at,
                rack: opts.rack.clone().unwrap_or_default(),
                count: opts.count,
                after: Some(mv.to_string()),
            })
            .await?;
        Ok((reply_field(&reply, "moves")?, reply_field(&reply, "after")?))
    }

    /// The moves `generate` gives, and the move typed as `typed`, phony or
    /// not, with the phonies it forms: `Err` with the engine's reason when
    /// it isn't a move the rack can make.
    pub async fn generate_typed(
        &self,
        game: &GameRecord,
        at: usize,
        opts: &GenOpts,
        typed: &str,
    ) -> Result<(Vec<Move>, Result<TypedMove, String>), EngineError> {
        let reply = self
            .call(Request::Generate {
                gcg: game.gcg.clone(),
                lexicon: game.lexicon.clone(),
                event_index: at,
                rack: opts.rack.clone().unwrap_or_default(),
                count: opts.count,
                typed: Some(typed.to_string()),
            })
            .await?;
        let moves = reply_field(&reply, "moves")?;
        let typed = match reply.get("typedError") {
            Some(error) => Err(error.as_str().unwrap_or_default().to_string()),
            None => Ok(reply_field(&reply, "typed")?),
        };
        Ok((moves, typed))
    }

    /// A sim play's heat maps, by the play's `ucgi`; `None` when the sim
    /// keeps none (`SimParams::heat_map` off) or has no such play. It reads
    /// a running sim.
    pub async fn heat_map(&self, ucgi: &str) -> Result<Option<HeatMap>, EngineError> {
        let reply = self
            .call(Request::HeatMap {
                mv: ucgi.to_string(),
            })
            .await?;
        reply_field(&reply, "heatMap")
    }

    /// A move's draw outcomes in the last pre-endgame solve, by the move's
    /// text (`Move::text`); `None` when that solve didn't keep them or
    /// hasn't reached the move.
    pub async fn peg_outcomes(&self, move_text: &str) -> Result<Option<PegOutcomes>, EngineError> {
        let reply = self
            .call(Request::PegOutcomes {
                mv: move_text.to_string(),
            })
            .await?;
        reply_field(&reply, "outcomes")
    }

    /// The endgame at `cgp` (a pre-endgame draw's `start_cgp`, or its
    /// line's `stop_cgp`) solved exactly within `seconds`, apart from the
    /// analysis, whose results stay: its best line, from the player to move
    /// there. `layout` names the board when it isn't the standard one.
    pub async fn solve_line(
        &self,
        lexicon: &str,
        cgp: &str,
        layout: Option<&str>,
        seconds: u32,
    ) -> Result<SolvedLine, EngineError> {
        let reply = self
            .call(Request::SolveLine {
                lexicon: lexicon.to_string(),
                cgp: cgp.to_string(),
                layout: layout.map(str::to_string),
                seconds,
            })
            .await?;
        serde_json::from_value(reply).map_err(|error| EngineError::Protocol(error.to_string()))
    }

    /// The words of `lexicon` that `letters` (`?` a blank) spell, by
    /// `mode` (`anagrams` or `subanagrams`), each with its hooks.
    pub async fn words(
        &self,
        lexicon: &str,
        letters: &str,
        mode: &str,
    ) -> Result<WordLookup, EngineError> {
        let reply = self
            .call(Request::Words {
                lexicon: lexicon.to_string(),
                letters: letters.to_string(),
                mode: mode.to_string(),
            })
            .await?;
        serde_json::from_value(reply).map_err(|error| EngineError::Protocol(error.to_string()))
    }

    /// Starts downloading `files` from `base_url` into the engine's data
    /// folder; `download_status` follows it. Files already there are kept.
    pub async fn download(&self, base_url: &str, files: Vec<DataFile>) -> Result<(), EngineError> {
        self.call(Request::Download {
            base_url: base_url.into(),
            files,
            book: None,
        })
        .await
        .map(|_| ())
    }

    /// Starts downloading an opening book into the engine's data folder;
    /// `download_status` follows it, counting compressed bytes.
    pub async fn download_book(&self, book: BookDownload) -> Result<(), EngineError> {
        self.call(Request::Download {
            base_url: String::new(),
            files: Vec::new(),
            book: Some(book),
        })
        .await
        .map(|_| ())
    }

    /// How the last download is going; `None` when there was none.
    pub async fn download_status(&self) -> Result<Option<DownloadStatus>, EngineError> {
        let reply = self.call(Request::DownloadStatus).await?;
        if reply.get("finished").is_none() {
            return Ok(None);
        }
        serde_json::from_value(reply)
            .map(Some)
            .map_err(|error| EngineError::Protocol(error.to_string()))
    }

    /// The engine's version, as its release is tagged.
    pub async fn engine_version(&self) -> Result<String, EngineError> {
        let reply = self.call(Request::Hello).await?;
        reply_field(&reply, "version")
    }

    /// The variants, sizes and analyses the engine has.
    pub async fn capabilities(&self) -> Result<EngineCapabilities, EngineError> {
        let reply = self.call(Request::Hello).await?;
        serde_json::from_value(reply).map_err(|error| EngineError::Protocol(error.to_string()))
    }

    /// Starts fetching the release list at `url` (D37);
    /// `release_check_status` follows it.
    pub async fn check_releases(&self, url: &str) -> Result<(), EngineError> {
        self.call(Request::CheckReleases { url: url.into() })
            .await
            .map(|_| ())
    }

    /// How the last release check is going; `None` when there was none.
    pub async fn release_check_status(
        &self,
    ) -> Result<Option<magpie_types::release::ReleaseCheckStatus>, EngineError> {
        let reply = self.call(Request::ReleaseCheckStatus).await?;
        if reply.get("finished").is_none() {
            return Ok(None);
        }
        serde_json::from_value(reply)
            .map(Some)
            .map_err(|error| EngineError::Protocol(error.to_string()))
    }

    /// Starts fetching MAGPIE-DATA's data manifest at `url`;
    /// `manifest_status` follows it.
    pub async fn fetch_manifest(&self, url: &str) -> Result<(), EngineError> {
        self.call(Request::FetchManifest { url: url.into() })
            .await
            .map(|_| ())
    }

    /// How the last fetch of the data manifest is going; `None` when there
    /// was none.
    pub async fn manifest_status(
        &self,
    ) -> Result<Option<magpie_types::ManifestStatus>, EngineError> {
        let reply = self.call(Request::ManifestStatus).await?;
        if reply.get("finished").is_none() {
            return Ok(None);
        }
        serde_json::from_value(reply)
            .map(Some)
            .map_err(|error| EngineError::Protocol(error.to_string()))
    }

    /// Stops the download before its next file.
    pub async fn cancel_download(&self) -> Result<(), EngineError> {
        self.call(Request::CancelDownload).await.map(|_| ())
    }

    /// Starts building `lexicon`'s word map into the engine's data folder;
    /// `wordmap_status` follows it.
    pub async fn build_wordmap(&self, lexicon: &str) -> Result<(), EngineError> {
        self.call(Request::BuildWordmap {
            lexicon: lexicon.into(),
        })
        .await
        .map(|_| ())
    }

    /// Changes the engine's budget (a table setting), for this engine and
    /// any it restarts as.
    pub async fn configure(&self, budget: &magpie_types::EngineBudget) -> Result<(), EngineError> {
        let request = configure_request(&EngineConfig {
            budget: budget.clone(),
            data_paths: Vec::new(),
            engine_executable: None,
            web_root: None,
        });
        #[cfg(all(feature = "native", not(target_arch = "wasm32")))]
        if let Some(native) = &self.inner.native {
            native.set_startup_lines(vec![request.to_line(0)]);
        }
        #[cfg(all(feature = "web", target_arch = "wasm32"))]
        if let Some(web) = &self.inner.web {
            web.set_startup_lines(vec![request.to_line(0)]);
        }
        self.call(request).await.map(|_| ())
    }

    /// Runs a command line as the command line program runs it, and
    /// returns its output as that program prints it. It runs on an engine
    /// handle of its own, which never touches the game or analysis here.
    pub async fn run_command(&self, line: &str) -> Result<String, EngineError> {
        let reply = self
            .call(Request::Command {
                line: line.into(),
                background: false,
            })
            .await?;
        reply_field(&reply, "output")
    }

    /// Starts a command line in the background; `command_status` follows
    /// it and `stop_command` stops it.
    pub async fn start_command(&self, line: &str) -> Result<(), EngineError> {
        let reply = self
            .call(Request::Command {
                line: line.into(),
                background: true,
            })
            .await?;
        if reply_field::<bool>(&reply, "started")? {
            Ok(())
        } else {
            Err(EngineError::Engine("The command did not start.".into()))
        }
    }

    pub async fn command_status(&self) -> Result<CommandStatus, EngineError> {
        let reply = self.call(Request::CommandStatus).await?;
        serde_json::from_value(reply).map_err(|error| EngineError::Protocol(error.to_string()))
    }

    pub async fn stop_command(&self) -> Result<(), EngineError> {
        self.call(Request::CommandStop).await.map(|_| ())
    }

    /// Contributes to birdtest in the background, by the settings file at
    /// `settings` (contribute.txt's format), until it is stopped or the
    /// server ends the run. The run has the engine process's word on
    /// `diagnostics`.
    pub async fn start_contributing(&self, settings: &str) -> Result<(), EngineError> {
        self.call(Request::ContributeStart {
            settings: settings.into(),
        })
        .await
        .map(|_| ())
    }

    /// How the contribute run stands. With `seen`, the id of the work
    /// followed last (0 for none yet), the next game, pair or opening rack
    /// to start is followed in its place.
    pub async fn contribute_status(
        &self,
        seen: Option<u64>,
    ) -> Result<ContributeStatus, EngineError> {
        let reply = self.call(Request::ContributeStatus { seen }).await?;
        serde_json::from_value(reply).map_err(|error| EngineError::Protocol(error.to_string()))
    }

    /// Stops the contribute run, whose task goes back to the server;
    /// `contribute_status` says when it has ended.
    pub async fn stop_contributing(&self) -> Result<(), EngineError> {
        self.call(Request::ContributeStop).await.map(|_| ())
    }

    /// How the last word map build is going; `None` when there was none.
    pub async fn wordmap_status(&self) -> Result<Option<WordmapStatus>, EngineError> {
        let reply = self.call(Request::WordmapStatus).await?;
        if reply.get("finished").is_none() {
            return Ok(None);
        }
        serde_json::from_value(reply)
            .map(Some)
            .map_err(|error| EngineError::Protocol(error.to_string()))
    }

    pub async fn cancel_wordmap(&self) -> Result<(), EngineError> {
        self.call(Request::CancelWordmap).await.map(|_| ())
    }

    /// Has the analysis let go of the tables it holds (word map, opening
    /// book), so their files can be deleted and their space freed; an error
    /// while an analysis runs.
    pub async fn release_tables(&self) -> Result<(), EngineError> {
        self.call(Request::ReleaseTables).await.map(|_| ())
    }

    /// Builds the lexicon `name` from the word list at `source` (a word a
    /// line; what follows a line's first word is dropped), in
    /// `distribution`'s language, with the leaves of the lexicon `leaves`;
    /// how many words it has.
    pub async fn import_lexicon(
        &self,
        name: &str,
        distribution: &str,
        source: &str,
        leaves: &str,
    ) -> Result<u64, EngineError> {
        let reply = self
            .call(Request::ImportLexicon {
                name: name.into(),
                distribution: distribution.into(),
                source: source.into(),
                leaves: leaves.into(),
            })
            .await?;
        reply_field(&reply, "words")
    }

    /// The share link to a position (its CGP) or a game (its GCG) in an
    /// English lexicon. A game that starts from a position can't be shared
    /// as a game: its link would lose the start.
    pub async fn share_link(
        &self,
        kind: ShareKind,
        text: &str,
        lexicon: &str,
    ) -> Result<SharedLink, EngineError> {
        if kind == ShareKind::Game && text.lines().any(|line| line.starts_with("#cgp ")) {
            return Err(EngineError::Engine(
                "A game that starts from a position can't be shared as a game link. Share the position instead.".into(),
            ));
        }
        let operation = match kind {
            ShareKind::Position => "encodePosition",
            ShareKind::Game => "encodeGame",
        };
        let reply = self
            .call(Request::Xs {
                operation: operation.into(),
                text: text.into(),
                profile: share_profile(lexicon),
            })
            .await?;
        let token: String = reply_field(&reply, "value")?;
        if !valid_share_token(&token) {
            return Err(EngineError::Engine(
                "This position or game is too large for a link.".into(),
            ));
        }
        Ok(SharedLink { kind, token })
    }

    /// What a share link holds: a position's CGP, or a game's GCG.
    pub async fn open_shared_link(&self, link: &SharedLink) -> Result<String, EngineError> {
        let operation = match link.kind {
            ShareKind::Position => "decodePosition",
            ShareKind::Game => "decodeGame",
        };
        let reply = self
            .call(Request::Xs {
                operation: operation.into(),
                text: link.token.clone(),
                profile: 0,
            })
            .await?;
        reply_field(&reply, "value")
    }

    /// Starts an analysis of the game at event `at`. A running analysis is
    /// stopped first.
    pub fn analyze(
        &self,
        game: &GameRecord,
        at: usize,
        request: &AnalysisRequest,
    ) -> AnalysisHandle {
        self.analyze_with_scores(game, at, request, None)
    }

    /// `analyze` with each player's score (the first player's first) set
    /// in place of the position's, when `scores` has them: what a sim,
    /// endgame or pre-endgame solve says for other scores. An inference
    /// ignores them.
    pub fn analyze_with_scores(
        &self,
        game: &GameRecord,
        at: usize,
        request: &AnalysisRequest,
        scores: Option<[i32; 2]>,
    ) -> AnalysisHandle {
        let wire = match request {
            AnalysisRequest::Sim(params) => Request::Analyze {
                kind: "sim".into(),
                gcg: game.gcg.clone(),
                lexicon: game.lexicon.clone(),
                event_index: at,
                rack: params.rack.clone().unwrap_or_default(),
                plies: params.plies,
                num_plays: params.num_plays,
                lines: 1,
                iterations: params.iterations,
                seconds: params.seconds,
                seed: params.seed,
                inference: params.inference,
                time_limit_includes_inference: params.time_limit_includes_inference,
                heat_map: params.heat_map,
                played: params.played.clone(),
                opponent_rack: params.opponent_rack.clone(),
                moves: params.moves.clone(),
                keep: params.keep.clone(),
                adjustments: params.adjustments.clone(),
                outcomes: None,
                resume: false,
                spread: false,
                scores,
                announced: None,
                clock_used: None,
                clock_total: None,
                clock_increment: None,
                peg_seconds: None,
                endgame_seconds: None,
                options: params.options.clone(),
            },
            AnalysisRequest::Endgame(params) => Request::Analyze {
                kind: "endgame".into(),
                gcg: game.gcg.clone(),
                lexicon: game.lexicon.clone(),
                event_index: at,
                rack: params.rack.clone().unwrap_or_default(),
                plies: params.plies,
                num_plays: 1,
                lines: params.lines,
                iterations: 0,
                seconds: params.seconds,
                seed: 0,
                inference: None,
                time_limit_includes_inference: false,
                heat_map: false,
                played: params.played.clone(),
                opponent_rack: None,
                moves: params.moves.clone(),
                keep: Vec::new(),
                adjustments: Vec::new(),
                outcomes: None,
                resume: false,
                spread: false,
                scores,
                announced: None,
                clock_used: None,
                clock_total: None,
                clock_increment: None,
                peg_seconds: None,
                endgame_seconds: None,
                options: params.options.clone(),
            },
            AnalysisRequest::Infer(params) => Request::Analyze {
                kind: "infer".into(),
                gcg: game.gcg.clone(),
                lexicon: game.lexicon.clone(),
                event_index: at,
                rack: params.rack.clone().unwrap_or_default(),
                plies: 1,
                num_plays: 1,
                lines: 1,
                iterations: 0,
                seconds: 0,
                seed: 0,
                inference: None,
                time_limit_includes_inference: false,
                heat_map: false,
                played: None,
                opponent_rack: None,
                moves: Vec::new(),
                keep: Vec::new(),
                adjustments: Vec::new(),
                outcomes: None,
                resume: false,
                spread: false,
                scores: None,
                announced: None,
                clock_used: None,
                clock_total: None,
                clock_increment: None,
                peg_seconds: None,
                endgame_seconds: None,
                options: params.options.clone(),
            },
            AnalysisRequest::Peg(params) => Request::Analyze {
                kind: "peg".into(),
                gcg: game.gcg.clone(),
                lexicon: game.lexicon.clone(),
                event_index: at,
                rack: params.rack.clone().unwrap_or_default(),
                plies: 1,
                num_plays: 1,
                lines: 1,
                iterations: 0,
                seconds: params.seconds,
                seed: 0,
                inference: None,
                time_limit_includes_inference: false,
                heat_map: false,
                played: params.played.clone(),
                opponent_rack: params.opponent_rack.clone(),
                moves: params.moves.clone(),
                keep: Vec::new(),
                adjustments: Vec::new(),
                outcomes: params.outcomes,
                resume: params.resume,
                spread: params.spread,
                scores,
                announced: None,
                clock_used: None,
                clock_total: None,
                clock_increment: None,
                peg_seconds: None,
                endgame_seconds: None,
                options: params.options.clone(),
            },
            AnalysisRequest::Choose(params) => Request::Analyze {
                kind: "choose".into(),
                gcg: game.gcg.clone(),
                lexicon: game.lexicon.clone(),
                event_index: at,
                rack: params.rack.clone().unwrap_or_default(),
                plies: 2,
                num_plays: 1,
                lines: 1,
                iterations: 0,
                seconds: params.seconds,
                seed: 0,
                inference: None,
                time_limit_includes_inference: false,
                heat_map: false,
                played: None,
                opponent_rack: None,
                moves: Vec::new(),
                keep: Vec::new(),
                adjustments: Vec::new(),
                outcomes: None,
                resume: false,
                spread: false,
                scores,
                announced: None,
                clock_used: params.clock.map(|clock| clock.used),
                clock_total: params.clock.map(|clock| clock.total),
                clock_increment: params.clock.map(|clock| clock.increment),
                peg_seconds: params.peg_seconds,
                endgame_seconds: params.endgame_seconds,
                options: params.options.clone(),
            },
            AnalysisRequest::Challenge(params) => Request::Analyze {
                kind: "challenge".into(),
                gcg: game.gcg.clone(),
                lexicon: game.lexicon.clone(),
                event_index: at,
                rack: params.rack.clone().unwrap_or_default(),
                plies: 2,
                num_plays: 1,
                lines: 1,
                iterations: 0,
                seconds: params.seconds,
                seed: 0,
                inference: Some(false),
                time_limit_includes_inference: false,
                heat_map: false,
                played: None,
                opponent_rack: params.challenger_rack.clone(),
                moves: Vec::new(),
                keep: Vec::new(),
                adjustments: Vec::new(),
                outcomes: None,
                resume: false,
                spread: false,
                scores,
                announced: Some(params.mv.clone()),
                clock_used: params.clock.map(|clock| clock.used),
                clock_total: params.clock.map(|clock| clock.total),
                clock_increment: params.clock.map(|clock| clock.increment),
                peg_seconds: None,
                endgame_seconds: None,
                options: params.options.clone(),
            },
        };
        let (id, events) = self
            .inner
            .connection
            .analyze(self.inner.transport.as_ref(), &wire);
        AnalysisHandle {
            engine: self.clone(),
            id,
            events,
        }
    }
}

/// A running analysis.
pub struct AnalysisHandle {
    engine: Engine,
    id: u64,
    events: async_channel::Receiver<AnalysisEvent>,
}

impl AnalysisHandle {
    /// Its events, ending with `Finished`, `Stopped`, or `Failed`.
    pub fn events(&self) -> async_channel::Receiver<AnalysisEvent> {
        self.events.clone()
    }

    /// Stops it; `Stopped` follows. Does nothing once another analysis has
    /// replaced it.
    pub fn stop(&self) {
        let inner = &self.engine.inner;
        if inner.connection.is_current_analysis(self.id) {
            // The reply carries nothing the caller needs.
            drop(
                inner
                    .connection
                    .request(inner.transport.as_ref(), &Request::Stop),
            );
        }
    }

    /// Pauses or resumes it; `Paused` or `Resumed` follow when the engine
    /// can.
    pub fn set_paused(&self, paused: bool) {
        let inner = &self.engine.inner;
        if inner.connection.is_current_analysis(self.id) {
            drop(
                inner
                    .connection
                    .request(inner.transport.as_ref(), &Request::Pause { paused }),
            );
        }
    }
}

/// D53: the most played lexica first, then the rest by name.
fn lexicon_rank(name: &str) -> usize {
    const FIRST: [&str; 4] = ["CSW24", "NWL23", "CSW21", "NWL20"];
    FIRST
        .iter()
        .position(|first| *first == name)
        .unwrap_or(FIRST.len())
}

/// A lexicon to offer instead of one the engine lacks (D52): FRA20 for
/// another French lexicon.
fn suggest_lexicon(name: &str, lexica: &[LexiconInfo]) -> Option<String> {
    let prefix: String = name
        .chars()
        .take_while(|c| c.is_ascii_alphabetic())
        .collect();
    if prefix.is_empty() {
        return None;
    }
    lexica
        .iter()
        .filter(|known| known.name.starts_with(&prefix))
        .map(|known| known.name.clone())
        .max()
}

fn replace_lexicon_line(gcg: &str, lexicon: &str) -> String {
    let mut replaced = false;
    let mut lines: Vec<String> = gcg
        .lines()
        .map(|line| {
            if line.starts_with("#lexicon") && !replaced {
                replaced = true;
                format!("#lexicon {lexicon}")
            } else {
                line.to_string()
            }
        })
        .collect();
    if !replaced {
        let position = lines
            .iter()
            .position(|line| line.starts_with('>'))
            .unwrap_or(lines.len());
        lines.insert(position, format!("#lexicon {lexicon}"));
    }
    lines.join("\n") + "\n"
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn suggests_another_lexicon_of_the_language() {
        let lexica = vec![LexiconInfo {
            name: "FRA20".into(),
            distribution: "french".into(),
            has_wordmap: false,
            wordmap_supported: true,
            has_opening_book: false,
        }];
        assert_eq!(suggest_lexicon("FRA24", &lexica).as_deref(), Some("FRA20"));
        assert_eq!(suggest_lexicon("NWL23", &lexica), None);
    }

    #[test]
    fn replaces_the_lexicon_line() {
        assert_eq!(
            replace_lexicon_line("#lexicon FRA24\n>a: X 8H X +1 1\n", "FRA20"),
            "#lexicon FRA20\n>a: X 8H X +1 1\n"
        );
        assert_eq!(
            replace_lexicon_line("#player1 a A\n>a: X 8H X +1 1", "FRA20"),
            "#player1 a A\n#lexicon FRA20\n>a: X 8H X +1 1\n"
        );
    }
}

#[cfg(all(test, feature = "mock"))]
mod mock_tests {
    use super::*;
    use futures::executor::block_on;
    use magpie_types::SimParams;

    #[test]
    fn the_mock_answers() {
        let engine = Engine::mock();
        let record = block_on(engine.import_gcg("", "CSW24", None)).unwrap();
        assert_eq!(record.event_count(), 2);
        assert_eq!(
            block_on(engine.generate(&record, 2, &GenOpts::default()))
                .unwrap()
                .len(),
            4
        );
        let handle = engine.analyze(
            &record,
            2,
            &AnalysisRequest::Sim(SimParams {
                iterations: 200,
                ..SimParams::default()
            }),
        );
        let events = handle.events();
        let mut last = None;
        while let Ok(event) = block_on(events.recv()) {
            let done = event.is_final();
            last = Some(event);
            if done {
                break;
            }
        }
        assert!(matches!(last, Some(AnalysisEvent::Finished(_))), "{last:?}");
    }
}
