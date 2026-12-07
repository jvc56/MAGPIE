//! Everything that differs between desktop and the web (§6.3). The only
//! place in `gui/src` with `cfg`s.

#[cfg(not(target_arch = "wasm32"))]
mod desktop;
#[cfg(target_arch = "wasm32")]
mod web;

#[cfg(not(target_arch = "wasm32"))]
pub use desktop::{engine_config, launch, load_text, save_text};
#[cfg(target_arch = "wasm32")]
pub use web::{engine_config, launch, load_text, save_text};

/// Whether this build talks to the canned mock engine.
pub const MOCK_ENGINE: bool = cfg!(feature = "mock");
