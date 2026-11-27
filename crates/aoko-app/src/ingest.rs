//! The bridge reader, re-exported from [`aoko_core::runtime::ingest`].
//!
//! The reader thread, its dial window, its reconnect loop and the config-frame writer
//! now live in `aoko-core`, beside the [`crate::runtime::Runtime`] that owns the
//! controller the reader feeds. This file survives as the crate-local path
//! (`crate::ingest::IngestStatus`, `crate::ingest::LinkFailure`) the shell already
//! writes, and is deleted with the rest of `aoko-app` in Phase 4.

pub use aoko_core::runtime::ingest::*;
