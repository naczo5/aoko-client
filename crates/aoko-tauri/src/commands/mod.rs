//! The IPC surface, one module per domain.
//!
//! Every function here is a `#[tauri::command]` and nothing more than a call into
//! [`crate::host::ops`] or a snapshot builder — the playbook's 40-line rule. The commands are
//! named in `snake_case` and their arguments are `camelCase` on the wire
//! (`rename_all = "camelCase"`), which is the shape `ui/src/ipc/commands.ts` wraps.

pub mod accounts;
pub mod bootstrap;
pub mod configs;
pub mod keybinds;
pub mod modules;
pub(crate) mod offload;
pub mod palettes;
pub mod profile;
pub mod servers;
pub mod stats;
pub mod targets;
pub mod window;
