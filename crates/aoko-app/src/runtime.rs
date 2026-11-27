//! The runtime owner, re-exported from [`aoko_core::runtime`].
//!
//! The 3949-line unsplit module that used to live here — the controller owner, the
//! bridge reader hand-off, the loop supervisor, the keybind and action dispatch, the
//! GTB helper and the stats feed — now lives in `aoko-core` by domain, so every one of
//! those paths is testable without a GUI (`crates/aoko-core/tests/runtime_e2e.rs`).
//!
//! This file survives only as the crate-local path the shell already writes
//! (`crate::runtime::Runtime`, `crate::runtime::CONNECT_DEADLINE_MS`), so the move did
//! not also rewrite the view layer. It is deleted with the rest of `aoko-app` in
//! Phase 4.

pub use aoko_core::runtime::*;
