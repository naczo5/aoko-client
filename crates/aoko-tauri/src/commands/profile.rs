//! The working profile.

use tauri::State;

use crate::host::Host;
use crate::ipc::errors::CommandError;

/// Applies a partial profile document and returns the clamped profile.
///
/// # Errors
/// [`CommandError::INVALID`] naming the unknown keys or the values the loader refused.
#[tauri::command(rename_all = "camelCase")]
pub fn update_profile(
    host: State<'_, Host>,
    patch: serde_json::Value,
) -> Result<serde_json::Value, CommandError> {
    host.update(move |core| core.update_profile(&patch))
}

/// The working profile as the wire document.
#[tauri::command]
pub fn get_profile(host: State<'_, Host>) -> serde_json::Value {
    host.read(|core| core.profile_json())
}
