//! Data types shared by MAGPIE's GUI and engine: games, positions, moves,
//! analysis, lexica, and the JSON protocol the engine speaks
//! (MAGPIE_GUI_PLAN.md §5). Pure data, with no I/O.

mod analysis;
mod capabilities;
mod config;
mod data;
mod error;
mod game;
mod letters;
mod lexicon;
mod moves;
mod position;
pub mod release;
mod share;
pub mod wire;

pub use analysis::{
    AnalysisEvent, AnalysisRequest, AnalysisResult, AnalysisSnapshot, BagMeasures, ChallengeParams,
    ChallengeVerdict, ChooseClock, ChooseParams, ChooseReport, ChosenMove, EndgameLine,
    EndgameMove, EndgameParams, EndgameStatus, EngineOptions, HeatMap, HeatMapPly, InferParams,
    Inference, InferenceSource, InferenceSummary, InferredLeave, InferredTiles, LetterOdds,
    PegDrawProgress, PegOutcome, PegOutcomes, PegParams, PegPlay, PegPlayProgress, PegStatus,
    PegWorking, PlyStat, SimAdjustment, SimParams, SimPlay, SolvedLine,
};
pub use capabilities::{EngineCapabilities, VariantCapabilities};
pub use config::{EngineBudget, EngineConfig, PoolShift, TablePolicy};
pub use data::{
    BookDownload, CommandStatus, ContributeStatus, ContributeTask, DataFile, DataManifest,
    DownloadStatus, FollowedGame, FollowedPlay, FollowedWork, ManifestBook, ManifestError,
    ManifestLexicon, ManifestStatus, Tarball, WordmapStatus, DATA_MANIFEST_FORMAT,
    DATA_RELEASES_URL, LATEST_DATA_MANIFEST_URL,
};
pub use error::EngineError;
pub use game::{
    ChallengeRule, EventSummary, GameAction, GameRecord, GameUpdate, GcgHeader, HeaderBoard,
    HeaderPlayer, PhonyTilesHeld, PositionSnapshot,
};
pub use letters::{display_letter, join_letters, split_letters};
pub use lexicon::{Distribution, DistributionLetter, LexiconInfo, LookedUpWord, WordLookup};
pub use moves::{
    display_move_text, engine_move_text, move_key, placement_text, typed_placement_squares,
    typed_placement_tiles, Direction, GenOpts, Move, MoveKey, MoveKind, TypedMove,
};
pub use position::{
    BoardLayout, Bonus, LayoutInfo, Position, PositionError, Tile, MAX_LAYOUT_NAME, STANDARD_LAYOUT,
};
pub use share::{
    read_shared_link, share_profile, shareable_distribution, valid_share_token, ShareKind,
    SharedLink, MAX_SHARE_TOKEN, SHARE_SITE,
};

/// The protocol version this crate speaks. The engine reports its own at the
/// handshake, and a mismatch is a hard error.
pub const PROTOCOL_VERSION: u32 = 1;
