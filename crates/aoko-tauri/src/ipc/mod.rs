//! The typed IPC contract.
//!
//! Every payload that crosses into the WebView is declared here, once, with `camelCase`
//! serde names. `crates/aoko-tauri/tests/ipc_contract.rs` reads
//! `ui/src/ipc/contract.ts` and fails if a field, a module id or a palette role exists on
//! one side and not the other, so the TypeScript declarations are a checked mirror rather
//! than a hopeful copy.

pub mod bootstrap;
pub mod catalog;
pub mod contract;
pub mod errors;
pub mod state;

pub use bootstrap::{
    BootstrapDto, BridgeStatusDto, CollectionStatusDto, ConfigsDto, HostInfoDto, KeybindsDto,
    ModuleStateDto, PaletteDto, PaletteRolesDto,
};
pub use catalog::{CatalogDto, CatalogEntryDto, SettingSpecDto};
pub use errors::CommandError;
pub use state::{
    CaptureDto, GtbDto, LinkFailureDto, StateEventDto, StatsBucketDto, StatsDto,
};

/// The event name the throttled snapshot is emitted on.
///
/// One event for the whole dynamic surface (`TAURI_ORCHESTRATOR_PLAYBOOK.md` section 3,
/// Phase 2 task 3). The UI listens to this and nothing else, so a raw bridge tick can never
/// reach JavaScript.
pub const STATE_EVENT: &str = "aoko://state";

/// How often [`STATE_EVENT`] may fire.
///
/// 50 ms is 20 Hz, the top of the playbook's 15 to 20 Hz band, and is three ticks of the
/// 60 Hz runtime tick the host actually needs for key latency.
pub const STATE_EVENT_PERIOD_MS: u64 = 50;

/// The runtime tick period: 16 ms, i.e. ~60 Hz.
///
/// This is not the UI cadence and must not follow it. The key path is a queue the hook
/// fills; a 60 Hz drain bounds a keypress's dispatch latency to one frame, and the loops
/// themselves run on their own threads inside `aoko-core`.
pub const TICK_PERIOD_MS: u64 = 16;
