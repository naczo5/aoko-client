//! The palette table and the store behind it.
//!
//! `palette_apply` is real, and it goes through `update_profile` rather than writing the
//! profile itself: one validator, one auto-save slot, one path to the bridge. Selecting or
//! saving a *user* palette needed `views::palette_store` in `crates/aoko-app`, which the Tauri
//! migration deleted, so those two refuse by name: this build serves the built-in table only.
//!
//! The name is checked against `aoko_protocol::palettes`, never against a list kept here: the
//! eighteen rows live in the protocol crate so the table is one table for Rust, the contract
//! snapshot and the CSS variable generator Phase 3 builds on.

use tauri::State;

use crate::host::core::Core;
use crate::host::Host;
use crate::ipc::errors::CommandError;

/// Selects a built-in palette, writing the profile's `guiTheme`.
///
/// Returns the updated profile document so the caller repaints from the host's own copy
/// instead of assuming the write landed.
///
/// # Errors
/// [`CommandError::INVALID`] for a name the protocol's table does not carry.
#[tauri::command(rename_all = "camelCase")]
pub fn palette_apply(
    host: State<'_, Host>,
    name: String,
) -> Result<serde_json::Value, CommandError> {
    host.update(move |core| core.apply_palette(&name))
}

/// Saves a user palette.
///
/// # Errors
/// Always [`CommandError::NOT_BACKED`]: the user-palette file has a writer, and it is not in
/// this crate.
#[tauri::command(rename_all = "camelCase")]
pub fn palette_save(name: String) -> Result<serde_json::Value, CommandError> {
    Err(refusal(&format!("saving the palette '{name}'")))
}

/// Deletes a user palette.
///
/// # Errors
/// As [`palette_save`].
#[tauri::command(rename_all = "camelCase")]
pub fn palette_delete(name: String) -> Result<serde_json::Value, CommandError> {
    Err(refusal(&format!("deleting the palette '{name}'")))
}

fn refusal(action: &str) -> CommandError {
    Core::custom_palette_refusal(action)
}
